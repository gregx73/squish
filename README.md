# Squish image format (`.sqi`)

An image format with two modes, plus an encoder, a decoder, a desktop viewer, a web playground and a browser extension.

- **Lossless**: every pixel is kept exactly. Files came out 30–50% smaller than optimized PNG in testing.
- **Lossy**: an 8×8 DCT like JPEG, but with a tuned quantizer, a deblocking filter and a much stronger compression stage. At equal quality, files are about 30–35% smaller than JPEG and roughly on par with WebP, HEIC and JPEG XL. AVIF is still 12–50% smaller.

The whole codec is written in C (`sqi.h`). The Python CLI, the web app, the macOS app, the Quick Look extensions and the browser extension (compiled to WebAssembly) all use that same code.

## Requirements

- macOS or Linux with a C compiler (`cc`, so clang or gcc)
- Python 3 with `numpy` and `Pillow`
- Node.js and npm, for the web playground only
- Xcode command-line tools (`swiftc`), for the macOS app only
- podman (or docker), to build the browser extension's WebAssembly decoder only

`squish.py` compiles the C codec into `_sqi_coder.dylib` (or `.so` on Linux) on first import. It recompiles when any of the C sources change.

## macOS app, Quick Look and thumbnails

```sh
./build-mac.sh       # builds, installs /Applications/Squish Viewer.app and registers it
./uninstall-mac.sh   # removes the app and its Quick Look extensions
```

- **Double-click** a `.sqi` file to open it in Squish Viewer, which becomes the default app for `.sqi`. You can zoom by pinching or with ⌘+, ⌘−, ⌘0 (fit) and ⌘1 (actual pixels). **Export as PNG** is ⌘E.
- **Encode** any image macOS can read by opening it with the app: File › Open, *Open With › Squish Viewer*, or drag it onto the window or the Dock icon.
  - Raster formats: JPEG, PNG, HEIC, TIFF, GIF, BMP, JPEG 2000, PSD, WebP, RAW and others. EXIF rotation is applied.
  - Vector formats (SVG, PDF, EPS) are rasterized at 2× their natural size.
  - The bar at the bottom has a quality slider, a lossless checkbox, and a live readout of size and bits per pixel.
  - Tick **Show Squish result** to see the compressed version.
  - **Save as .sqi…** (⌘S) saves the file.
- **Spacebar Quick Look** previews `.sqi` files in Finder, and Finder icons show **thumbnails**. Both are app extensions built from `quicklook/` and embedded in the app. They skip images over 50 megapixels, because Finder decodes files without a click and a tiny file can claim a huge image; open those in Squish Viewer.
- **Dimensions in Finder:** a Spotlight importer (`spotlight/`) reads the `.sqi` header and reports the width × height, alpha and mode. Finder then shows "6000 × 4000" under the file name, as it does for other images (turn on *View › Show View Options › Show item info*), and Get Info shows the same details. The build re-indexes existing `.sqi` files.

Notes:
- The build is signed ad hoc, which is enough to run it on your own Mac. If macOS ever ignores the extensions, sign in to Xcode with an Apple ID and rebuild with `SIGN_ID="Apple Development" ./build-mac.sh`.
- Finder caches thumbnails. If an icon looks stale, run `qlmanage -r cache` or relaunch Finder.
- The file type is declared as `io.github.gregx73.squish.sqi`.
- The icons are drawn in code by `icons/make-icons.swift`, and `build-mac.sh` regenerates them on every build. The app icon is a photo squeezed between [ ] brackets, with arrows pushing in from both sides. `.sqi` files get a page icon with the same motif and an "SQI" label. Finder caches icons, so if an old icon lingers, run `killall Finder`.

## Web playground

```sh
./start.sh     # installs web deps on first run, starts everything in the background
               # open http://localhost:1673
./stop.sh      # stops the UI (port 1673) and the API (port 1674)
```

- Pick or drag in photos (any format Pillow can read) or existing `.sqi` files.
- Turn **Lossless** on or off and move the **Quality** slider (1–100). The image is re-encoded on the server.
- Compare the original and Squish versions with the split slider. Switch to **100%** to look at artifacts pixel by pixel.
- The stats show the format version, the PNG size, the SQI size and its percentage of PNG, PSNR (or "bit-exact"), bits per pixel and the encode/decode times.
- You can download the `.sqi` file or the decoded PNG.

The log is written to `squish-web.log`. For development, `cd web && npm run dev` runs the same thing in the foreground: Vite starts and stops the Python API itself.

## Browser extension

`chrome-ext/` is an extension for Chrome, Brave, Edge and other Chromium browsers. It shows `.sqi` images inside web pages, both in `<img>` and in CSS (`background-image: url(x.sqi)` and other `url()` uses), and opens `.sqi` links and local files in a viewer. The decoder `chrome-ext/sqi.wasm` is committed prebuilt; `chrome-ext/build.sh` rebuilds it from the C sources. Load the extension unpacked: see [chrome-ext/README.md](chrome-ext/README.md). Safari is not supported.

## Command line

```sh
python3 squish.py encode photo.jpg photo.sqi            # lossy, quality 85
python3 squish.py encode photo.jpg photo.sqi -q 95      # higher quality
python3 squish.py encode logo.png logo.sqi --lossless   # bit-exact
python3 squish.py decode photo.sqi photo.png            # back to PNG (or any extension Pillow writes)
python3 squish.py view photo.sqi                        # desktop viewer (Esc closes)
python3 squish.py info photo.sqi                        # format version, size, mode, bits per pixel
python3 squish.py bench photo.jpg                       # compare against PNG and JPEG
```

Notes:
- Lossy mode also tries lossless and keeps whichever file is smaller, which often happens with screenshots and graphics. The result can therefore be lossless even if you asked for lossy.
- A fully opaque alpha channel is dropped. Real transparency is always stored without loss, in both modes.
- Below q90, color is stored at half resolution (4:2:0). From q90 up it is stored at full resolution (4:4:4).

### Python API

```python
import squish
pixels = squish.load_image("photo.jpg")          # uint8 array HxW[xC]
data = squish.encode(pixels, quality=85)         # or lossless=True
restored = squish.decode(data)                   # uint8 array HxWxC
```

## Benchmarks

Lossless, against optimized PNG:

| Image | PNG (optimized) | SQI lossless |
|---|---|---|
| Photo 6000×4000 | 32.7 MB | 20.0 MB (61%) |
| Illustration 2818×1702, RGBA | 48 KB | 28 KB (59%) |
| Screenshot 1868×159 | 42 KB | 20 KB (48%) |

Lossy, BD-rate of SQI against other formats: the average file-size difference at equal quality, over the Kodak 24 photos plus two larger images (negative = SQI smaller). From `bench_codecs.py`.

| SQI vs | PSNR | SSIM | Butteraugli | SSIMULACRA2 |
|---|---|---|---|---|
| JPEG | −35% | −29% | −30% | −31% |
| JPEG 4:4:4 | −38% | −36% | −36% | −34% |
| WebP | +4% | +6% | −3% | −8% |
| HEIC | +2% | +13% | −6% | −8% |
| JPEG XL | −6% | 0% | +2% | +2% |
| AVIF | +33% | +41% | +16% | +12% |
| AVIF 4:4:4 | +50% | +40% | +17% | +18% |

Run `python3 squish.py bench <file>` for a quick check on your own image, or `bench_codecs.py` for the full comparison.

For a short overview of SQI next to PNG, JPEG, WebP, HEIC, JPEG XL and AVIF (features, file size and support), see [comparison.md](comparison.md).

## How it works

**Lossless**
1. A reversible YCoCg-R color transform (explained [below](#the-ycocg-r-color-transform)). The encoder tests it on a crop and keeps plain RGB when the transform doesn't help.
2. Each pixel is predicted by blending four predictors (MED, average, diagonal, gradient). Each predictor is weighted by 1/error² over the neighboring pixels.
3. The prediction gets a bias correction for each context, in the style of JPEG-LS.
4. An exact-match model hashes the neighboring pixels and remembers the whole pixel that last followed that pattern. When it matches, one flag replaces all the residuals. This is how Squish beats PNG on graphics and text.
5. Residuals are coded with adaptive binarization: a zero flag, a sign, an Exp-Golomb bucket and mantissa bits. The context is chosen from local activity and, for the chroma planes, the luma error.

**Lossy**
1. YCbCr color, with 4:2:0 chroma below q90.
2. 8×8 DCT, then quantization with a smooth frequency-weighted matrix (`step = base × scale(q) × (1 + slope × (row + col) / 14)`; luma slope 4, chroma slope 7), scaled by JPEG's quality curve. AC levels are rounded with a deadzone (offset 0.4 instead of 0.5), and the decoder reconstructs them slightly toward zero (by 0.05 of a step), which matches how coefficients are actually distributed. These settings were tuned with `bench_codecs.py`.
3. CABAC-style coefficient coding:
   - DC is predicted with MED from the neighboring blocks.
   - The position of the last nonzero coefficient is coded with contexts taken from the neighboring blocks.
   - Significance flags and magnitudes use contexts from the frequency band, the neighboring blocks and the previous coefficient.
4. The decoder runs a deblocking filter on 8×8 block edges. It only smooths small steps between flat areas, so real edges are kept.
5. Alpha always uses the lossless coder.

**Arithmetic coder**: a binary range coder in the LZMA style. It uses 16-bit probabilities that combine a fast and a slow adaptation rate.

### The YCoCg-R color transform

YCoCg-R rewrites each pixel's color so it compresses better, without losing anything. A normal pixel stores red, green and blue. In photos those three rise and fall together with light and shadow, so RGB stores much the same information three times. YCoCg-R stores one brightness number and two color differences instead:

- **Y**: brightness.
- **Co**: orange versus blue (red minus blue).
- **Cg**: green versus purple (green minus the average of red and blue).

Most of the detail ends up in Y, and Co and Cg tend to be small and steady. A gray pixel (100, 100, 100) becomes Y=100, Co=0, Cg=0. The "R" stands for *reversible*: the conversion uses only whole-number adding, subtracting and halving, so it undoes exactly, bit for bit. JPEG's YCbCr rounds, which is fine for lossy mode but not for lossless.

```
forward:  Co = R - B    t = B + (Co >> 1)    Cg = G - t    Y = t + (Cg >> 1)
inverse:  t = Y - (Cg >> 1)    G = Cg + t    B = t - (Co >> 1)    R = B + Co
```

Three neighboring pixels from a photo show the effect. In RGB all three numbers wobble; in YCoCg-R only the small color numbers move:

| RGB (R, G, B) | YCoCg-R (Y, Co, Cg) |
|---|---|
| 217, 149, 168 | 170, 49, −43 |
| 216, 149, 169 | 170, 47, −43 |
| 216, 148, 170 | 170, 46, −45 |

How much it saves depends on the image. The table shows bits per pixel left after predicting each pixel from its neighbors (lower is smaller), measured on macOS's built-in wallpapers. The last column is what Squish's lossless encoder chose, read from the file header:

| Image | RGB | YCoCg-R | Change | Squish picked |
|---|---|---|---|---|
| Big Sur Coastline (photo, 356×356) | 13.35 | 8.88 | −34% | YCoCg-R |
| Catalina Rock (photo, 354×354) | 17.96 | 11.14 | −38% | YCoCg-R |
| Big Sur Night Succulents (photo, 356×356) | 13.26 | 12.59 | −5% | YCoCg-R |
| Sonoma (smooth rendering, 1600×1600) | 5.11 | 5.60 | +10% | RGB |

On smooth, noise-free images like Sonoma, RGB is already easy to predict, and the color differences need about one extra bit of range, so the transform loses. That is why the encoder tries it on a crop first and keeps RGB when it doesn't help. These figures are entropy estimates, not exact file sizes.

### File layout

```
"SQI2" | mode u8 (0 lossless, 1 lossy) | width u32 | height u32 | channels u8 | quality u8
then streams, each: length u32 | arithmetic-coded bytes
  lossless: 1 stream (all planes; quality byte = 1 if YCoCg was used)
  lossy:    Y, Cb, Cr (or one gray plane) [+ alpha stream in lossless coding]
```

The digit in the magic is the **format version** (2 for `SQI2`). `squish.py info` and `encode` print it, and the macOS app's title and status bar, Finder's Get Info (via Spotlight), the web playground and the browser extension's viewer all show it as "format v2". In Python, `squish.format_version(data)` returns it.

All integers are big-endian. Older `SQI1` files still open if they are lossless (that stream has not changed). `SQI1` lossy files used a different quantizer and are refused: re-encode them from the original image. A damaged or truncated file never crashes the decoder: it either raises an error or produces garbage pixels.

## Files

| File | Purpose |
|---|---|
| `sqi.h`, `sqi_codec.c` | codec API: container, color transforms, DCT, encode/decode (C) |
| `sqi_coder.c` | entropy coder and context models (included by `sqi_codec.c`) |
| `squish.py` | Python wrapper (ctypes), CLI and tkinter viewer |
| `SquishImage.swift` | Swift wrapper: `.sqi` to and from `CGImage`, shared by the app and the extensions |
| `app/` | Squish Viewer.app (AppKit): view, zoom, export PNG, encode to `.sqi` |
| `quicklook/` | Quick Look preview (`preview/`) and Finder thumbnail (`thumbnail/`) extensions |
| `spotlight/` | Spotlight importer (C `.mdimporter`): dimensions and metadata for Finder and search |
| `icons/` | `make-icons.swift`: draws the app and document icons, which become `.icns` files at build time |
| `build-mac.sh` / `uninstall-mac.sh` | build, sign, install and register the macOS app |
| `chrome-ext/` | Chrome / Brave extension: shows `.sqi` images in web pages (`<img>` and CSS) and opens `.sqi` links in a viewer (decoder compiled to WebAssembly). See its README |
| `server.py` | local HTTP API for the web app (standard library only, port 1674) |
| `web/` | React + Vite playground (port 1673) |
| `start.sh` / `stop.sh` | start and stop the web playground in the background |
| `bench_codecs.py` | rate-distortion benchmark against JPEG, WebP, AVIF, HEIC and JPEG XL (PSNR, SSIM, Butteraugli, SSIMULACRA2) |
| `test_squish.py` | round-trip, size and corrupt-input checks: `python3 test_squish.py` |
| `comparison.md` | short overview of SQI next to PNG, JPEG, WebP, HEIC, JPEG XL and AVIF |

## Limitations

- 16-bit images are reduced to 8-bit. EXIF and ICC metadata are not kept.
- Only 8×8 blocks and no intra prediction, so at low bitrates WebP, HEIC, JPEG XL and AVIF still give better quality for the same size (see `bench_codecs.py`).
- Speed on a 24 MP photo: lossy decoding takes about 0.5 s and lossless decoding about 3 s. Lossy encoding takes about 3 s, because it also tries lossless.
- The web API listens only on localhost and is meant for local experiments. It only answers the playground (it checks the `Host` and `Origin` headers) and refuses images over Pillow's default limit of about 89 megapixels.
- The decoder accepts any size up to 268 megapixels, as the header says. A few bytes can claim a huge image, which then takes gigabytes of memory and seconds to minutes of CPU, like a "decompression bomb" in other formats. Programs that decode files without a click should set their own lower limit, as Quick Look and the browser extension do.

## Contributing

Issues and pull requests welcome.

## License

Apache License 2.0, see [LICENSE](LICENSE).
