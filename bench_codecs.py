#!/usr/bin/env python3
"""Rate-distortion benchmark: SQI vs JPEG, WebP, AVIF, HEIC, JPEG XL.

    python3 bench_codecs.py --tools DIR [--cache FILE] [--sqi-cflags "-DX=1"] IMAGES...

DIR holds libjxl's butteraugli_main, ssimulacra2, cjxl, djxl (build libjxl with -DJPEGXL_ENABLE_DEVTOOLS=ON).
Each codec is swept over quality settings; every point is scored with PSNR, SSIM, Butteraugli (3-norm)
and SSIMULACRA2. The table is BD-rate of SQI against each codec: average % file-size difference at equal
quality, over the quality range both cover, averaged over images. Negative = SQI is smaller.
Other codecs' results are cached (--cache); SQI is always re-run, so the table tracks codec changes.
HEIC uses macOS `sips`, so it is skipped elsewhere.

With --lossless it instead compares bit-exact file sizes against PNG, WebP and JPEG XL, per image folder
(so photos/ and screenshots/ get their own rows). Only cjxl and djxl are needed, and every file is
decoded and checked against the source. Add --times for encode/decode seconds, measured one at a time.
"""
import argparse
import ctypes
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from multiprocessing import Pool

import numpy as np
from PIL import Image
from scipy.interpolate import PchipInterpolator
from scipy.ndimage import gaussian_filter

import squish

HERE = os.path.dirname(os.path.abspath(__file__))
QS = [20, 30, 40, 50, 60, 70, 80, 85, 90, 95]
METRICS = ["PSNR", "SSIM", "Butteraugli", "SSIMULACRA2"]
TOOLS = SQI_LIB = None


# ---------------------------------------------------------------- metrics

def psnr(a, b):
    mse = np.mean((a.astype(np.float64) - b.astype(np.float64)) ** 2)
    return 99.0 if mse == 0 else 10 * np.log10(255 ** 2 / mse)


def ssim(a, b):  # Wang et al. 2004, Gaussian 11x11 sigma 1.5, per channel, averaged
    a, b = a.astype(np.float64), b.astype(np.float64)
    C1, C2, out = (0.01 * 255) ** 2, (0.03 * 255) ** 2, []
    g = lambda x: gaussian_filter(x, 1.5, truncate=3.5)
    for c in range(a.shape[2]):
        x, y = a[..., c], b[..., c]
        mx, my = g(x), g(y)
        sxx, syy, sxy = g(x * x) - mx * mx, g(y * y) - my * my, g(x * y) - mx * my
        out.append(np.mean((2 * mx * my + C1) * (2 * sxy + C2) / ((mx * mx + my * my + C1) * (sxx + syy + C2))))
    return float(np.mean(out))


def tool(name, *args):
    return subprocess.run([os.path.join(TOOLS, name), *args], capture_output=True, text=True, check=True).stdout


def score(ref_png, a, b, tmp):
    p = os.path.join(tmp, "dist.png")
    Image.fromarray(b).save(p)
    ba = tool("butteraugli_main", ref_png, p, "--pnorm", "3")
    ba3 = float(next(l for l in ba.splitlines() if "norm" in l).split()[-1])
    s2 = float(tool("ssimulacra2", ref_png, p).split()[-1])
    # quality axes, all "higher is better": SSIM as dB, Butteraugli negated
    return [psnr(a, b), -10 * np.log10(max(1 - ssim(a, b), 1e-10)), -ba3, s2]


# ---------------------------------------------------------------- codecs: (a, q, tmp) -> (bytes, decoded RGB)

def pil(fmt, **kw):
    def enc(a, q, tmp):
        buf = io.BytesIO()
        Image.fromarray(a).save(buf, fmt, quality=q, **kw)
        return buf.tell(), np.asarray(Image.open(io.BytesIO(buf.getvalue())).convert("RGB"))
    return enc


def heic(a, q, tmp):
    src, dst, back = (os.path.join(tmp, x) for x in ("s.png", "h.heic", "b.png"))
    Image.fromarray(a).save(src)
    subprocess.run(["sips", "-s", "format", "heic", "-s", "formatOptions", str(q), src, "--out", dst], capture_output=True, check=True)
    subprocess.run(["sips", "-s", "format", "png", dst, "--out", back], capture_output=True, check=True)
    return os.path.getsize(dst), np.asarray(Image.open(back).convert("RGB"))


def jxl(a, q, tmp):
    src, dst, back = (os.path.join(tmp, x) for x in ("s.png", "x.jxl", "b.png"))
    Image.fromarray(a).save(src)
    tool("cjxl", src, dst, "-q", str(q), "--quiet")
    tool("djxl", dst, back, "--quiet")
    return os.path.getsize(dst), np.asarray(Image.open(back).convert("RGB"))


def sqi_lib():
    lib = ctypes.CDLL(SQI_LIB)
    P, Z = ctypes.c_void_p, ctypes.c_size_t
    lib.sqi_encode.argtypes = [P, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.POINTER(P), ctypes.POINTER(Z)]
    lib.sqi_decode.argtypes = [ctypes.c_char_p, Z, P]
    lib.sqi_free.argtypes = [P]
    return lib


def sqi_enc(a, q, lossless):
    lib, P, Z = sqi_lib(), ctypes.c_void_p, ctypes.c_size_t
    a = np.ascontiguousarray(a)
    out, n = P(), Z()
    assert lib.sqi_encode(a.ctypes.data_as(P), a.shape[1], a.shape[0], a.shape[2], q, lossless, ctypes.byref(out), ctypes.byref(n)) == 0
    data = ctypes.string_at(out, n.value)
    lib.sqi_free(out)
    return data


def sqi_dec(data, shape):
    b = np.empty(shape, np.uint8)
    assert sqi_lib().sqi_decode(data, len(data), b.ctypes.data_as(ctypes.c_void_p)) == 0
    return b


def sqi(a, q, tmp):
    data = sqi_enc(a, q, 0)
    return len(data), sqi_dec(data, a.shape)


CODECS = {
    "SQI": sqi,
    "JPEG": pil("JPEG"),
    "JPEG 444": pil("JPEG", subsampling=0),
    "WebP": pil("WEBP", method=6),
    "AVIF": pil("AVIF", speed=4),
    "AVIF 444": pil("AVIF", speed=4, subsampling="4:4:4"),
    "HEIC": heic,
    "JPEG XL": jxl,
}


# ---------------------------------------------------------------- lossless: (a, tmp) -> (bytes, function that decodes)

def pil_lossless(fmt, **kw):
    def enc(a, tmp):
        buf = io.BytesIO()
        squish.to_pil(a).save(buf, fmt, **kw)
        def dec():
            im = Image.open(buf)
            im.load()
            return im
        return buf.tell(), dec
    return enc


def jxl_lossless(effort):
    def enc(a, tmp):
        src, dst, back = (os.path.join(tmp, x) for x in ("s.png", "x.jxl", "b.png"))
        squish.to_pil(a).save(src, compress_level=1)
        tool("cjxl", src, dst, "-d", "0", "-e", str(effort), "--quiet")
        def dec():
            tool("djxl", dst, back, "--quiet")
            return Image.open(back)
        return os.path.getsize(dst), dec
    return enc


def sqi_lossless(a, tmp):
    data = sqi_enc(a, 100, 1)
    return len(data), lambda: sqi_dec(data, a.shape)


LOSSLESS = {
    "SQI": sqi_lossless,
    "PNG": pil_lossless("PNG", optimize=True),
    "WebP": pil_lossless("WEBP", lossless=True, quality=100, method=6, exact=True),
    "JXL e7": jxl_lossless(7),
    "JXL e9": jxl_lossless(9),
}


def run_lossless(task):  # one (image, codec) pair -> file size, encode s, decode s
    path, name = task
    a = np.atleast_3d(squish.load_image(path))
    with tempfile.TemporaryDirectory() as tmp:
        t0 = time.perf_counter()
        n, dec = LOSSLESS[name](a, tmp)
        t1 = time.perf_counter()
        b = dec()
        t2 = time.perf_counter()
        if isinstance(b, Image.Image):  # decoders may widen gray or opaque images
            b = np.atleast_3d(np.asarray(b.convert(squish.to_pil(a).mode)))
    assert np.array_equal(a, b), f"{name} did not round-trip {path}"
    return task, (n, t1 - t0, t2 - t1)


def bench_lossless(images, times):
    others = [c for c in LOSSLESS if c != "SQI"]
    tasks = [(p, c) for p in images for c in LOSSLESS]
    if times:
        res = dict(map(run_lossless, tasks))
    else:
        with Pool(initializer=init, initargs=(TOOLS, SQI_LIB)) as pool:
            res = dict(pool.imap_unordered(run_lossless, tasks, chunksize=1))
    print("SQI lossless size vs each codec (negative = SQI smaller); folder rows are geometric means")
    print(f"{'image':34}{'SQI bytes':>12}" + "".join(f"{c:>10}" for c in others))
    groups = {}
    for p in images:
        groups.setdefault(os.path.basename(os.path.dirname(os.path.abspath(p))), []).append(p)
    for g, ps in groups.items():
        logs = np.array([[np.log(res[(p, "SQI")][0] / res[(p, c)][0]) for c in others] for p in ps])
        rows = [(os.path.basename(p), res[(p, "SQI")][0], l) for p, l in zip(ps, logs)]
        rows.append((f"== {g} ({len(ps)})", sum(r[1] for r in rows), logs.mean(axis=0)))
        for name, size, l in rows:
            print(f"{name[:33]:34}{size:12,}" + "".join(f"{np.expm1(x) * 100:+9.1f}%" for x in l))
    if times:
        print("Total seconds, encode / decode (JPEG XL includes starting its tools and reading/writing a PNG)")
        for c in LOSSLESS:
            print(f"{c:10}{sum(res[(p, c)][1] for p in images):9.2f} /{sum(res[(p, c)][2] for p in images):7.2f}")


def run(task):  # one (image, codec) pair -> list of [bpp, *metrics]
    path, name = task
    a = np.asarray(Image.open(path).convert("RGB"))
    tmp = tempfile.mkdtemp()
    try:
        ref = os.path.join(tmp, "ref.png")
        Image.fromarray(a).save(ref)
        pts = []
        for q in QS:
            n, b = CODECS[name](a, q, tmp)
            pts.append([n * 8 / (a.shape[0] * a.shape[1])] + score(ref, a, b, tmp))
        return task, pts
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


# ---------------------------------------------------------------- BD-rate

def bd_rate(ref, test, m):
    """% size change of test vs ref at equal quality (metric column m), over the overlapping range."""
    def curve(pts):
        p = sorted((r[m + 1], np.log(r[0])) for r in pts)
        q, lr = [], []
        for x, y in p:  # keep strictly increasing quality
            if not q or x > q[-1] + 1e-9:
                q.append(x); lr.append(y)
        return np.array(q), np.array(lr)
    qa, ra = curve(ref)
    qb, rb = curve(test)
    lo, hi = max(qa[0], qb[0]), min(qa[-1], qb[-1])
    if len(qa) < 2 or len(qb) < 2 or hi - lo <= 1e-6:
        return None
    xs = np.linspace(lo, hi, 200)
    d = PchipInterpolator(qb, rb)(xs) - PchipInterpolator(qa, ra)(xs)
    return float(np.expm1(d.mean()) * 100)


def init(tools, lib):  # macOS spawns workers: pass globals explicitly
    global TOOLS, SQI_LIB
    TOOLS, SQI_LIB = tools, lib


def main():
    global TOOLS, SQI_LIB
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("images", nargs="+")
    ap.add_argument("--tools", required=True, help="dir with butteraugli_main, ssimulacra2, cjxl, djxl")
    ap.add_argument("--cache", default=os.path.join(HERE, "build", "bench_cache.json"))
    ap.add_argument("--sqi-cflags", default="", help="extra cc flags for the SQI build (tuning)")
    ap.add_argument("--sqi-src", default=os.path.join(HERE, "sqi_codec.c"), help="SQI source to build (A/B tests)")
    ap.add_argument("--codecs", default=",".join(CODECS), help="comma list")
    ap.add_argument("--save", help="write SQI points to this JSON")
    ap.add_argument("--vs", help="also compare against SQI points saved earlier with --save")
    ap.add_argument("--lossless", action="store_true", help="compare lossless file sizes instead")
    ap.add_argument("--times", action="store_true", help="with --lossless: also time every codec (slower, one at a time)")
    args = ap.parse_args()
    TOOLS = args.tools
    names = [c for c in args.codecs.split(",") if c in CODECS and (c != "HEIC" or sys.platform == "darwin")]

    os.makedirs(os.path.dirname(args.cache) or ".", exist_ok=True)
    SQI_LIB = os.path.join(tempfile.mkdtemp(), "sqi.dylib")
    subprocess.run(["cc", "-O2", "-shared", "-fPIC", *args.sqi_cflags.split(), "-o", SQI_LIB,
                    args.sqi_src, "-lm"], check=True)

    if args.lossless:
        return bench_lossless(args.images, args.times)

    cache = json.load(open(args.cache)) if os.path.exists(args.cache) else {}
    key = lambda p, c: f"{os.path.abspath(p)}|{os.path.getmtime(p)}|{c}|{QS}"
    todo = [(p, c) for p in args.images for c in names if c == "SQI" or key(p, c) not in cache]
    res = {}
    with Pool(initializer=init, initargs=(TOOLS, SQI_LIB)) as pool:
        for i, ((p, c), pts) in enumerate(pool.imap_unordered(run, todo), 1):
            res[(p, c)] = pts
            if c != "SQI":
                cache[key(p, c)] = pts
            print(f"\r{i}/{len(todo)}", end="", file=sys.stderr, flush=True)
    print(file=sys.stderr)
    json.dump(cache, open(args.cache, "w"))
    for p in args.images:
        for c in names:
            res.setdefault((p, c), cache.get(key(p, c)))
    if args.save:
        json.dump({p: res[(p, "SQI")] for p in args.images}, open(args.save, "w"))

    if args.vs:
        old = json.load(open(args.vs))
        for p in args.images:
            res[(p, "SQI before")] = old[p]
        names.insert(1, "SQI before")
    print(f"BD-rate of SQI vs each codec over {len(args.images)} images (negative = SQI smaller at equal quality)")
    print(f"{'codec':10}" + "".join(f"{m:>13}" for m in METRICS))
    for c in names:
        if c == "SQI":
            continue
        cells = []
        for m in range(len(METRICS)):
            v = [x for p in args.images if (x := bd_rate(res[(p, c)], res[(p, "SQI")], m)) is not None]
            cells.append(f"{np.mean(v):+12.1f}%" if v else f"{'n/a':>13}")
        print(f"{c:10}" + "".join(cells))
    bpp = np.mean([[r[0] for r in res[(p, "SQI")]] for p in args.images], axis=0)
    print("SQI mean bpp per q:", " ".join(f"q{q}:{b:.2f}" for q, b in zip(QS, bpp)))


if __name__ == "__main__":
    main()
