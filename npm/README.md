# squish-image

Shows Squish (`.sqi`) images in web apps, in any modern browser. Visitors don't have to install anything. It has no dependencies and adds about 35 KB (gzipped): the C decoder compiled to WebAssembly (30 KB) and a little JavaScript.

## Install

The package is not on npm yet. Install it from a copy of this repository:

```sh
npm install ../path/to/squish/npm
```

or make a file that any project can install:

```sh
cd npm && npm pack                         # writes squish-image-0.1.0.tgz
npm install ./path/to/squish-image-0.1.0.tgz   # in your project
```

**With Vite**, add this to `vite.config.js`. Without it, the development server loses the package's `.wasm` and worker files:

```js
export default defineConfig({
  optimizeDeps: { exclude: ['squish-image'] },
})
```

If you installed from the folder instead of the `.tgz`, Vite's development server must also be allowed to read that folder: `server: { fs: { allow: ['.', '../path/to/squish/npm'] } }`.

## Show an image

```html
<script type="module">import 'squish-image'</script>

<sqi-img src="photo.sqi" alt="A red parrot"></sqi-img>
```

Without a bundler, put the package's files on your server and import its URL instead: `import '/squish-image/index.js'`.

In React 19:

```jsx
import 'squish-image'

<sqi-img src="photo.sqi" alt="A red parrot" onload={() => setReady(true)} onerror={(e) => console.warn(e.message)} />
```

Use lowercase `onload` and `onerror`: React's `onLoad` doesn't work on custom elements. For TypeScript, add `import type {} from 'squish-image/react'` once in your project.

| `<sqi-img>` | |
|---|---|
| `src` | URL of the image. A new value stops the old image and loads the new one |
| `alt` | read by screen readers and shown if the image can't load. `alt=""` marks a decorative image |
| `max-pixels` | refuse larger images. Default: 50 million, or 12.5 million for lossless `SQI4` files, because a tiny file can claim a huge image |
| `load`, `error` events | the `error` event has a `message` |
| `naturalWidth`, `naturalHeight`, `complete` | as on `<img>` |

Size it with CSS, like an `<img>`: `width`, `height`, `max-width` and `object-fit` all work. Use CSS rather than `width="…"` attributes, which do nothing here. Unlike an `<img>`, it never gets wider than its container unless you set `max-width: none`.

Large lossless photos show their small built-in preview first, then fill in band by band. Decoding runs in Web Workers, so the page stays responsive.

## Decode to pixels

```js
import { decode } from 'squish-image'

const img = await decode('photo.sqi')          // URL, ArrayBuffer, Uint8Array, Blob or File
ctx.putImageData(new ImageData(img.rgba, img.width, img.height), 0, 0)
```

`decode(source, { maxPixels, signal })` returns `{ width, height, rgba, lossless, quality, channels, version }`. It throws if the file is damaged, too large or can't be loaded. `signal` is an `AbortSignal` that stops it.

## Demo

A React app that shows each kind of image and opens your own files:

```sh
cd demo
npm install
npm run dev        # open http://localhost:1675
```

## Limits

- **Browsers:** tested in Chromium 160, Firefox and WebKit, the engine behind Safari, on a Mac. Not yet tested in Safari itself or on phones.
- **Bundlers:** tested with Vite 7. Others need to support `new URL('file', import.meta.url)`.
- **Server rendering:** importing the package on a server works, but the image appears only once the browser runs the script. `decode()` is for browsers only.
- **JavaScript is required**, so images don't appear in emails, link previews or most image search results.
- **Other domains:** the image's server must allow your site (CORS).
- **Content-Security-Policy:** `script-src` must include `'wasm-unsafe-eval'`, and `worker-src` must allow your own site. If workers are blocked, images still show, but large ones freeze the page for seconds while they decode.
- **Speed:** a 4 MP lossless photo took 1.3 to 2.8 s, depending on the browser, with its preview shown well before that. Small images took about 0.1 to 0.4 s. Lossy files decode much faster and suit most web pages better.
- `.sqi` files in ordinary `<img>` tags or CSS backgrounds are not handled. The [browser extension](../chrome-ext/README.md) does that.

## Development

`sqi.js`, `parts.js`, `worker.js`, `sqi.wasm` and `LICENSE` are copies made by `../chrome-ext/build.sh`. Change the originals, then run `../chrome-ext/build.sh npm`. `npm test` checks that the copies are current and that pixels match the C decoder (it needs Python with the packages listed in the main README).
