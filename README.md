# Squish image format (`.sqi`)

An image format with two modes, plus an encoder, a decoder, a desktop viewer, a web playground, a browser extension and an npm package for web apps.

- **Lossless**: every pixel is kept exactly. In testing, files were about 40% smaller than optimized PNG on photos and about 80% smaller on screenshots, and on average smaller than lossless WebP and JPEG XL. The price is speed: decoding is slower than in those formats, about 1.7 s for an 8.6-megapixel photo (see [Benchmarks](#benchmarks)).
- **Lossy**: an 8×8 DCT like JPEG, but with a tuned quantizer, a deblocking filter and a much stronger compression stage. At equal quality, files are about 30–35% smaller than JPEG and roughly on par with WebP, HEIC and JPEG XL. AVIF is still 12–50% smaller.

The whole codec is written in C (`sqi.h`). The Python CLI, the web app, the macOS app, the Quick Look extensions, the browser extension and the npm package (both compiled to WebAssembly) all use that same code.

## Requirements

- macOS or Linux with a C compiler (`cc`, so clang or gcc)
- Python 3 with `numpy` and `Pillow`
- Node.js and npm, for the web playground, the npm package and its demo only
- Xcode command-line tools (`swiftc`), for the macOS app only
- podman (or docker), to build the browser extension's WebAssembly decoder only

`squish.py` compiles the C codec into `_sqi_coder.dylib` (or `.so` on Linux) on first import. It recompiles when any of the C sources change.

## macOS app, Quick Look and thumbnails

```sh
./build-mac.sh       # builds, installs /Applications/Squish Viewer.app and registers it
./uninstall-mac.sh   # removes the app and its Quick Look extensions
```

- **Double-click** a `.sqi` file to open it in Squish Viewer, which becomes the default app for `.sqi`. You can zoom by pinching or with ⌘+, ⌘−, ⌘0 (fit) and ⌘1 (actual pixels). **Export as PNG** is ⌘E. Large lossless photos show their built-in preview first, and the full image replaces it when it is decoded; export works from then on.
- **Encode** any image macOS can read by opening it with the app: File › Open, *Open With › Squish Viewer*, or drag it onto the window or the Dock icon.
  - Raster formats: JPEG, PNG, HEIC, TIFF, GIF, BMP, JPEG 2000, PSD, WebP, RAW and others. EXIF rotation is applied.
  - Vector formats (SVG, PDF, EPS) are rasterized at 2× their natural size.
  - The bar at the bottom has a quality slider, a lossless checkbox, and a live readout of size and bits per pixel.
  - Tick **Show Squish result** to see the compressed version.
  - **Save as .sqi…** (⌘S) saves the file.
- **Spacebar Quick Look** previews `.sqi` files in Finder, and Finder icons show **thumbnails**. Both are app extensions built from `quicklook/` and embedded in the app. They fully decode images up to 50 megapixels (12.5 for lossless `SQI4` files, which decode more slowly), because Finder decodes files without a click and a tiny file can claim a huge image. Lossless photos of 4 megapixels or more carry a small built-in preview: thumbnails normally use it, so they appear at once, and the spacebar view shows it when the photo is over the limit. Open other images over the limit in Squish Viewer.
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

`chrome-ext/` is an extension for Chrome, Brave, Edge and other Chromium browsers. It shows `.sqi` images inside web pages, both in `<img>` and in CSS (`background-image: url(x.sqi)` and other `url()` uses), and opens `.sqi` links and local files in a viewer. Right-click an image to save the original `.sqi` file. The decoder `chrome-ext/sqi.wasm` is committed prebuilt; `chrome-ext/build.sh` rebuilds it from the C sources. Load the extension unpacked: see [chrome-ext/README.md](chrome-ext/README.md). Safari is not supported.

## Use in web apps (npm package)

`npm/` is a package, `squish-image`, that shows `.sqi` images in your own web app, in any modern browser. Visitors don't need the extension. It adds about 35 KB gzipped and has no dependencies. It is not published on npm yet, so install it from this repository:

```sh
cd npm && npm pack                              # writes squish-image-0.2.0.tgz
npm install ./path/to/squish-image-0.2.0.tgz    # in your project
```

HTML, with a bundler such as Vite (without one, import the package's `index.js` by its URL):

```html
<script type="module">import 'squish-image'</script>
<sqi-img src="photo.sqi" alt="A red parrot"></sqi-img>
```

React 19, or pixels for your own code:

```jsx
import { decode } from 'squish-image'   // also defines <sqi-img>

<sqi-img src="photo.sqi" alt="A red parrot" onload={() => setReady(true)} />

const { width, height, rgba } = await decode(file)   // URL, File, Blob or bytes
```

To use ordinary `<img src="photo.sqi">` tags and CSS `url(photo.sqi)` instead, add one import:

```js
import 'squish-image/img'
```

`<sqi-img>` is sized with CSS like an `<img>`. Large lossless photos show their built-in preview first, and decoding runs in the background so the page stays responsive.

Try the demo React app:

```sh
cd npm/demo
npm install
npm run dev        # open http://localhost:1675
```

It is tested in Chromium, Firefox and WebKit (the engine behind Safari), but not yet in Safari itself or on phones. Images need JavaScript, so they don't appear in emails or link previews. Vite needs one line of configuration: see [npm/README.md](npm/README.md) for that, all options, security policy settings and limits.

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

Lossless, average file size of SQI against other formats (negative = SQI smaller). From `bench_codecs.py --lossless`, which also checks that every file decodes exactly:

| Images | PNG (optimized) | WebP (method 6) | JPEG XL (effort 7) | JPEG XL (effort 9) |
|---|---|---|---|---|
| 12 photos, not used for tuning | −43% | −17% | −7% | −5% |
| 8 screenshots, not used for tuning | −79% | −35% | −56% | −54% |
| 12 photos, used for tuning | −39% | −14% | −6% | −5% |
| 8 screenshots, used for tuning | −81% | −42% | −63% | −62% |
| 24 Kodak photos, used for tuning | −42% | −19% | −10% | −9% |

- The first two rows are the fairest test. SQI was smaller on 19 of those 20 images; on one screenshot, JPEG XL at effort 9 was 0.3% smaller.
- The Kodak result flatters SQI: those scans contain unusually few distinct colors, which its graphics model exploits. Expect about 5% against JPEG XL on photos.
- The sets are small, and the photos outside Kodak are downscaled web images. Results on full-size camera files may differ.

The small size costs time. Seconds to encode / decode, measured one at a time on an Apple laptop (JPEG XL's times include starting its tools and converting to and from PNG):

| Image | SQI | WebP | JPEG XL (effort 7) | JPEG XL (effort 9) |
|---|---|---|---|---|
| Photo, 8.6 MP | 3.9 / 1.7 | 36.1 / 0.14 | 1.7 / 0.56 | 7.8 / 0.61 |
| Screenshot, 5.2 MP | 0.26 / 0.14 | 3.5 / 0.01 | not measured | 0.8 / 0.12 |

- The photo's built-in preview decodes in a few milliseconds, so viewers show a picture almost at once.
- Screenshots decode on one thread, and the time depends on content: 0.14 to 0.64 s for the three 5.2 MP screenshots timed, but 1.25 s for a dense 1.3 MP map.
- The previous format, `SQI3`, took 13.3 / 6.5 s on the same photo and 1.2 / 0.64 s on the same screenshot. The new photo file is 0.4% larger, preview included.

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

Run `python3 squish.py bench <file>` for a quick check on your own image, or `bench_codecs.py` for the full comparison (it also needs `scipy` and the libjxl tools; `--lossless` needs only `cjxl` and `djxl`):

```sh
python3 bench_codecs.py --tools DIR photos/*.png                          # lossy, DIR holds the libjxl tools
python3 bench_codecs.py --tools DIR --lossless photos/*.png shots/*.png   # lossless sizes, one average per folder
python3 bench_codecs.py --tools DIR --lossless --times photos/*.png       # also encode and decode times
```

For a short overview of SQI next to PNG, JPEG, WebP, HEIC, JPEG XL and AVIF (features, file size and support), see [comparison.md](comparison.md).

## How it works

**Lossless**

Many small models each estimate how likely the next bit is to be 1. A logistic mixer, as in the PAQ compressors, blends the estimates, with weights that keep learning which models to trust. A final stage corrects the blended estimate using what actually happened in similar situations. It all uses integer arithmetic, so every platform decodes the same pixels. There are two sets of models:

- **Graphics** (screenshots, drawings, text) codes whole pixels.
  1. Two match models find the last place where the same surrounding pixels appeared, such as an earlier copy of a letter or icon, and suggest the pixel that followed.
  2. Those suggestions and the neighboring colors give up to 6 candidates. The coder asks "is it this one?" for each in turn.
  3. If none fits, the color is coded bit by bit.
  4. Shortcut: in flat areas, or while a long match continues, one question covers the next 16 pixels.
- **Photo** codes the difference from a prediction, one color plane at a time.
  1. A reversible YCoCg-R color transform (explained [below](#the-ycocg-r-color-transform)), or plain RGB when the transform doesn't help.
  2. Eight predictors are blended. Three of them are least-squares predictors that keep re-fitting their weights as they move through the image (each weight every 8th pixel, to save time). They also look at the planes already coded.
  3. The bits of the difference are coded with the mixer, using the neighbors, the local activity and the other planes as context.
  4. Large photos are cut into horizontal bands, about one per megapixel and at most 16, each at least 256 rows high. Bands know nothing of each other, so up to 8 are coded at the same time.
  5. Each color plane of a band has its own stream. With fewer than 4 bands, the planes also get their own threads, each following just behind the plane before it.
  6. Photos of 4 megapixels or more also store a preview: a lossy `.sqi` whose longer side is 384 pixels, which added about 0.2% to the 8.6 MP test photo.

The encoder tries both sets on four small tiles, then fully encodes with each one that came close to the best and keeps the smallest file.

Alpha in lossy files, and some very small images, use the older and faster lossless coder: four blended predictors, a bias correction like JPEG-LS, one exact-match model and adaptive binarization.

**Lossy**
1. YCbCr color, with 4:2:0 chroma below q90.
2. 8×8 DCT, then quantization with a smooth frequency-weighted matrix (`step = base × scale(q) × (1 + slope × (row + col) / 14)`; luma slope 4, chroma slope 7), scaled by JPEG's quality curve. AC levels are rounded with a deadzone (offset 0.4 instead of 0.5), and the decoder reconstructs them slightly toward zero (by 0.05 of a step), which matches how coefficients are actually distributed. These settings were tuned with `bench_codecs.py`.
3. CABAC-style coefficient coding:
   - DC is predicted with MED from the neighboring blocks.
   - The position of the last nonzero coefficient is coded with contexts taken from the neighboring blocks.
   - Significance flags and magnitudes use contexts from the frequency band, the neighboring blocks and the previous coefficient.
4. The decoder runs a deblocking filter on 8×8 block edges. It only smooths small steps between flat areas, so real edges are kept.
5. Alpha always uses the older lossless coder.

**Arithmetic coder**: a binary range coder in the LZMA style. All modes share it. Lossy and the older lossless coder give it 16-bit probabilities that combine a fast and a slow adaptation rate; the `SQI4` coder gives it the mixer's output.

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
| Big Sur Night Succulents (photo, 356×356) | 13.26 | 12.59 | −5% | RGB |
| Sonoma (smooth rendering, 1600×1600) | 5.09 | 5.58 | +10% | RGB |

On smooth, noise-free images like Sonoma, RGB is already easy to predict, and the color differences need about one extra bit of range, so the transform loses. That is why the encoder tries both and keeps RGB when the transform doesn't help. These figures are entropy estimates from a simple predictor, not file sizes. The photo models also use one color plane to predict the next, so RGB can win when the transform's advantage is small, as with Succulents.

### File layout

```
"SQI2" or "SQI4" | mode u8 (0 lossless, 1 lossy) | width u32 | height u32 | channels u8 | quality u8
then streams, each: length u32 | arithmetic-coded bytes
  SQI4 lossless: quality byte = model: 0 graphics, 1 photo in RGB, 2 photo in YCoCg
    graphics:    1 stream
    photo:       preview (a complete lossy .sqi of at most 512x512; length 0 = none),
                 then 1 stream per channel for the first band, the second band, and so on
                 (the number of bands follows from width and height)
  SQI2 lossless: 1 stream (all planes; quality byte = 1 if YCoCg was used)
  SQI2 lossy:    Y, Cb, Cr (or one gray plane) [+ alpha stream in SQI2 lossless coding]
```

The digit in the magic is the **format version** (4 for `SQI4`). `squish.py info` and `encode` print it, and the macOS app's title and status bar, Finder's Get Info (via Spotlight), the web playground and the browser extension's viewer all show it, for example as "format v4". In Python, `squish.format_version(data)` returns it.

All integers are big-endian. Lossless files are normally `SQI4`; lossy files are still `SQI2` and have not changed. Older Squish versions refuse `SQI4` files, so update the app and the extension. **`SQI3` files no longer open**: encode them again from the original image, or decode them first with the Squish version that made them. All `SQI2` files still open. Older `SQI1` files still open if they are lossless (that stream has not changed). `SQI1` lossy files used a different quantizer and are refused: re-encode them from the original image. A damaged or truncated file never crashes the decoder: it either raises an error or produces garbage pixels.

## Files

| File | Purpose |
|---|---|
| `sqi.h`, `sqi_codec.c` | codec API: container, previews, color transforms, DCT, encode/decode (C) |
| `sqi_mix.c` | lossless coder: photo and graphics models, logistic mixer (included by `sqi_codec.c`) |
| `sqi_coder.c` | range coder, lossy coefficient coder and the older lossless coder (included by `sqi_codec.c`) |
| `squish.py` | Python wrapper (ctypes), CLI and tkinter viewer |
| `SquishImage.swift` | Swift wrapper: `.sqi` to and from `CGImage`, shared by the app and the extensions |
| `app/` | Squish Viewer.app (AppKit): view, zoom, export PNG, encode to `.sqi` |
| `quicklook/` | Quick Look preview (`preview/`) and Finder thumbnail (`thumbnail/`) extensions |
| `spotlight/` | Spotlight importer (C `.mdimporter`): dimensions and metadata for Finder and search |
| `icons/` | `make-icons.swift`: draws the app and document icons, which become `.icns` files at build time |
| `build-mac.sh` / `uninstall-mac.sh` | build, sign, install and register the macOS app |
| `chrome-ext/` | Chrome / Brave extension: shows `.sqi` images in web pages (`<img>` and CSS) and opens `.sqi` links in a viewer (decoder compiled to WebAssembly). See its README |
| `npm/` | npm package `squish-image`: `<sqi-img>`, `decode()`, and support for ordinary `<img>` and CSS, for web apps. See its README |
| `npm/demo/` | React app that shows the package in use (port 1675) |
| `server.py` | local HTTP API for the web app (standard library only, port 1674) |
| `web/` | React + Vite playground (port 1673) |
| `start.sh` / `stop.sh` | start and stop the web playground in the background |
| `bench_codecs.py` | rate-distortion benchmark against JPEG, WebP, AVIF, HEIC and JPEG XL (PSNR, SSIM, Butteraugli, SSIMULACRA2); `--lossless` compares lossless file sizes |
| `test_squish.py` | round-trip, size and corrupt-input checks: `python3 test_squish.py` |
| `comparison.md` | short overview of SQI next to PNG, JPEG, WebP, HEIC, JPEG XL and AVIF |

## Limitations

- 16-bit images are reduced to 8-bit. EXIF and ICC metadata are not kept.
- Only 8×8 blocks and no intra prediction, so at low bitrates WebP, HEIC, JPEG XL and AVIF still give better quality for the same size (see `bench_codecs.py`).
- Lossless is slower than in other formats: a 24 MP mosaic of photos took 8.6 s to encode and 4.4 s to decode. Lossy took 3.1 s to encode (it also tries lossless) and 0.4 s to decode. In web pages, the browser extension needs about 0.7–1.6 s per megapixel for a lossless photo; its viewer uses several cores and opened an 8.6 MP photo in about 2 s.
- The web API listens only on localhost and is meant for local experiments. It only answers the playground (it checks the `Host` and `Origin` headers) and refuses images over Pillow's default limit of about 89 megapixels.
- The decoder accepts any size up to 268 megapixels, as the header says. A few bytes can claim a huge image, which then takes gigabytes of memory and seconds to minutes of CPU, like a "decompression bomb" in other formats. Programs that decode files without a click should set their own lower limit, as Quick Look and the browser extension do.

## Contributing

Issues and pull requests welcome.

## License

Apache License 2.0, see [LICENSE](LICENSE).
