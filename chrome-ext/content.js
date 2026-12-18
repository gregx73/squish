// Finds <img> elements showing .sqi files and swaps in the decoded image (decoding runs in background.js).
// If the page's Content-Security-Policy refuses data: images, the <img> is replaced by a <canvas>.
(() => {
  const isSqi = (url) => {
    try { return /\.sqi$/i.test(new URL(url, location.href).pathname) } catch { return false }
  }
  const sqiSrc = (img) => {
    if (isSqi(img.currentSrc)) return img.currentSrc
    if (isSqi(img.getAttribute('src') || '')) return img.src
    // srcset: the browser cannot load .sqi, so currentSrc may be empty; take the largest .sqi candidate
    const c = (img.getAttribute('srcset') || '').split(',').map((s) => s.trim().split(/\s+/)[0]).filter(isSqi)
    return c.length ? new URL(c[c.length - 1], location.href).href : null
  }

  async function toCanvas(img, dataUrl) {
    const bin = atob(dataUrl.slice(dataUrl.indexOf(',') + 1))
    const bytes = new Uint8Array(bin.length)
    for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i)
    const bmp = await createImageBitmap(new Blob([bytes], { type: 'image/png' }))
    const canvas = document.createElement('canvas')
    canvas.width = bmp.width; canvas.height = bmp.height
    canvas.getContext('2d').drawImage(bmp, 0, 0)
    for (const a of ['class', 'style', 'width', 'height', 'id', 'title']) {
      if (img.hasAttribute(a)) canvas.setAttribute(a, img.getAttribute(a))
    }
    canvas.setAttribute('role', 'img')
    if (img.alt) canvas.setAttribute('aria-label', img.alt)
    img.replaceWith(canvas)
  }

  async function swap(img) {
    const url = sqiSrc(img)
    if (!url || img.dataset.sqiSrc === url) return
    img.dataset.sqiSrc = url
    const res = await chrome.runtime.sendMessage({ type: 'sqi-decode', url })
    if (!res || res.error) {
      console.warn('[Squish] could not decode', url, res?.error)
      return
    }
    if (img.dataset.sqiSrc !== url) return   // the page changed the image meanwhile
    img.addEventListener('error', () => toCanvas(img, res.dataUrl), { once: true })
    img.removeAttribute('srcset')
    img.closest('picture')?.querySelectorAll('source').forEach((s) => isSqi(s.srcset.split(/\s/)[0]) && s.remove())
    img.src = res.dataUrl
  }

  const scan = (root) => {
    if (root.tagName === 'IMG') swap(root)
    root.querySelectorAll?.('img').forEach(swap)
  }

  scan(document)
  new MutationObserver((records) => {
    for (const r of records) {
      if (r.type === 'attributes') swap(r.target)
      else r.addedNodes.forEach((n) => n.nodeType === 1 && scan(n))
    }
  }).observe(document.documentElement, { childList: true, subtree: true, attributes: true, attributeFilter: ['src', 'srcset'] })
})()
