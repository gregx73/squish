import io

import numpy as np


import squish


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
    assert ll[:4] == lossy[:4] == b"SQI2"
    assert np.array_equal(squish.decode(b"SQI1" + ll[4:]), a)  # lossless stream is unchanged since SQI1
    try:
        squish.decode(b"SQI1" + lossy[4:])  # SQI1 lossy used a different quantizer: must be refused
        assert False, "SQI1 lossy accepted"
    except ValueError:
        pass


def test_corrupt_input_does_not_crash():
    a = synth(64, 64, 3)
    rng = np.random.default_rng(1)
    for d in (squish.encode(a, lossless=True), squish.encode(a, 75)):
        for cut in (len(d) // 2, squish.HEADER.size + 10):
            try:
                squish.decode(d[:cut])
            except ValueError:
                pass
        bad = bytearray(d)
        for i in rng.integers(squish.HEADER.size + 8, len(d), 20):
            bad[i] ^= 0xFF
        squish.decode(bytes(bad))  # garbage pixels are fine, a segfault is not


if __name__ == "__main__":
    test_lossless_roundtrip()
    test_lossy()
    test_format_versions()
    test_corrupt_input_does_not_crash()
    print("ok")
