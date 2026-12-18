// import 'squish-image/img': ordinary <img src="photo.sqi"> and CSS url(photo.sqi) work, also when added later.
import './swap.js'
import { decodeInTurn, open } from './core.js'
import { decodeSqi } from './sqi.js'

const { squishSwap } = globalThis
delete globalThis.squishSwap

const png = (width, height, draw) => {
  const canvas = document.createElement('canvas')
  canvas.width = width
  canvas.height = height
  draw(canvas.getContext('2d'))
  return canvas
}

// ponytail: decoded images are kept (as PNG) until the page closes; revoke unused ones if long-lived pages need it
const cache = new Map()   // .sqi URL -> Promise<blob: URL>

async function toUrl(url, onPreview) {
  const { bytes, info } = await open(url), { width, height } = info
  if (info.preview && onPreview) {
    const small = await decodeSqi(info.preview)
    const data = png(small.width, small.height, (c) => c.putImageData(new ImageData(small.rgba, small.width, small.height), 0, 0)).toDataURL()
    // the SVG gives the preview the full image's dimensions, so the page does not jump when that replaces it
    onPreview(`data:image/svg+xml,${encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}"><image href="${data}" width="${width}" height="${height}" preserveAspectRatio="none"/></svg>`)}`)
  }
  const canvas = png(width, height, () => {}), ctx = canvas.getContext('2d')
  await decodeInTurn(bytes, info, undefined, ({ y, rows, rgba }) => ctx.putImageData(new ImageData(rgba, width, rows), 0, y))
  const blob = await new Promise((resolve) => canvas.toBlob(resolve))
  if (!blob) throw new Error('too large for this browser')
  return URL.createObjectURL(blob)
}

function decode(url, onPreview) {
  if (!cache.has(url)) {
    const p = toUrl(url, onPreview)
    p.catch(() => cache.delete(url))   // try again next time
    cache.set(url, p)
  }
  return cache.get(url)
}

if (globalThis.document) squishSwap({ decode })   // on a server: nothing to do
