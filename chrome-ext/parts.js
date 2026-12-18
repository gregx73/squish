// Decodes the parts of large lossless photos in parallel Web Workers. Separate from sqi.js, which the workers import:
// bundlers refuse a worker that refers to itself. Not for service workers, which cannot start workers.
import { decodeSqi } from './sqi.js'

/** Decode every part and call onPart({ y, rows, rgba }) as each is ready. An exception in onPart stops the decoding.
 *  always: use a worker for images with a single part too, so the page stays responsive. signal: an AbortSignal. */
export async function decodeParts(bytes, info, onPart, { always = false, signal } = {}) {
  if (info.parts === 1 && !always) return onPart(await decodeSqi(bytes))
  const workers = [], todo = Array.from({ length: info.parts }, (_, k) => k)
  const run = () => new Promise((resolve, reject) => {
    const w = new Worker(new URL('worker.js', import.meta.url), { type: 'module' })
    workers.push(w)
    signal?.addEventListener('abort', () => reject(signal.reason), { once: true })
    let part
    const ask = () => { part = todo.shift(); if (part === undefined) resolve(); else w.postMessage({ part }) }
    w.onerror = () => { if (part !== undefined) todo.push(part); part = undefined; resolve() }   // could not start: see below
    w.onmessage = ({ data }) => {
      if (data.error) return reject(new Error(data.error))
      try { onPart(data) } catch (e) { return reject(e) }
      ask()
    }
    w.postMessage({ bytes })
    ask()
  })
  try {
    const cores = globalThis.navigator?.hardwareConcurrency || 4
    try {
      await Promise.all(Array.from({ length: Math.min(info.parts, cores, 8) }, run))
    } catch (e) {
      if (workers.length) throw e   // a decoding error; without workers, the Worker constructor itself was refused
    }
    // workers blocked (security policy, or scripts served from another site): decode here
    while (todo.length) {
      signal?.throwIfAborted()
      onPart(await decodeSqi(bytes, Infinity, todo.shift()))
    }
  } finally { workers.forEach((w) => w.terminate()) }
}
