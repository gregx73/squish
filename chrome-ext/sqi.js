// Loads sqi.wasm (the C decoder from sqi_codec.c, built by build.sh) and decodes .sqi bytes to RGBA.
// Works in the service worker and in extension pages.

let mod

async function load() {
  const module = await WebAssembly.compileStreaming(fetch(new URL('sqi.wasm', import.meta.url)))
  // Standalone wasm asks for a few WASI/env functions (exit, memory-growth notice, ...): none matter for
  // decoding, so stub every import it declares instead of hard-coding a list that changes between compilers.
  const imports = {}
  for (const { module: m, name, kind } of WebAssembly.Module.imports(module)) {
    if (kind !== 'function') throw new Error(`sqi.wasm imports ${kind} ${m}.${name}`)
    imports[m] ??= {}
    imports[m][name] = name === 'proc_exit' ? (c) => { throw new Error(`sqi.wasm exited (${c})`) } : () => 0
  }
  const { exports } = await WebAssembly.instantiate(module, imports)
  exports._initialize?.()
  return exports
}

const V4_SHARE = 0.25   // lossless SQI4 files decode several times slower: lower limit

const ERRORS = {
  [-1]: 'not a valid .sqi file, or it is damaged', [-2]: 'out of memory', [-3]: 'invalid argument',
  [-4]: 'this .sqi format version is not supported (update the extension, or encode the image again)',
}
const check = (r) => { if (r < 0) throw new Error(ERRORS[r] ?? `error ${r}`); return r }

// Run job(exports, src) with the file copied into wasm memory.
async function withFile(bytes, job) {
  mod ??= await load()
  const src = mod.malloc(bytes.length)
  if (!src) throw new Error(ERRORS[-2])
  try {
    new Uint8Array(mod.memory.buffer).set(bytes, src)
    return job(mod, src)
  } finally { mod.free(src) }
}

/** bytes (Uint8Array) -> { version, width, height, channels, lossless, quality, parts, preview: Uint8Array or null }
 *  parts: pieces that decode independently (bands of large lossless photos). preview: a small .sqi inside the file. */
export function sqiInfo(bytes) {
  return withFile(bytes, ({ memory, malloc, free, sqi_info, sqi_part, sqi_preview }, src) => {
    const p = malloc(20), n = bytes.length
    try {
      check(sqi_info(src, n, p, p + 4, p + 8, p + 12, p + 16))
      const [width, height, channels, lossless, quality] = new Int32Array(memory.buffer, p, 5)
      const parts = check(sqi_part(src, n, 0, 0, 0))
      check(sqi_preview(src, n, p, p + 4))
      const [at, len] = new Uint32Array(memory.buffer, p, 2)
      const preview = len ? bytes.slice(at - src, at - src + len) : null
      return { version: bytes[3] - 48, width, height, channels, lossless: !!lossless, quality, parts, preview }   // version: digit in the magic, 4 = "SQI4"
    } finally { free(p) }
  })
}

/** bytes -> sqiInfo's fields plus { y, rows, rgba: Uint8ClampedArray } for the whole image, or for one part.
 *  maxPixels: refuse headers claiming more (a few bytes can claim a huge image: decompression bomb). */
export async function decodeSqi(bytes, maxPixels = Infinity, part = -1) {
  const info = await sqiInfo(bytes)
  const { width, height, channels, version } = info
  const max = version >= 4 ? maxPixels * V4_SHARE : maxPixels
  if (width * height > max) throw new Error(`${width} × ${height} is larger than the ${max / 1e6} MP limit for images in pages`)
  return withFile(bytes, ({ memory, malloc, free, sqi_part, sqi_decode, sqi_decode_part }, src) => {
    let y = 0, rows = height, out = 0
    if (part >= 0) {
      const p = malloc(8)
      check(sqi_part(src, bytes.length, part, p, p + 4));
      [y, rows] = new Int32Array(memory.buffer, p, 2)
      free(p)
    }
    const n = width * rows
    try {
      out = malloc(n * channels)
      if (!out) throw new Error(ERRORS[-2])
      check(part < 0 ? sqi_decode(src, bytes.length, out) : sqi_decode_part(src, bytes.length, part, out))
      const px = new Uint8Array(memory.buffer, out, n * channels)   // view after decode: memory may have grown
      const rgba = new Uint8ClampedArray(n * 4)
      for (let i = 0, j = 0; i < n; i++, j += channels) {
        const o = i * 4
        if (channels >= 3) { rgba[o] = px[j]; rgba[o + 1] = px[j + 1]; rgba[o + 2] = px[j + 2] }
        else rgba[o] = rgba[o + 1] = rgba[o + 2] = px[j]
        rgba[o + 3] = channels === 2 || channels === 4 ? px[j + channels - 1] : 255
      }
      return { ...info, y, rows, rgba }
    } finally { if (out) free(out) }
  })
}

/** Decode every part and call onPart({ y, rows, rgba }) as each is ready. Several parts: one Web Worker per CPU core.
 *  For extension pages only (a service worker cannot start workers). */
export async function decodeParts(bytes, info, onPart) {
  if (info.parts === 1) return onPart(await decodeSqi(bytes))
  const workers = []
  let next = 0
  const run = () => new Promise((resolve, reject) => {
    const w = new Worker(new URL('worker.js', import.meta.url), { type: 'module' })
    workers.push(w)
    const ask = () => (next < info.parts ? w.postMessage({ part: next++ }) : resolve())
    w.onerror = (e) => reject(new Error(e.message || 'decoder worker failed'))
    w.onmessage = ({ data }) => { if (data.error) reject(new Error(data.error)); else { onPart(data); ask() } }
    w.postMessage({ bytes })
    ask()
  })
  try {
    await Promise.all(Array.from({ length: Math.min(info.parts, navigator.hardwareConcurrency || 4, 8) }, run))
  } finally { workers.forEach((w) => w.terminate()) }
}
