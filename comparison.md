# SQI compared with other image formats

Squish (`.sqi`) is an image format with two modes. **Lossless** mode keeps every pixel exactly, and its files came out 30–50% smaller than optimized PNG in testing. **Lossy** mode uses an 8×8 DCT like JPEG, but adds a tuned quantizer, a CABAC-style compression stage and a deblocking filter. At equal quality, SQI files are about a third smaller than JPEG and about the same size as WebP, HEIC and JPEG XL. Only AVIF is clearly smaller. The weak point is support: only this project's own tools can open SQI files, plus Chromium browsers that have the Squish extension installed.

| Format | Lossless | Lossy | Alpha | SQI size vs this format, lossy (PSNR / SSIMULACRA2) | Where it opens |
|---|---|---|---|---|---|
| **SQI** | ✓ (30–50% smaller than PNG) | ✓ | ✓ (always lossless) | — | Squish tools only (CLI, macOS app, Quick Look, web playground, Chromium extension) |
| PNG | ✓ | ✗ | ✓ | n/a (lossless only) | Everywhere |
| JPEG | ✗ | ✓ | ✗ | −35% / −31% | Everywhere |
| WebP | ✓ | ✓ | ✓ | +4% / −8% | All browsers |
| HEIC | ✓ (rarely used) | ✓ | ✓ | +2% / −8% | Mostly Apple |
| JPEG XL | ✓ | ✓ | ✓ | −6% / +2% | Safari, partial elsewhere |
| AVIF | ✓ | ✓ | ✓ | +33% / +12% | All major browsers |

*A negative number means the SQI file is smaller at equal quality. The figures are BD-rates from `bench_codecs.py`, run on the Kodak set plus two larger images. See the README's Benchmarks section for all metrics.*

In short: SQI clearly beats PNG and JPEG, matches the modern formats, and loses only to AVIF. It is not a format to publish on the web: browsers can't open it unless each visitor has installed the extension.
