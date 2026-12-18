#!/usr/bin/env python3
"""Squish (.sqi) image format: encoder, decoder, viewer.

    python3 squish.py encode IN OUT.sqi [-q 85 | --lossless]
    python3 squish.py decode IN.sqi OUT.png
    python3 squish.py view FILE.sqi
    python3 squish.py bench IN
"""
import argparse
import ctypes
import io
import os
import struct
import subprocess
import sys
import time

import numpy as np
from PIL import Image

HEADER = struct.Struct(">4sBIIBB")  # magic, mode, width, height, channels, quality (see README)
LOSSLESS, LOSSY = 0, 1
MODES = {1: "L", 2: "LA", 3: "RGB", 4: "RGBA"}

# ---------------------------------------------------------------- C codec (sqi.h)

_HERE = os.path.dirname(os.path.abspath(__file__))
_SRCS = [os.path.join(_HERE, f) for f in ("sqi_codec.c", "sqi_coder.c", "sqi_mix.c", "sqi.h")]
_LIB = os.path.join(_HERE, "_sqi_coder" + (".dylib" if sys.platform == "darwin" else ".so"))


def _load():
    if not os.path.exists(_LIB) or os.path.getmtime(_LIB) < max(map(os.path.getmtime, _SRCS)):
        subprocess.run(["cc", "-O2", "-shared", "-fPIC", "-o", _LIB, _SRCS[0], "-lm"], check=True)
    lib = ctypes.CDLL(_LIB)
    P, I, Z, IP = ctypes.c_void_p, ctypes.c_int, ctypes.c_size_t, ctypes.POINTER(ctypes.c_int)
    lib.sqi_info.argtypes = [ctypes.c_char_p, Z, IP, IP, IP, IP, IP]
    lib.sqi_decode.argtypes = [ctypes.c_char_p, Z, P]
    lib.sqi_preview.argtypes = [ctypes.c_char_p, Z, ctypes.POINTER(P), ctypes.POINTER(Z)]
    lib.sqi_part.argtypes = [ctypes.c_char_p, Z, I, IP, IP]
    lib.sqi_decode_part.argtypes = [ctypes.c_char_p, Z, I, P]
    lib.sqi_encode.argtypes = [P, I, I, I, I, I, ctypes.POINTER(P), ctypes.POINTER(Z)]
    lib.sqi_free.argtypes = [P]
    return lib


_lib = _load()
_ERRORS = {-1: "not a .sqi file (or corrupt/truncated)", -2: "out of memory", -3: "invalid argument",
           -4: "this .sqi format version is not supported: encode the image again from the original"}


def _check(r):
    if r:
        raise (MemoryError if r == -2 else ValueError)(_ERRORS.get(r, f"error {r}"))


def read_header(data):
    """-> (mode, width, height, channels, quality) where mode is LOSSLESS or LOSSY."""
    v = [ctypes.c_int() for _ in range(5)]
    _check(_lib.sqi_info(data, len(data), *(ctypes.byref(x) for x in v)))
    w, h, ch, ll, q = (x.value for x in v)
    return (LOSSLESS if ll else LOSSY), w, h, ch, q


def format_version(data):
    """Format version, the digit in the magic (4 for \"SQI4\"). Valid once read_header accepted the file."""
    return data[3] - ord("0")


def encode(pixels, quality=85, lossless=False):
    """pixels: uint8 array HxW, HxWx2, HxWx3 or HxWx4 (L, LA, RGB, RGBA). Returns .sqi bytes.
    Lossy mode falls back to lossless when that is smaller (typical for graphics/screenshots)."""
    a = np.asarray(pixels, np.uint8)
    if a.ndim == 2:
        a = a[..., None]
    if a.ndim != 3 or a.shape[2] not in MODES or a.shape[0] == 0 or a.shape[1] == 0:
        raise ValueError(f"unsupported image shape {a.shape}")
    a = np.ascontiguousarray(a)
    out, n = ctypes.c_void_p(), ctypes.c_size_t()
    _check(_lib.sqi_encode(a.ctypes.data_as(ctypes.c_void_p), a.shape[1], a.shape[0], a.shape[2],
                           int(quality), int(bool(lossless)), ctypes.byref(out), ctypes.byref(n)))
    try:
        return ctypes.string_at(out, n.value)
    finally:
        _lib.sqi_free(out)


def decode(data):
    """.sqi bytes -> uint8 array HxWxC (C = 1..4)."""
    _, w, h, ch, _ = read_header(data)
    out = np.empty((h, w, ch), np.uint8)
    _check(_lib.sqi_decode(data, len(data), out.ctypes.data_as(ctypes.c_void_p)))
    return out


def preview(data):
    """Bytes of the small .sqi inside large lossless photos, or None."""
    p, n = ctypes.c_void_p(), ctypes.c_size_t()
    _check(_lib.sqi_preview(data, len(data), ctypes.byref(p), ctypes.byref(n)))
    return ctypes.string_at(p, n.value) if n.value else None


# ---------------------------------------------------------------- image I/O helpers


def load_image(path):
    im = Image.open(path)
    has_alpha = im.mode in ("RGBA", "LA", "PA") or (im.mode == "P" and "transparency" in im.info)
    if im.mode in ("L", "I", "I;16", "1") and not has_alpha:
        im = im.convert("L")  # ponytail: 16-bit gray is reduced to 8-bit; add 16-bit planes if needed
    elif im.mode == "LA":
        pass
    else:
        im = im.convert("RGBA" if has_alpha else "RGB")
    a = np.asarray(im)
    if a.ndim == 3 and a.shape[2] in (2, 4) and (a[..., -1] == 255).all():
        a = a[..., :-1]  # drop fully opaque alpha
    return a


def to_pil(a):
    return Image.fromarray(a[..., 0] if a.shape[2] == 1 else a)


def psnr(a, b):
    mse = np.mean((a.astype(np.float64) - b.astype(np.float64)) ** 2)
    return float("inf") if mse == 0 else 10 * np.log10(255 ** 2 / mse)

# ---------------------------------------------------------------- CLI


def view(path):
    import tkinter as tk
    from PIL import ImageTk
    data = open(path, "rb").read()
    mode, w, h, ch, q = read_header(data)
    im = to_pil(decode(data))
    if im.mode in ("LA", "RGBA"):
        bg = Image.new("RGBA", im.size, (128, 128, 128, 255))
        im = Image.alpha_composite(bg, im.convert("RGBA")).convert("RGB")
    root = tk.Tk()
    scale = min(1.0, root.winfo_screenwidth() * 0.9 / w, root.winfo_screenheight() * 0.85 / h)
    if scale < 1:
        im = im.resize((max(1, int(w * scale)), max(1, int(h * scale))), Image.LANCZOS)
    kind = "lossless" if mode == LOSSLESS else f"lossy q{q}"
    root.title(f"{os.path.basename(path)} — {w}x{h} {MODES[ch]} {kind} — format v{format_version(data)} — "
               f"{len(data):,} B ({len(data) * 8 / (w * h):.2f} bpp){'' if scale == 1 else f' — {scale:.0%}'}")
    photo = ImageTk.PhotoImage(im)
    tk.Label(root, image=photo, bg="gray20").pack()
    root.bind("<Escape>", lambda e: root.destroy())
    root.mainloop()


def bench(path):
    a = load_image(path)
    h, w = a.shape[:2]
    rgb = a[..., :3] if a.shape[2] >= 3 else a[..., :1]

    def row(name, size, q=None, t=None):
        bpp = size * 8 / (w * h)
        extra = f"{t[0]*1000:7.0f} ms enc {t[1]*1000:6.0f} ms dec" if t else ""
        qs = "lossless" if q is None else f"{q:6.2f} dB"
        print(f"{name:20s} {size:>12,} B {bpp:6.3f} bpp  {qs:>9s}  {extra}")

    print(f"{path}: {w}x{h} {MODES[a.shape[2]]}")
    buf = io.BytesIO()
    to_pil(a).save(buf, "PNG", optimize=True)
    png = buf.tell()
    row("PNG (optimize)", png)
    if a.shape[2] in (1, 3):
        buf = io.BytesIO()
        to_pil(a).save(buf, "JPEG", quality=90)
        row("JPEG q90", buf.tell(), psnr(rgb, np.asarray(Image.open(buf)).reshape(rgb.shape)))
    for lossless, q in [(True, 0), (False, 95), (False, 90), (False, 75), (False, 50)]:
        t0 = time.perf_counter()
        d = encode(a, q, lossless)
        t1 = time.perf_counter()
        b = decode(d)
        t2 = time.perf_counter()
        if lossless:
            assert np.array_equal(a, b), "lossless round trip mismatch"
            row(f"SQI lossless", len(d), None, (t1 - t0, t2 - t1))
        else:
            row(f"SQI q{q}", len(d), psnr(rgb, b[..., :rgb.shape[2]]), (t1 - t0, t2 - t1))
        print(f"{'':20s} {len(d) / png:12.1%} of PNG")


def main(argv=None):
    ap = argparse.ArgumentParser(description="Squish (.sqi) image codec")
    sub = ap.add_subparsers(dest="cmd", required=True)
    e = sub.add_parser("encode", help="image -> .sqi")
    e.add_argument("input")
    e.add_argument("output")
    e.add_argument("-q", "--quality", type=int, default=85, help="lossy quality 1-100 (default 85)")
    e.add_argument("--lossless", action="store_true", help="bit-exact mode")
    d = sub.add_parser("decode", help=".sqi -> PNG (or any Pillow format by extension)")
    d.add_argument("input")
    d.add_argument("output")
    sub.add_parser("view", help="open .sqi in a window").add_argument("input")
    sub.add_parser("info", help="print a .sqi file's header: format version, size, mode").add_argument("input")
    sub.add_parser("bench", help="compare against PNG/JPEG").add_argument("input")
    args = ap.parse_args(argv)
    if args.cmd == "encode":
        a = load_image(args.input)
        data = encode(a, args.quality, args.lossless)
        open(args.output, "wb").write(data)
        print(f"{args.output}: {len(data):,} B ({len(data) * 8 / (a.shape[0] * a.shape[1]):.3f} bpp), format v{format_version(data)}")
    elif args.cmd == "decode":
        to_pil(decode(open(args.input, "rb").read())).save(args.output)
    elif args.cmd == "info":
        data = open(args.input, "rb").read()
        mode, w, h, ch, q = read_header(data)
        kind = "lossless" if mode == LOSSLESS else f"lossy q{q}"
        print(f"{args.input}: format v{format_version(data)}, {w}x{h} {MODES[ch]}, {kind}, "
              f"{len(data):,} B ({len(data) * 8 / (w * h):.3f} bpp)")
    elif args.cmd == "view":
        view(args.input)
    else:
        bench(args.input)


if __name__ == "__main__":
    main()
