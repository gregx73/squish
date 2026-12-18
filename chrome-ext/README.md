# Squish Image Viewer (Chrome / Brave extension)

Shows `.sqi` images in Chrome, Brave, Edge and other Chromium browsers. The decoder is the same C code as the rest of the project, compiled to WebAssembly.

- **Images in web pages**: `<img src="photo.sqi">` (and `srcset`) are decoded and shown like any other image.
- **Opening a `.sqi` link** or typing its URL opens it in the viewer instead of downloading it.
- **Local files**: click the toolbar button, then drop a file or use **Open…**. Opening `file://…/photo.sqi` in a tab also works if you allow file access (below).
- The viewer shows size, mode (lossless or lossy quality), bits per pixel and decode time, zooms between fit and actual size, and saves as PNG.

## Install (unpacked)

1. Build the generated files once: `./build.sh` (needs podman for the WebAssembly decoder; `CONTAINER=docker ./build.sh` also works).
2. Open `chrome://extensions` (Brave: `brave://extensions`) and turn on **Developer mode**.
3. Click **Load unpacked** and pick this `chrome-ext` folder.
4. Optional, for local files: open the extension's **Details** and turn on **Allow access to file URLs**.

After changing the codec, run `./build.sh wasm` and press the reload button on the extension's card.

## Try it

```sh
cd ..                                   # project root
python3 squish.py encode photo.png test.sqi
python3 -m http.server 8000
```

Then open `http://localhost:8000/test.sqi` (viewer), or a page containing `<img src="test.sqi">`.

## Limits

- CSS `background-image: url(x.sqi)` is not handled, only `<img>`.
- Pages whose Content-Security-Policy blocks `data:` images get a `<canvas>` in place of the `<img>`.
- The extension asks for access to all sites, because `.sqi` images can be on any site. You can restrict it in the extension's **Details** under **Site access**.
- Safari is not supported.

## Files

| File | Purpose |
|---|---|
| `manifest.json` | Manifest V3 |
| `sqi.wasm`, `sqi.js` | decoder (built from `../sqi_codec.c`) and its loader: bytes to RGBA |
| `background.js` | fetches and decodes images for pages; sends `.sqi` links and local files to the viewer |
| `content.js` | finds `.sqi` `<img>` elements and swaps in the decoded image |
| `viewer.html`, `viewer.js` | full-page viewer |
| `build.sh` | builds `sqi.wasm` and `icons/` |
