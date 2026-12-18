#!/usr/bin/env python3
"""Rate-distortion benchmark: SQI vs JPEG, WebP, AVIF, HEIC, JPEG XL.

    python3 bench_codecs.py --tools DIR [--cache FILE] [--sqi-cflags "-DX=1"] IMAGES...

DIR holds libjxl's butteraugli_main, ssimulacra2, cjxl, djxl (build libjxl with -DJPEGXL_ENABLE_DEVTOOLS=ON).
Each codec is swept over quality settings; every point is scored with PSNR, SSIM, Butteraugli (3-norm)
and SSIMULACRA2. The table is BD-rate of SQI against each codec: average % file-size difference at equal
quality, over the quality range both cover, averaged over images. Negative = SQI is smaller.
Other codecs' results are cached (--cache); SQI is always re-run, so the table tracks codec changes.
HEIC uses macOS `sips`, so it is skipped elsewhere.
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
from multiprocessing import Pool

import numpy as np
from PIL import Image
from scipy.interpolate import PchipInterpolator
from scipy.ndimage import gaussian_filter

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


def sqi(a, q, tmp):
    lib = ctypes.CDLL(SQI_LIB)
    P, Z = ctypes.c_void_p, ctypes.c_size_t
    lib.sqi_encode.argtypes = [P, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.POINTER(P), ctypes.POINTER(Z)]
    lib.sqi_decode.argtypes = [ctypes.c_char_p, Z, P]
    lib.sqi_free.argtypes = [P]
    a = np.ascontiguousarray(a)
    out, n = P(), Z()
    assert lib.sqi_encode(a.ctypes.data_as(P), a.shape[1], a.shape[0], 3, q, 0, ctypes.byref(out), ctypes.byref(n)) == 0
    data = ctypes.string_at(out, n.value)
    lib.sqi_free(out)
    b = np.empty_like(a)
    assert lib.sqi_decode(data, len(data), b.ctypes.data_as(P)) == 0
    return len(data), b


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
    args = ap.parse_args()
    TOOLS = args.tools
    names = [c for c in args.codecs.split(",") if c in CODECS and (c != "HEIC" or sys.platform == "darwin")]

    os.makedirs(os.path.dirname(args.cache) or ".", exist_ok=True)
    SQI_LIB = os.path.join(tempfile.mkdtemp(), "sqi.dylib")
    subprocess.run(["cc", "-O2", "-shared", "-fPIC", *args.sqi_cflags.split(), "-o", SQI_LIB,
                    args.sqi_src, "-lm"], check=True)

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
