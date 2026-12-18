// Runs in every page: swap.js finds .sqi images in <img> elements and CSS, background.js decodes them.
// If the page's Content-Security-Policy refuses data: images, the <img> is replaced by a <canvas>.
(() => {
  // After the extension is reloaded or updated, this old copy keeps running in open tabs but cannot reach it
  // (chrome.runtime.id is gone): never answer, so it stops quietly until the tab is reloaded.
  const send = async (msg) => {
    try { return await chrome.runtime.sendMessage(msg) } catch (e) {
      return chrome.runtime?.id ? { error: String(e.message || e) } : new Promise(() => {})
    }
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
    canvas.dataset.sqiSrc = img.dataset.sqiSrc   // for the right-click menu
    if (img.alt) canvas.setAttribute('aria-label', img.alt)
    img.replaceWith(canvas)
  }

  // ---- Right-click menu: tell background.js when the pointer is over a decoded image, so that "Save original .sqi"
  // is there only then. Also covers <sqi-img> from the npm package.
  let hovered = null
  const hover = (url) => {
    if (url === hovered) return
    hovered = url
    send({ type: 'sqi-hover', url })
  }
  document.addEventListener('mouseover', ({ target: t }) => {
    const src = t.localName === 'sqi-img' ? t.getAttribute('src') : t.dataset?.sqiSrc
    hover(src && squishSwap.isSqi(src) ? new URL(src, document.baseURI).href : null)
  }, true)
  document.documentElement.addEventListener('mouseleave', () => hover(null))
  document.addEventListener('visibilitychange', () => document.hidden && hover(null))

  squishSwap({
    decode: async (url) => {
      const res = await send({ type: 'sqi-decode', url })
      if (!res || res.error) throw new Error(res?.error ?? 'no answer')
      return res.dataUrl
    },
    fetchText: async (url) => (await send({ type: 'sqi-fetch-text', url }))?.text,
    onBlocked: toCanvas,
  })
})()
