// Show Squish (.sqi) images in web apps: <sqi-img src="photo.sqi" alt="..."> and decode().
// sqi.js, parts.js, worker.js and sqi.wasm are copies from ../chrome-ext (run ../chrome-ext/build.sh npm).
import { decodeParts } from './parts.js'
import { decodeSqi, sqiInfo } from './sqi.js'

// A few bytes can claim a huge image. Lossless SQI4 files decode several times slower: lower limit.
const defaultLimit = (info) => (info.version >= 4 ? 12_500_000 : 50_000_000)

async function read(source, signal) {
  if (source instanceof Uint8Array) return source
  if (source instanceof ArrayBuffer) return new Uint8Array(source)
  if (source instanceof Blob) return new Uint8Array(await source.arrayBuffer())
  const res = await fetch(source, { signal })
  if (!res.ok) throw new Error(`HTTP ${res.status}`)
  return new Uint8Array(await res.arrayBuffer())
}

async function open(source, maxPixels, signal) {
  const bytes = await read(source, signal), info = await sqiInfo(bytes), max = maxPixels ?? defaultLimit(info)
  if (info.width * info.height > max) throw new Error(`${info.width} × ${info.height} is larger than the limit of ${max / 1e6} megapixels (see maxPixels)`)
  return { bytes, info }
}

// One large image at a time, since each may use a worker per CPU core. Small ones have their own queue, so they never
// wait for a large one.
const last = { large: Promise.resolve(), small: Promise.resolve() }
function decodeInTurn(bytes, info, signal, onPart) {
  const queue = info.parts > 1 ? 'large' : 'small'
  const r = last[queue].then(() => {
    signal?.throwIfAborted()
    return decodeParts(bytes, info, onPart, { always: true, signal })
  })
  last[queue] = r.catch(() => {})
  return r
}

/** URL, ArrayBuffer, Uint8Array, Blob or File -> { width, height, rgba, lossless, quality, channels, version } */
export async function decode(source, { maxPixels, signal } = {}) {
  const { bytes, info } = await open(source, maxPixels, signal)
  const { width, height, lossless, quality, channels, version } = info
  const rgba = new Uint8ClampedArray(width * height * 4)
  await decodeInTurn(bytes, info, signal, (part) => rgba.set(part.rgba, part.y * width * 4))
  return { width, height, rgba, lossless, quality: lossless ? null : quality, channels, version }
}

// On a server (Next.js and others) there is no HTMLElement: the import works, the element is defined in the browser.
export class SqiImg extends (globalThis.HTMLElement ?? class {}) {
  static observedAttributes = ['src', 'alt', 'max-pixels']
  #canvas = document.createElement('canvas')
  #message = document.createElement('span')
  #style = new CSSStyleSheet()
  #run = null   // AbortController of the current load
  #complete = false

  constructor() {
    super()
    const root = this.attachShadow({ mode: 'open' })
    root.adoptedStyleSheets = [this.#style]
    this.#canvas.setAttribute('role', 'img')
    root.append(this.#canvas, this.#message)
    this.#reset()
  }

  get src() { return this.getAttribute('src') ?? '' }
  set src(v) { this.setAttribute('src', v) }
  get alt() { return this.getAttribute('alt') ?? '' }
  set alt(v) { this.setAttribute('alt', v) }
  get naturalWidth() { return this.#canvas.hidden ? 0 : this.#canvas.width }
  get naturalHeight() { return this.#canvas.hidden ? 0 : this.#canvas.height }
  get complete() { return this.#complete }

  connectedCallback() { if (!this.#complete) this.#load() }
  disconnectedCallback() { this.#run?.abort() }
  attributeChangedCallback(name, old, value) {
    if (name === 'alt') {
      if (value) this.#canvas.setAttribute('aria-label', value); else this.#canvas.removeAttribute('aria-label')
      // like <img>: alt="" marks a decorative image
      if (value === '') this.#canvas.setAttribute('aria-hidden', 'true'); else this.#canvas.removeAttribute('aria-hidden')
    } else if (old !== value) {
      this.#complete = false
      if (this.isConnected) this.#load()
    }
  }

  // The host takes the image's proportions, so width or height alone in CSS scales it like an <img>.
  #reset(ratio = 'auto') {
    this.#style.replaceSync(`:host { display: inline-block; max-width: 100%; aspect-ratio: ${ratio} } :host([hidden]) { display: none }
      canvas { display: block; width: 100%; height: 100%; object-fit: inherit; object-position: inherit } [hidden] { display: none }`)
    this.#canvas.hidden = ratio === 'auto'
    this.#message.textContent = ''
  }

  async #load() {
    this.#run?.abort()
    const { signal } = (this.#run = new AbortController()), src = this.getAttribute('src'), max = this.getAttribute('max-pixels')
    if (!src) return this.#reset()
    try {
      const { bytes, info } = await open(new URL(src, this.ownerDocument.baseURI), max ? Number(max) : undefined, signal)
      const small = info.preview && await decodeSqi(info.preview)
      signal.throwIfAborted()
      const canvas = this.#canvas, ctx = canvas.getContext('2d')
      canvas.width = info.width
      canvas.height = info.height
      this.#reset(`${info.width} / ${info.height}`)
      if (small) {   // large photo: show the preview, then each band as it is decoded
        const tmp = document.createElement('canvas')
        tmp.width = small.width
        tmp.height = small.height
        tmp.getContext('2d').putImageData(new ImageData(small.rgba, small.width, small.height), 0, 0)
        ctx.drawImage(tmp, 0, 0, info.width, info.height)
      }
      await decodeInTurn(bytes, info, signal, ({ y, rows, rgba }) => ctx.putImageData(new ImageData(rgba, info.width, rows), 0, y))
      signal.throwIfAborted()
      this.#complete = true
      this.dispatchEvent(new Event('load'))
    } catch (error) {
      if (signal.aborted) return   // a newer src, or removed from the page
      this.#reset()
      this.#message.textContent = this.alt
      this.#complete = true
      this.dispatchEvent(new ErrorEvent('error', { message: String(error.message || error), error }))
    }
  }
}

if (globalThis.customElements && !customElements.get('sqi-img')) customElements.define('sqi-img', SqiImg)
