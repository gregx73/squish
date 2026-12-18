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

// content.js asks for an <img>'s .sqi URL; reply with a PNG data URL. Fetching here uses the extension's
// host permission, so cross-origin images work without CORS headers.
async function toPngDataUrl(url) {
  const res = await fetch(url, { credentials: 'include' })
  if (!res.ok) throw new Error(`HTTP ${res.status}`)
  const img = await decodeSqi(new Uint8Array(await res.arrayBuffer()))
  const canvas = new OffscreenCanvas(img.width, img.height)
  canvas.getContext('2d').putImageData(new ImageData(img.rgba, img.width, img.height), 0, 0)
  const png = new Uint8Array(await (await canvas.convertToBlob({ type: 'image/png' })).arrayBuffer())
  let s = ''
  for (let i = 0; i < png.length; i += 0x8000) s += String.fromCharCode.apply(null, png.subarray(i, i + 0x8000))
  return { dataUrl: `data:image/png;base64,${btoa(s)}`, width: img.width, height: img.height }
}

// content.js cannot read the rules of cross-origin stylesheets: it asks for their text to find .sqi URLs.
async function fetchText(url) {
  const res = await fetch(url, { credentials: 'include' })
  if (!res.ok) throw new Error(`HTTP ${res.status}`)
  return { text: await res.text() }
}

chrome.runtime.onMessage.addListener((msg, _sender, reply) => {
  const job = msg?.type === 'sqi-decode' ? toPngDataUrl : msg?.type === 'sqi-fetch-text' ? fetchText : null
  if (!job) return
  job(msg.url).then(reply, (e) => reply({ error: String(e.message || e) }))
  return true   // reply asynchronously
})
