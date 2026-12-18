// node test.mjs: package checks that need no browser. Uses ../squish.py for reference pixels.
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import fs from 'node:fs'

const here = (f) => new URL(f, import.meta.url)
for (const f of ['sqi.js', 'parts.js', 'worker.js', 'swap.js', 'sqi.wasm']) {
  assert.ok(fs.readFileSync(here(f)).equals(fs.readFileSync(here(`../chrome-ext/${f}`))), `${f} differs from ../chrome-ext: run ../chrome-ext/build.sh npm`)
}

// Node cannot fetch file: URLs. Wrong content type on purpose: the loader must cope.
const real = globalThis.fetch
globalThis.fetch = async (u) => (String(u).startsWith('file:') ? new Response(fs.readFileSync(new URL(u)), { headers: { 'content-type': 'text/plain' } }) : real(u))
const { decode } = await import('./index.js')   // no HTMLElement here: must not throw
await import('./img.js')

const py = `import sys, numpy as np, squish
r = np.random.default_rng(1)
y, x = np.mgrid[0:520, 0:700]
a = np.stack([x // 4 % 256, y // 3 % 256, (x + y) // 5 % 256, 255 - y // 4], 2) + r.integers(0, 6, (520, 700, 4))
a = np.clip(a, 0, 255).astype(np.uint8)
c = int(sys.argv[1]); a = a[..., :c] if c != 2 else a[..., [0, 3]]
d = squish.encode(a, quality=80, lossless=sys.argv[2] == "1"); p = squish.decode(d)
sys.stdout.buffer.write(len(d).to_bytes(4, "big") + d + p.tobytes())`
let some
for (const [c, ll] of [[1, 1], [2, 1], [3, 1], [4, 1], [3, 0], [4, 0]]) {
  const out = execFileSync('python3', ['-c', py, String(c), String(ll)], { cwd: here('..'), maxBuffer: 1e8 })
  const n = out.readUInt32BE(0), file = new Uint8Array(out.subarray(4, 4 + n)), want = out.subarray(4 + n)
  const img = await decode(file)
  assert.deepEqual([img.width, img.height, img.channels], [700, 520, c])
  for (let i = 0; i < 700 * 520; i++) {
    for (let k = 0; k < 4; k++) {
      const w = k === 3 ? (c % 2 ? 255 : want[i * c + c - 1]) : want[i * c + (c >= 3 ? k : 0)]
      const off = Math.abs(img.rgba[i * 4 + k] - w)   // lossy uses floating point: rounding may differ by 1 between CPUs
      if (off > (ll || k === 3 ? 0 : 1)) assert.fail(`channels ${c} lossless ${ll}: pixel ${i} differs`)
    }
  }
  if (c === 3 && ll) some = file
}
await assert.rejects(decode(new Uint8Array(50)), /not a valid/)
await assert.rejects(decode(some.slice(0, 200)), /damaged/)
await assert.rejects(decode(some, { maxPixels: 1000 }), /limit/)
await assert.rejects(decode(some, { signal: AbortSignal.abort() }), { name: 'AbortError' })
const huge = some.slice(); huge.set([0, 0, 32, 0, 0, 0, 32, 0], 5)   // claims 8192 x 8192
await assert.rejects(decode(huge), /limit/)
assert.equal((await decode(new Blob([some]))).width, 700)   // still works after the errors
console.log('ok')
