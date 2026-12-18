// Decodes parts of one .sqi file for decodeParts() in parts.js: first message { bytes }, then one { part } at a time.
import { decodeSqi } from './sqi.js'

let bytes
addEventListener('message', async ({ data }) => {
  if (data.bytes) { bytes = data.bytes; return }
  try {
    const { y, rows, rgba } = await decodeSqi(bytes, Infinity, data.part)
    postMessage({ y, rows, rgba }, [rgba.buffer])
  } catch (e) {
    postMessage({ error: String(e.message || e) })
  }
})
