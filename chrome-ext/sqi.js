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

const V3_SHARE = 0.25   // lossless SQI3 files decode several times slower: lower limit

const ERRORS = { [-1]: 'not a valid .sqi file, or it is damaged', [-2]: 'out of memory', [-3]: 'invalid argument' }

/** bytes (Uint8Array) -> { version, width, height, channels, lossless, quality, rgba: Uint8ClampedArray }
 *  maxPixels: refuse headers claiming more (a few bytes can claim a huge image: decompression bomb). */
export async function decodeSqi(bytes, maxPixels = Infinity) {
  mod ??= await load()
  const { memory, malloc, free, sqi_info, sqi_decode } = mod
  const src = malloc(bytes.length), info = malloc(20)
  let out = 0
  try {
    new Uint8Array(memory.buffer).set(bytes, src)
    let r = sqi_info(src, bytes.length, info, info + 4, info + 8, info + 12, info + 16)
    if (r) throw new Error(ERRORS[r] ?? `error ${r}`)
    const [width, height, channels, lossless, quality] = new Int32Array(memory.buffer, info, 5)
    const n = width * height
    const max = bytes[3] >= 51 ? maxPixels * V3_SHARE : maxPixels   // '3' = 51
    if (n > max) throw new Error(`${width} × ${height} is larger than the ${max / 1e6} MP limit for images in pages`)
    out = malloc(n * channels)
    if (!out) throw new Error(ERRORS[-2])
    r = sqi_decode(src, bytes.length, out)
    if (r) throw new Error(ERRORS[r] ?? `error ${r}`)
    const px = new Uint8Array(memory.buffer, out, n * channels)   // view after decode: memory may have grown
    const rgba = new Uint8ClampedArray(n * 4)
    for (let i = 0, j = 0; i < n; i++, j += channels) {
      const o = i * 4
      if (channels >= 3) { rgba[o] = px[j]; rgba[o + 1] = px[j + 1]; rgba[o + 2] = px[j + 2] }
      else rgba[o] = rgba[o + 1] = rgba[o + 2] = px[j]
      rgba[o + 3] = channels === 2 || channels === 4 ? px[j + channels - 1] : 255
    }
    return { version: bytes[3] - 48, width, height, channels, lossless: !!lossless, quality, rgba }   // version: digit in the magic, 3 = "SQI3"
  } finally {
    free(src); free(info); if (out) free(out)
  }
}
