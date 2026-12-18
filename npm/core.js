// Loading, size limits and decoding queues, shared by index.js and img.js.
import { decodeParts } from './parts.js'
import { sqiInfo } from './sqi.js'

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

export async function open(source, maxPixels, signal) {
  const bytes = await read(source, signal), info = await sqiInfo(bytes), max = maxPixels ?? defaultLimit(info)
  if (info.width * info.height > max) throw new Error(`${info.width} × ${info.height} is larger than the limit of ${max / 1e6} megapixels (see maxPixels)`)
  return { bytes, info }
}

// One large image at a time, since each may use a worker per CPU core. Small ones have their own queue, so they never
// wait for a large one.
const last = { large: Promise.resolve(), small: Promise.resolve() }
export function decodeInTurn(bytes, info, signal, onPart) {
  const queue = info.parts > 1 ? 'large' : 'small'
  const r = last[queue].then(() => {
    signal?.throwIfAborted()
    return decodeParts(bytes, info, onPart, { always: true, signal })
  })
  last[queue] = r.catch(() => {})
  return r
}
