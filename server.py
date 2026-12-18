#!/usr/bin/env python3
"""Local HTTP API for the Squish web playground (stdlib only). Listens on 127.0.0.1:1674.

POST /api/encode?quality=85&lossless=0   body: image file bytes  -> JSON (see _encode)
POST /api/decode                         body: .sqi bytes         -> JSON (see _decode)
"""
import base64
import hashlib
import io
import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

from PIL import Image

import squish

PORT = 1674
MAX_BODY = 200 * 1024 * 1024
# Pillow's default MAX_IMAGE_PIXELS (~89 MP) stays: it refuses decompression bombs. .sqi uploads get the same cap.
# Only the playground may call this API: Host stops DNS rebinding, Origin stops other websites' requests.
ALLOWED_HOSTS = {f"{h}:{p}" for h in ("localhost", "127.0.0.1") for p in (1673, PORT)}   # 1673: Vite's proxy
ALLOWED_ORIGINS = {"http://localhost:1673", "http://127.0.0.1:1673"}


def _png(a, level=1):
    buf = io.BytesIO()
    squish.to_pil(a).save(buf, "PNG", compress_level=level)
    return buf.getvalue()


_lock = threading.Lock()
_cache = {}  # sha1 -> (pixels, png size); per upload, so slider moves skip decode + PNG timing


def _load(raw):
    key = hashlib.sha1(raw).hexdigest()
    with _lock:
        if key in _cache:
            return _cache[key]
    a = squish.load_image(io.BytesIO(raw))
    buf = io.BytesIO()
    squish.to_pil(a).save(buf, "PNG", optimize=True)
    with _lock:
        if len(_cache) >= 16:  # ponytail: FIFO eviction, fine for a local playground
            _cache.pop(next(iter(_cache)))
        _cache[key] = (a, buf.tell())
        return _cache[key]


def _info(data, a, ms):
    mode, w, h, ch, q = squish.read_header(data)
    return {"format_version": squish.format_version(data), "width": w, "height": h, "channels": ch,
            "mode": "lossless" if mode == squish.LOSSLESS else "lossy",
            "quality": None if mode == squish.LOSSLESS else q,
            "sqi_bytes": len(data), "bpp": len(data) * 8 / (w * h), "decode_ms": ms,
            "decoded_png_b64": base64.b64encode(_png(a)).decode()}


def _encode(raw, quality, lossless):
    a, png_bytes = _load(raw)
    t0 = time.perf_counter()
    data = squish.encode(a, quality, lossless)
    t1 = time.perf_counter()
    b = squish.decode(data)
    t2 = time.perf_counter()
    p = squish.psnr(a[..., :min(3, a.shape[2])], b[..., :min(3, a.shape[2])])
    out = _info(data, b, round((t2 - t1) * 1000))
    out.update(png_bytes=png_bytes, encode_ms=round((t1 - t0) * 1000),
               psnr=None if p == float("inf") else round(p, 2),
               sqi_b64=base64.b64encode(data).decode())
    return out


def _decode(raw):
    _, w, h, _, _ = squish.read_header(raw)
    if w * h > Image.MAX_IMAGE_PIXELS:
        raise ValueError(f"{w} x {h} is larger than the {Image.MAX_IMAGE_PIXELS:,} pixel limit")
    t0 = time.perf_counter()
    b = squish.decode(raw)
    return _info(raw, b, round((time.perf_counter() - t0) * 1000))


class Handler(BaseHTTPRequestHandler):
    def _json(self, code, obj):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        origin = self.headers.get("Origin")
        if self.headers.get("Host") not in ALLOWED_HOSTS or (origin is not None and origin not in ALLOWED_ORIGINS):
            return self._json(403, {"error": "forbidden"})
        url = urlparse(self.path)
        n = int(self.headers.get("Content-Length") or 0)
        if n <= 0 or n > MAX_BODY:
            return self._json(413 if n > MAX_BODY else 400, {"error": "empty or too large body"})
        raw = self.rfile.read(n)
        try:
            if url.path == "/api/encode":
                qs = parse_qs(url.query)
                q = int(qs.get("quality", ["85"])[0])
                lossless = qs.get("lossless", ["0"])[0] in ("1", "true")
                return self._json(200, _encode(raw, q, lossless))
            if url.path == "/api/decode":
                return self._json(200, _decode(raw))
            return self._json(404, {"error": "not found"})
        except (ValueError, OSError, Image.DecompressionBombError) as e:  # bad/unsupported input
            return self._json(400, {"error": str(e) or type(e).__name__})

    def log_message(self, format, *args):
        pass


if __name__ == "__main__":
    print(f"squish api on http://127.0.0.1:{PORT}")
    ThreadingHTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
