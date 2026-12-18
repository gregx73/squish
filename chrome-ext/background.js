import { decodeSqi } from './sqi.js'

const VIEWER = chrome.runtime.getURL('viewer.html')

// Opening a .sqi URL in a tab would download it: send http(s) ones to the viewer instead.
async function installRedirect() {
  await chrome.declarativeNetRequest.updateDynamicRules({
    removeRuleIds: [1],
    addRules: [{
      id: 1,
      priority: 1,
      condition: { regexFilter: '^https?://[^?#]*\\.[sS][qQ][iI]([?#].*)?$', resourceTypes: ['main_frame'] },
      action: { type: 'redirect', redirect: { regexSubstitution: `${VIEWER}#\\0` } },
    }],
  })
}
chrome.runtime.onInstalled.addListener(installRedirect)
chrome.runtime.onStartup.addListener(installRedirect)

// Local files (file://, needs "Allow access to file URLs") are not covered by declarativeNetRequest.
// Omnibox prerenders fire this with a tabId that is not a real tab: skip those, and ignore tabs closed meanwhile.
chrome.webNavigation.onBeforeNavigate.addListener(({ tabId, frameId, url, documentLifecycle }) => {
  if (frameId === 0 && documentLifecycle !== 'prerender')
    chrome.tabs.update(tabId, { url: `${VIEWER}#${url}` }).catch(() => {})
},{ url: [{ schemes: ['file'], pathSuffix: '.sqi' }, { schemes: ['file'], pathSuffix: '.SQI' }] })

chrome.action.onClicked.addListener(() => chrome.tabs.create({ url: VIEWER }))

// Any page can make content.js ask for any URL, and the reply (a data: URL, CSS text) is readable by the page.
// So cookies go only to the page's own origin: another site's private images and styles stay private.
// Fetching here uses the extension's host permission, so public cross-origin images work without CORS headers.
async function fetchFor(url, sender) {
  const sameOrigin = new URL(url).origin === sender.origin
  const res = await fetch(url, { credentials: sameOrigin ? 'include' : 'omit' })
  if (!res.ok) throw new Error(`HTTP ${res.status}`)
  return res
}

// Pages decode without a click: cap the size and the number of decodes at once, so a page full of tiny files
// claiming huge images cannot eat the browser's memory and CPU. The viewer (opened on purpose) has no cap.
const PAGE_MAX_PIXELS = 50_000_000, MAX_PARALLEL = 2
let running = 0
const waiting = []
async function limited(job) {
  if (running >= MAX_PARALLEL) await new Promise((r) => waiting.push(r))
  running++
  try { return await job() } finally { running--; waiting.shift()?.() }
}

// content.js asks for an <img>'s .sqi URL; reply with a PNG data URL.
async function toPngDataUrl(url, sender) {
  const res = await fetchFor(url, sender)
  const img = await limited(async () => decodeSqi(new Uint8Array(await res.arrayBuffer()), PAGE_MAX_PIXELS))
  const canvas = new OffscreenCanvas(img.width, img.height)
  canvas.getContext('2d').putImageData(new ImageData(img.rgba, img.width, img.height), 0, 0)
  const png = new Uint8Array(await (await canvas.convertToBlob({ type: 'image/png' })).arrayBuffer())
  let s = ''
  for (let i = 0; i < png.length; i += 0x8000) s += String.fromCharCode.apply(null, png.subarray(i, i + 0x8000))
  return { dataUrl: `data:image/png;base64,${btoa(s)}`, width: img.width, height: img.height }
}

// content.js cannot read the rules of cross-origin stylesheets: it asks for their text to find .sqi URLs.
async function fetchText(url, sender) {
  return { text: await (await fetchFor(url, sender)).text() }
}

// Browsers save decoded images as PNG. This menu item saves the original file. It exists only while the pointer is over
// a .sqi image (content.js reports that); its id is the image's URL, so nothing is lost when this worker is restarted.
// The URL comes from the page: only http(s) URLs of .sqi files, saved under a name ending in .sqi.
function sqiName(url) {
  try {
    const { protocol, pathname } = new URL(url)
    if (!/^https?:$/.test(protocol) || !/\.sqi$/i.test(pathname)) return null
    let name = pathname.split('/').pop()
    try { name = decodeURIComponent(name) } catch {}
    return name.replace(/[\x00-\x1f\x7f"*/:<>?\\|~]/g, '_').replace(/^\.+/, 'image.')
  } catch { return null }
}
let menu = Promise.resolve()   // one change at a time, in order
function showMenu(url) {
  menu = menu.then(async () => {
    await chrome.contextMenus.removeAll()
    if (url && sqiName(url)) chrome.contextMenus.create({ id: url, title: 'Save original .sqi…', contexts: ['image', 'page', 'link'] })
  }).catch(() => {})
}
chrome.contextMenus.onClicked.addListener(({ menuItemId: url }) => {
  const filename = sqiName(url)
  if (filename) chrome.downloads.download({ url, filename, saveAs: true }).catch(() => {})   // also rejects when canceled
})

chrome.runtime.onMessage.addListener((msg, sender, reply) => {
  if (msg?.type === 'sqi-hover') return showMenu(msg.url)
  const job = msg?.type === 'sqi-decode' ? toPngDataUrl : msg?.type === 'sqi-fetch-text' ? fetchText : null
  if (!job) return
  job(msg.url, sender).then(reply, (e) => reply({ error: String(e.message || e) }))
  return true   // reply asynchronously
})
