// Makes .sqi files work in ordinary <img> elements and in CSS, by swapping in the decoded image.
// Shared by the extension (content.js) and the npm package (img.js, copied there by build.sh). A content script cannot
// be an ES module, so this defines a global function.
//   decode(url, onPreview)   Promise of an image URL the browser can read; may first call onPreview with a small version
//   fetchText(url)           Promise of a stylesheet's text, for sheets from other sites (optional)
//   onBlocked(img, url)      called if the page refuses the decoded image (optional)
globalThis.squishSwap = function squishSwap({ decode, fetchText, onBlocked }) {
  const { isSqi } = squishSwap
  const sqiSrc = (img) => {
    const own = isSqi(img.getAttribute('src') || '') ? img.src : null
    if (!img.hasAttribute('srcset') && !img.closest('picture')) return own   // currentSrc lags behind a changed src
    if (isSqi(img.currentSrc)) return img.currentSrc
    if (own) return own
    // srcset: the browser cannot load .sqi, so currentSrc may be empty; take the largest .sqi candidate
    const c = (img.getAttribute('srcset') || '').split(',').map((s) => s.trim().split(/\s+/)[0]).filter(isSqi)
    return c.length ? new URL(c[c.length - 1], location.href).href : null
  }

  async function swap(img) {
    const url = sqiSrc(img)
    if (!url) {   // not (or no longer) a .sqi image, unless the source is one we set: then a later .sqi starts afresh
      if (img.dataset.sqiSrc && !/^(blob|data):/.test(img.src)) delete img.dataset.sqiSrc
      return
    }
    if (img.dataset.sqiSrc === url) return
    img.dataset.sqiSrc = url
    const current = () => img.dataset.sqiSrc === url   // the page may change the image meanwhile
    const set = (src) => {
      img.removeAttribute('srcset')
      img.closest('picture')?.querySelectorAll('source').forEach((s) => isSqi(s.srcset.split(/\s/)[0]) && s.remove())
      img.src = src
    }
    try {
      const out = await decode(url, (preview) => current() && set(preview))
      if (!current()) return
      if (onBlocked) img.addEventListener('error', () => img.src === out && onBlocked(img, out), { once: true })
      set(out)
    } catch (e) { console.warn('[Squish] could not decode', url, e.message) }
  }

  // ---- CSS: url(x.sqi) anywhere in stylesheets (background-image, content, list-style, mask, image-set...)
  // and in style="" attributes is replaced by the decoded image.
  const SQI_URL = /url\(\s*(['"]?)([^'")]*?\.sqi(?:[?#][^'")]*)?)\1\s*\)/gi
  // a real url(...sqi), not just ".sqi": class names like .sQi3x would make us parse, and get blamed for, other sites' CSS
  const mentionsSqi = (css) => css.search(SQI_URL) >= 0
  const decoded = new Map()   // absolute .sqi URL -> Promise<image URL | null>, shared by all rules

  const cssImage = (url) => {
    if (!decoded.has(url)) {
      decoded.set(url, decode(url).catch((e) => { console.warn('[Squish] could not decode', url, e.message); return null }))
    }
    return decoded.get(url)
  }

  // CSS text with every url(...sqi) swapped for its decoded image; relative URLs resolve against base.
  async function rewrite(css, base) {
    const urls = [...css.matchAll(SQI_URL)].map((m) => { try { return new URL(m[2], base).href } catch { return null } })
    if (!urls.length) return css
    const data = await Promise.all(urls.map((u) => u && cssImage(u)))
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
    // Cross-origin: read the text if we can, then copy only the rules that use .sqi.
    // ponytail: copies win over same-specificity page rules that come later; @import inside such sheets is skipped.
    const other = sheet.href && fetchText && await fetchText(sheet.href)
    if (!other || !mentionsSqi(other)) return
    const parsed = new CSSStyleSheet()
    parsed.replaceSync(other)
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
  // <picture> and srcset: the browser picks a file later, and fails if that is a .sqi
  document.addEventListener('error', (e) => e.target.nodeName === 'IMG' && swap(e.target), true)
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
}
globalThis.squishSwap.isSqi = (url) => {
  try { return /\.sqi$/i.test(new URL(url, location.href).pathname) } catch { return false }
}
