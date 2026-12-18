// Finds <img> elements showing .sqi files and swaps in the decoded image (decoding runs in background.js).
// If the page's Content-Security-Policy refuses data: images, the <img> is replaced by a <canvas>.
(() => {
  // After the extension is reloaded or updated, this old copy keeps running in open tabs but cannot reach it
  // (chrome.runtime.id is gone): never answer, so it stops quietly until the tab is reloaded.
  const send = async (msg) => {
    try { return await chrome.runtime.sendMessage(msg) } catch (e) {
      return chrome.runtime?.id ? { error: String(e.message || e) } : new Promise(() => {})
    }
  }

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
    const res = await send({ type: 'sqi-decode', url })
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

  // ---- CSS: url(x.sqi) anywhere in stylesheets (background-image, content, list-style, mask, image-set...)
  // and in style="" attributes is replaced by the decoded image as a PNG data URL.
  const SQI_URL = /url\(\s*(['"]?)([^'")]*?\.sqi(?:[?#][^'")]*)?)\1\s*\)/gi
  // a real url(...sqi), not just ".sqi": class names like .sQi3x would make us parse, and get blamed for, other sites' CSS
  const mentionsSqi = (css) => css.search(SQI_URL) >= 0
  const decoded = new Map()   // absolute .sqi URL -> Promise<data URL | null>, shared by all rules

  const decode = (url) => {
    if (!decoded.has(url)) {
      decoded.set(url, send({ type: 'sqi-decode', url }).then((res) => {
        if (res && !res.error) return res.dataUrl
        console.warn('[Squish] could not decode', url, res?.error)
        return null
      }))
    }
    return decoded.get(url)
  }

  // CSS text with every url(...sqi) swapped for its decoded image; relative URLs resolve against base.
  async function rewrite(css, base) {
    const urls = [...css.matchAll(SQI_URL)].map((m) => { try { return new URL(m[2], base).href } catch { return null } })
    if (!urls.length) return css
    const data = await Promise.all(urls.map((u) => u && decode(u)))
    let i = 0
    return css.replace(SQI_URL, (m) => { const d = data[i++]; return d ? `url("${d}")` : m })
  }

  // Rules copied from stylesheets we cannot edit (cross-origin): added after all page styles.
  const copies = new CSSStyleSheet()
  const seen = new WeakSet([copies])   // a changed <style> or a reloaded <link> gets a new sheet object

  async function processSheet(sheet) {
    if (seen.has(sheet)) return
    seen.add(sheet)
    // Nothing to do in <style> text without .sqi. Empty text means a script added the rules with insertRule().
    const text = sheet.ownerNode?.nodeName === 'STYLE' ? sheet.ownerNode.textContent : ''
    if (text.trim() && !mentionsSqi(text) && !/@import/i.test(text)) return
    const base = sheet.href || document.baseURI
    let rules = null
    try { rules = sheet.cssRules } catch {}   // throws for cross-origin sheets
    if (rules) {
      await Promise.all([...rules].map(async (rule) => {
        if (rule.styleSheet) return processSheet(rule.styleSheet)   // @import
        if (!mentionsSqi(rule.cssText)) return
        const css = await rewrite(rule.cssText, base)
        const i = [...sheet.cssRules].indexOf(rule)   // the sheet may have changed while decoding
        if (css === rule.cssText || i < 0) return
        try { sheet.insertRule(css, i); sheet.deleteRule(i + 1) } catch (e) { console.warn('[Squish] could not rewrite rule', e) }
      }))
      return
    }
    // Cross-origin: read the text through background.js, then copy only the rules that use .sqi.
    // ponytail: copies win over same-specificity page rules that come later; @import inside such sheets is skipped.
    const res = sheet.href && await send({ type: 'sqi-fetch-text', url: sheet.href })
    if (!res || res.error || !mentionsSqi(res.text)) return
    const parsed = new CSSStyleSheet()
    parsed.replaceSync(res.text)
    const media = sheet.media.mediaText
    for (const rule of parsed.cssRules) {
      if (!mentionsSqi(rule.cssText)) continue
      const css = await rewrite(rule.cssText, sheet.href)
      try { copies.insertRule(media ? `@media ${media} { ${css} }` : css, copies.cssRules.length) } catch {}
    }
    if (!document.adoptedStyleSheets.includes(copies)) document.adoptedStyleSheets = [...document.adoptedStyleSheets, copies]
  }

  const scanSheets = () => [...document.styleSheets, ...document.adoptedStyleSheets].forEach(processSheet)

  async function processStyleAttr(el) {
    const css = el.getAttribute('style')
    if (!css || !mentionsSqi(css)) return
    const out = await rewrite(css, document.baseURI)
    // style.cssText (CSSOM) is allowed by CSP even where setAttribute('style') is not
    if (out !== css && el.getAttribute('style') === css) el.style.cssText = out
  }

  const isSheetNode = (n) => n.nodeName === 'STYLE' || n.nodeName === 'LINK'

  const scan = (root) => {
    if (root.tagName === 'IMG') swap(root)
    root.querySelectorAll?.('img').forEach(swap)
    if (root.nodeType === 1) processStyleAttr(root)
    root.querySelectorAll?.('[style*=".sqi" i]').forEach(processStyleAttr)
  }

  scan(document)
  scanSheets()
  document.addEventListener('load', (e) => e.target.nodeName === 'LINK' && scanSheets(), true)   // <link> sheets arrive later
  new MutationObserver((records) => {
    let sheets = false
    for (const r of records) {
      if (r.type === 'attributes') {
        if (r.attributeName === 'style') processStyleAttr(r.target)
        else swap(r.target)
        continue
      }
      if (isSheetNode(r.target)) sheets = true   // <style> text changed
      r.addedNodes.forEach((n) => {
        if (n.nodeType !== 1) return
        if (isSheetNode(n) || n.querySelector('style, link')) sheets = true
        scan(n)
      })
    }
    if (sheets) scanSheets()
  }).observe(document.documentElement, { childList: true, subtree: true, attributes: true, attributeFilter: ['src', 'srcset', 'style'] })
})()
