import base64
import ctypes
import hashlib
import io

import numpy as np


import squish


# written by the SQI2 lossless coder from synth(24, 37, ch, seed=ch)
OLD_LOSSLESS = {
    1: "U1FJMgAAAAAlAAAAGAEAAAACCAC/gFuxLrYnM4HUnIqqjQBtGhzjiRP5DEusacvaFlhDAqkmGZleFZln+CS1YTPUKntaUee6pEGT4ok3y6t1e0mfLsV2zmTLxPyl/qeHTYpkE6ijAFEPhPLXQHDA30OMdC65XGuBOldob/88zKJ42IJPjR9G3Nv8Iu3krXFi/dmnxvYpYmwhui4/nUVqJBWe/NsCUixiJkHXtqY7ozUXrCX8XI7rNLgb4ixWci87F3hYLTNwUrSX8jdHa1JDWgZqInODLgUvnnXeuFN2eYyT03qEKq3s4BgrcVOg+er/TlY/vcX0PixUutDr9lNWg0d0IL3xE1A1Ict9agj29hGwpkfesV/OxRG/4Iz59/3kXrkDvpNyJo0QihW6PBcDA5Fu3tdr5kL+WCIHTHJFHstd7K+yExkYQ2iVyUx07LdyASmvBN0YfXMXKLLAl8Ce7CDiR4mXfKsaLLZ1YwEKjQeBaEv9q5mF/x8ulzdBnEI+rbVLwxfFMd9GUj2RhieLkc1iezZdU5ChdFUU4tAUkXUM6euJWImjLXuLoXILY9DCOPTJe2hJIOWD4PQFb/lEwRswI5dZqsNCFIXJbYJw9yi//gEGuvK0Ro4fDpEteBJNaTVUw7uyVXDrvKd3F/ShkB7/5rx8aKixXJzA66Qd0JAsfd/qBMu2A+gc+QpFvV3aaZMva5un32wlSW8=",
    3: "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",
}
LOSSY_SHA256 = {
    (50, 3): "331d812ee34d6dc957a7625845a685d26d9cbbc03713df10f503b8c96ff324e3",
    (92, 3): "606b6704be47db4eec5b27c49f8ec52c1320e457d03c620c1dc6a191e1d71935",
    (50, 4): "fca4fb627fea2f321b8f6a1de3780b45f1883234cbe3c23428287ded5a712a8b",
    (92, 4): "7748ebeabd52a3a36472570cb56cf1d0156663872a196242f93f7cdd6c6b76dc",
}


def synth(h, w, ch, seed=0):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w]
    base = 128 + 100 * np.sin(x / 17.0) * np.cos(y / 23.0)
    base[h // 3:h // 2, :] = 30  # hard edge
    planes = [np.clip(base + 20 * i + rng.normal(0, 3, (h, w)), 0, 255) for i in range(ch)]
    return np.stack(planes, -1).astype(np.uint8)


def png_size(a):
    buf = io.BytesIO()
    squish.to_pil(a).save(buf, "PNG", optimize=True)
    return buf.tell()


def test_lossless_roundtrip():
    for h, w, ch in [(1, 1, 3), (7, 13, 4), (64, 48, 1), (33, 65, 2), (120, 160, 3)]:
        a = synth(h, w, ch)
        d = squish.encode(a, lossless=True)
        assert np.array_equal(squish.decode(d), a), (h, w, ch)
    a = synth(256, 256, 3)
    d = squish.encode(a, lossless=True)
    assert len(d) < png_size(a), (len(d), png_size(a))


def test_lossless_edge_cases():
    rng = np.random.default_rng(2)
    cases = [np.full((300, 300, ch), v, np.uint8) for ch in (1, 2, 3, 4) for v in (0, 77, 255)]
    cases += [rng.integers(0, 256, (70, 90, ch), np.uint8) for ch in (1, 2, 3, 4)]          # noise: incompressible
    cases += [rng.integers(0, 2, (70, 90, 3), np.uint8) * 255]                              # extreme jumps
    cases += [synth(1, 700, 3), synth(700, 1, 4), synth(2, 3, 2), synth(5, 2000, 3)]
    for colors in (255, 256, 257):
        cases.append(rng.integers(0, 256, (colors, 3), np.uint8)[rng.integers(0, colors, (80, 80))])
    page = np.full((600, 800, 3), 250, np.uint8)                                            # repeated "glyphs", bigger than the sample
    glyphs = rng.integers(0, 2, (20, 12, 8, 1), np.uint8) * 200
    for i, g in enumerate(rng.integers(0, 20, 1500)):
        y, x = i // 60 * 16 + 4, i % 60 * 12 + 8
        page[y:y + 12, x:x + 8] = 250 - glyphs[g]
    cases += [page, np.vstack([page, synth(600, 800, 3)])]
    for a in cases:
        d = squish.encode(a, lossless=True)
        assert np.array_equal(squish.decode(d), a), a.shape
        assert len(d) < a.size * 1.1 + 200, (a.shape, len(d))                               # never blows up
    assert len(squish.encode(page, lossless=True)) < png_size(page) / 2
    assert squish.encode(page, 50)[:5] == b"SQI4\0"                                         # a lossy request keeps lossless when smaller


def parts(d):
    _, w, h, ch, _ = squish.read_header(d)
    y, rows, out, k, nb = ctypes.c_int(), ctypes.c_int(), [], 0, 1
    while k < nb:
        nb = squish._lib.sqi_part(d, len(d), k, ctypes.byref(y), ctypes.byref(rows))
        assert nb > 0 and y.value == sum(len(p) for p in out)
        out.append(np.empty((rows.value, w, ch), np.uint8))
        assert squish._lib.sqi_decode_part(d, len(d), k, out[-1].ctypes.data_as(ctypes.c_void_p)) == 0
        k += 1
    assert squish._lib.sqi_part(d, len(d), nb, None, None) < 0 and squish._lib.sqi_part(d, len(d), -1, None, None) < 0
    return out


def test_parts_and_preview():
    for h, w, ch, nparts, has_preview in [(511, 4200, 1, 1, False), (512, 4200, 1, 2, False), (513, 4200, 1, 2, False),
                                          (1001, 4000, 2, 3, True)]:
        a = synth(h, w, ch)
        d = squish.encode(a, lossless=True)
        assert d[14] > 0, "expected a photo file"
        assert np.array_equal(squish.decode(d), a), a.shape
        ps = parts(d)
        assert len(ps) == nparts and np.array_equal(np.concatenate(ps), a), (a.shape, len(ps))
        p = squish.preview(d)
        assert (p is not None) == has_preview, a.shape
        if p:
            small = squish.decode(p)
            assert max(small.shape[:2]) == 384 and small.shape[2] == ch
            assert abs(small[..., -1].mean() - a[..., -1].mean()) < 4 and len(p) < len(d) / 50   # alpha (color is weighted by it)
            at = squish.HEADER.size
            for bad in (d[:at] + b"\xff\xff\xff\xff" + d[at + 4:],             # length past the end
                        d[:at + 4 + 5] + b"\0\0\x40\0" + d[at + 4 + 9:],       # claims to be 16384 wide
                        d[:at + 4] + b"XXXX" + d[at + 8:]):                      # not a .sqi
                try:
                    squish.preview(bad)
                    assert False, "bad preview accepted"
                except ValueError:
                    pass
    assert squish.preview(squish.encode(synth(40, 40, 3), 80)) is None


def test_lossy():
    a = synth(256, 256, 3)
    for q in (50, 90, 95):
        d = squish.encode(a, q)
        b = squish.decode(d)
        assert b.shape == a.shape
        assert len(d) < png_size(a)
        if q >= 90:
            assert squish.psnr(a, b) > 35, (q, squish.psnr(a, b))
    rgba = synth(31, 17, 4)
    b = squish.decode(squish.encode(rgba, 80))
    assert np.array_equal(b[..., 3], rgba[..., 3])  # alpha is always lossless


def test_format_versions():
    a = synth(40, 56, 3)
    ll, lossy = squish.encode(a, lossless=True), squish.encode(a, 80)
    assert ll[:4] == b"SQI4" and lossy[:4] == b"SQI2"
    for ch, old in OLD_LOSSLESS.items():  # files written before SQI4; the same stream was also used in SQI1
        old = base64.b64decode(old)
        assert np.array_equal(squish.decode(old), synth(24, 37, ch, seed=ch))
        assert np.array_equal(squish.decode(b"SQI1" + old[4:]), synth(24, 37, ch, seed=ch))
    for (q, ch), want in LOSSY_SHA256.items():  # lossy output has not changed
        assert hashlib.sha256(squish.encode(synth(48, 40, ch, seed=ch), q)).hexdigest() == want, (q, ch)
    for bad in (b"SQI3" + ll[4:], b"SQI5" + ll[4:], b"SQI4" + lossy[4:], ll[:14] + b"\3" + ll[15:]):  # version, mode or model
        try:
            squish.decode(bad)
            assert False, "accepted"
        except ValueError:
            pass
    try:
        squish.decode(b"SQI1" + lossy[4:])  # SQI1 lossy used a different quantizer: must be refused
        assert False, "SQI1 lossy accepted"
    except ValueError:
        pass


def test_corrupt_input_does_not_crash():
    a = synth(64, 64, 3)
    rng = np.random.default_rng(1)
    gray2 = (a[..., :1] // 64) * 64  # few colors: graphics model
    files = [squish.encode(a, lossless=True), squish.encode(gray2, lossless=True), squish.encode(a, 75)]
    assert files[0][14] > 0 and files[1][14] == 0, "expected one photo and one graphics file"
    for d in files:
        for cut in (len(d) // 2, squish.HEADER.size + 10):
            try:
                squish.decode(d[:cut])
            except ValueError:
                pass
        bad = bytearray(d)
        for i in rng.integers(squish.HEADER.size + 8, len(d), 20):
            bad[i] ^= 0xFF
        try:
            squish.decode(bytes(bad))  # garbage pixels or an error are fine, a segfault is not
        except ValueError:
            pass


if __name__ == "__main__":
    test_lossless_roundtrip()
    test_lossless_edge_cases()
    test_parts_and_preview()
    test_lossy()
    test_format_versions()
    test_corrupt_input_does_not_crash()
    print("ok")
