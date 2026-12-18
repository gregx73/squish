# Squish Image Viewer (Chrome / Brave extension)

Shows `.sqi` images in Chrome, Brave, Edge and other Chromium browsers. The decoder is the same C code as the rest of the project, compiled to WebAssembly.

- **Images in web pages**: `<img src="photo.sqi">` (and `srcset`) are decoded and shown like any other image.
- **Images in CSS**: any `url(photo.sqi)` in stylesheets or `style=""` attributes works: `background-image`, `background`, `content` (also on `::before`/`::after`), `list-style-image`, `mask`, `image-set(url(…) 1x)` and so on (inside `image-set()` the URL must be written as `url(…)`, not as a bare string), including rules inside `@media`. This covers `<style>` elements, linked stylesheets from any origin, and styles added later by scripts.
- **Saving the original**: right-click a `.sqi` image in a page and choose **Save original .sqi…**. The browser's own "Save image as…" saves a PNG, because the browser only has the decoded pixels. The menu item isn't there for CSS images, or for images covered by another element.
- **Opening a `.sqi` link** or typing its URL opens it in the viewer instead of downloading it.
- **Local files**: click the toolbar button, then drop a file or use **Open…**. Opening `file://…/photo.sqi` in a tab also works if you allow file access (below).
- Large lossless photos open quickly in the viewer: their built-in preview appears first, then the full image fills in band by band, decoded on several cores. An 8.6 MP photo took about 2 s.
- The viewer shows size, mode (lossless or lossy quality), format version, bits per pixel and decode time, zooms between fit and actual size, and saves as PNG.
- The viewer's background menu sets what shows through transparent pixels: checkerboard (default), white, black or a custom color. The choice is remembered, and it doesn't change the saved PNG.

## Install (unpacked)

1. Nothing to build: `sqi.wasm` and `icons/` are committed prebuilt. Run `./build.sh` only after changing the codec or the icons (needs podman for the WebAssembly decoder; `CONTAINER=docker ./build.sh` also works).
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

Then open `http://localhost:8000/test.sqi` (viewer), or a page containing `<img src="test.sqi">` or `<div style="width:300px;height:200px;background-image:url(test.sqi)"></div>`.

## Limits

- Pages whose Content-Security-Policy blocks `data:` images get a `<canvas>` in place of the `<img>`. CSS images have no such fallback and stay blank on those pages.
- CSS is rewritten once, when a stylesheet or `style` attribute appears or changes. Rules a script adds with `insertRule()` to a sheet that was already checked are not seen.
- Stylesheets inside shadow DOM are not handled.
- Images in pages are limited to 50 megapixels (12.5 for lossless `SQI4` files, which take about 0.7–1.6 s per megapixel for photos, on one core), and at most 2 decode at once, because pages decode without a click and a few bytes can claim a huge image. Larger images stay blank; open them in the viewer, which has no limit.
- Cookies are sent only when an image or stylesheet comes from the page's own origin. A page can read what the extension hands back, so another site's private `.sqi` images or styles are fetched without cookies (like a public request).
- Rules from cross-origin stylesheets can't be edited in place. The rules that use `.sqi` are copied, with the decoded image, into a stylesheet added after the page's own, so they can win over a later page rule of equal specificity. `@import` inside a cross-origin stylesheet is not followed.
- The `downloads` and `contextMenus` permissions are only for **Save original .sqi…**.
- The extension asks for access to all sites, because `.sqi` images can be on any site. You can restrict it in the extension's **Details** under **Site access**.
- Lossless files in the older `SQI3` format are refused: encode them again from the original image.
- Safari is not supported.

## Files

| File | Purpose |
|---|---|
| `manifest.json` | Manifest V3 |
| `sqi.wasm`, `sqi.js` | decoder (built from `../sqi_codec.c`) and its loader: bytes to RGBA |
| `background.js` | fetches and decodes images for pages, fetches cross-origin stylesheets as text; sends `.sqi` links and local files to the viewer |
| `swap.js` | finds `.sqi` images in `<img>` elements, stylesheets and `style` attributes and swaps in the decoded image (also used by the npm package) |
| `content.js` | runs in every page: connects `swap.js` to `background.js`, and handles the right-click menu |
| `viewer.html`, `viewer.js` | full-page viewer |
| `parts.js`, `worker.js` | decode bands of large photos in parallel for the viewer |
| `build.sh` | builds `sqi.wasm` and `icons/`, and copies the decoder files to the [npm package](../npm/README.md) |
