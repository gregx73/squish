import { decodeParts } from './parts.js'
import { decodeSqi, sqiInfo } from './sqi.js'

const $ = (id) => document.getElementById(id)
const canvas = $('canvas')
let current = 'image', latest = 0   // latest: newest show() call, older ones stop drawing

const kb = (n) => (n < 1e6 ? `${(n / 1e3).toFixed(1)} KB` : `${(n / 1e6).toFixed(2)} MB`)

function fail(msg) {
  $('error').textContent = msg
  $('error').hidden = false
  $('drop').hidden = canvas.hidden = $('save').hidden = $('zoom').hidden = $('bgctl').hidden = true
}

async function show(bytes, name) {
  current = name.replace(/\.sqi$/i, '')
  document.title = name
  $('name').textContent = name
  const id = ++latest
  try {
    const t0 = performance.now()
    const img = await sqiInfo(bytes)
    const small = img.preview && await decodeSqi(img.preview)
    if (id !== latest) return
    const ctx = canvas.getContext('2d')
    const start = () => {
      canvas.width = img.width
      canvas.height = img.height
      canvas.className = 'fit'
      canvas.setAttribute('aria-label', name)
      $('zoom').textContent = 'Actual size'
    }
    if (small) {   // large photo: show the preview, then each part as it is decoded
      start()
      const tmp = new OffscreenCanvas(small.width, small.height)
      tmp.getContext('2d').putImageData(new ImageData(small.rgba, small.width, small.height), 0, 0)
      ctx.drawImage(tmp, 0, 0, img.width, img.height)
      $('info').textContent = `${img.width} × ${img.height}  ·  loading full image…`
      $('error').hidden = $('drop').hidden = $('save').hidden = true
      canvas.hidden = $('zoom').hidden = $('bgctl').hidden = false
    } else start()
    await decodeParts(bytes, img, ({ y, rows, rgba }) => {
      if (id !== latest) return
      ctx.putImageData(new ImageData(rgba, img.width, rows), 0, y)
    })
    if (id !== latest) return
    const ms = performance.now() - t0
    $('info').textContent = [
      `${img.width} × ${img.height}`,
      img.lossless ? 'lossless' : `lossy q${img.quality}`,
      `format v${img.version}`,
      kb(bytes.length),
      `${((bytes.length * 8) / (img.width * img.height)).toFixed(2)} bpp`,
      `decoded in ${ms.toFixed(0)} ms`,
    ].join('  ·  ')
    $('error').hidden = $('drop').hidden = true
    canvas.hidden = $('save').hidden = $('zoom').hidden = $('bgctl').hidden = false
  } catch (e) {
    if (id !== latest) return
    fail(`Could not open ${name}: ${e.message}`)
  }
}

// file:// needs XHR (fetch does not support it) and "Allow access to file URLs" on the extension
function readUrl(url) {
  if (!url.startsWith('file:')) {
    return fetch(url, { credentials: 'include' }).then((r) => {
      if (!r.ok) throw new Error(`HTTP ${r.status}`)
      return r.arrayBuffer()
    })
  }
  return new Promise((resolve, reject) => {
    const x = new XMLHttpRequest()
    x.open('GET', url)
    x.responseType = 'arraybuffer'
    x.onload = () => (x.response ? resolve(x.response) : reject(new Error('empty response')))
    x.onerror = () => reject(new Error('turn on "Allow access to file URLs" for this extension, or drop the file here'))
    x.send()
  })
}

async function openUrl(url) {
  const last = new URL(url).pathname.split('/').pop() || 'image.sqi'
  let name = last
  try { name = decodeURIComponent(last) } catch {}
  $('name').textContent = name
  try {
    await show(new Uint8Array(await readUrl(url)), name)
  } catch (e) {
    fail(`Could not load ${name}: ${e.message}`)
  }
}

async function openFile(file) {
  if (file) await show(new Uint8Array(await file.arrayBuffer()), file.name)
}

function toggleZoom() {
  canvas.classList.toggle('fit')
  $('zoom').textContent = canvas.classList.contains('fit') ? 'Actual size' : 'Fit to window'
}

// What shows through transparent pixels: the CSS checkerboard, or a color. Remembered between visits.
function applyBackground() {
  const choice = $('bg').value, custom = choice === 'custom'
  $('bgcolor').hidden = !custom
  canvas.style.background = choice === 'checker' ? '' : custom ? $('bgcolor').value : choice
  localStorage.setItem('background', choice)
  localStorage.setItem('backgroundColor', $('bgcolor').value)
}
$('bg').value = localStorage.getItem('background') || 'checker'
$('bgcolor').value = localStorage.getItem('backgroundColor') || $('bgcolor').value
if (!$('bg').value) $('bg').value = 'checker'   // stored value no longer offered
applyBackground()
$('bg').addEventListener('change', applyBackground)
$('bgcolor').addEventListener('input', applyBackground)

canvas.addEventListener('click', toggleZoom)
$('zoom').addEventListener('click', toggleZoom)
$('save').addEventListener('click', () => canvas.toBlob((blob) => {
  const a = Object.assign(document.createElement('a'), { href: URL.createObjectURL(blob), download: `${current}.png` })
  a.click()
  setTimeout(() => URL.revokeObjectURL(a.href), 10_000)
}, 'image/png'))
$('file').addEventListener('change', (e) => openFile(e.target.files[0]))

addEventListener('dragover', (e) => { e.preventDefault(); document.body.classList.add('dragging') })
addEventListener('dragleave', (e) => { if (!e.relatedTarget) document.body.classList.remove('dragging') })
addEventListener('drop', (e) => {
  e.preventDefault()
  document.body.classList.remove('dragging')
  openFile(e.dataTransfer.files[0])
})

const target = location.hash.slice(1)   // already a URL: keep its %-escapes
if (target) openUrl(target)
