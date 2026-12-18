# SQI compared with other image formats

Squish (`.sqi`) is an image format with two modes. **Lossless** mode keeps every pixel exactly, and on average its files came out smaller than PNG, WebP and JPEG XL in testing, but they are slower to decode. **Lossy** mode uses an 8×8 DCT like JPEG, but adds a tuned quantizer, a CABAC-style compression stage and a deblocking filter. At equal quality, SQI files are about a third smaller than JPEG and about the same size as WebP, HEIC and JPEG XL. Only AVIF is clearly smaller. The weak point is support: only this project's own tools can open SQI files. Websites can show them with the project's JavaScript package, and Chromium browsers can with the Squish extension.

| Format | Lossless | Lossy | Alpha | SQI size vs this format, lossy (PSNR / SSIMULACRA2) | Where it opens |
|---|---|---|---|---|---|
| **SQI** | ✓ (smallest in our tests, slower to decode) | ✓ | ✓ (always lossless) | — | Squish tools only (CLI, macOS app, Quick Look, web playground, Chromium extension), and websites that add the npm package |
| PNG | ✓ | ✗ | ✓ | n/a (lossless only) | Everywhere |
| JPEG | ✗ | ✓ | ✗ | −35% / −31% | Everywhere |
| WebP | ✓ | ✓ | ✓ | +4% / −8% | All browsers |
| HEIC | ✓ (rarely used) | ✓ | ✓ | +2% / −8% | Mostly Apple |
| JPEG XL | ✓ | ✓ | ✓ | −6% / +2% | Safari, partial elsewhere |
| AVIF | ✓ | ✓ | ✓ | +33% / +12% | All major browsers |

*A negative number means the SQI file is smaller at equal quality. The figures are BD-rates from `bench_codecs.py`, run on the Kodak set plus two larger images. See the README's Benchmarks section for all metrics.*

Lossless file size, average over images not used for tuning (negative = SQI smaller), from `bench_codecs.py --lossless`:

| SQI vs | 12 photos | 8 screenshots |
|---|---|---|
| PNG (optimized) | −43% | −79% |
| WebP (method 6) | −17% | −35% |
| JPEG XL (effort 7) | −7% | −56% |
| JPEG XL (effort 9) | −5% | −54% |

SQI was not smaller every time: one screenshot was 0.3% smaller as JPEG XL at effort 9. HEIC and AVIF were not tested for lossless. SQI is also slower to open: an 8.6 MP photo takes 1.7 s to decode, against about 0.6 s for JPEG XL and 0.14 s for WebP. To hide the wait, lossless photos of 4 MP or more contain a small preview that viewers show almost at once.

In short: for lossless, SQI made the smallest files in these tests, at the cost of slower decoding. For lossy, it clearly beats JPEG, roughly matches WebP, HEIC and JPEG XL, and loses to AVIF. Browsers can't open it by themselves: a website must include the `squish-image` package (about 35 KB gzipped, needs JavaScript), or each visitor must install the extension. For most public web pages, WebP or AVIF remains the simpler choice.
