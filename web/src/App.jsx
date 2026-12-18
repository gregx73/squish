import { useEffect, useRef, useState } from 'react'

const fmt = (n) => (n < 1024 ? `${n} B` : n < 1048576 ? `${(n / 1024).toFixed(1)} KB` : `${(n / 1048576).toFixed(2)} MB`)
const isSqi = (f) => /\.sqi$/i.test(f.name)
const b64Blob = (b64, type) => {
  const bin = atob(b64)
  const u = new Uint8Array(bin.length)
  for (let i = 0; i < bin.length; i++) u[i] = bin.charCodeAt(i)
  return new Blob([u], { type })
}
const baseName = (n) => n.replace(/\.[^.]+$/, '')
const download = (blob, name) => {
  const a = document.createElement('a')
  a.href = URL.createObjectURL(blob)
  a.download = name
  a.click()
  setTimeout(() => URL.revokeObjectURL(a.href), 1000)
}

let nextId = 1

async function api(url, body) {
  const r = await fetch(url, { method: 'POST', body })
  const j = await r.json().catch(() => ({ error: `HTTP ${r.status}` }))
  if (!r.ok) throw new Error(j.error || `HTTP ${r.status}`)
  return j
}

function Compare({ item, full }) {
  const [pos, setPos] = useState(50)
  const [origOk, setOrigOk] = useState(true)
  const stage = useRef(null)
  useEffect(() => setOrigOk(true), [item.origUrl])
  const move = (e) => {
    const r = stage.current.getBoundingClientRect()
    setPos(Math.max(0, Math.min(100, ((e.clientX - r.left) / r.width) * 100)))
  }
  const showOrig = item.origUrl && origOk
  const imgCls = 'view-img'
  return (
    <div className={`view ${full ? 'full' : 'fit'}`}>
      <div className="stage">
        <div className="inner" ref={stage}>
          <img className={imgCls} src={item.decUrl} alt="Squish decoded" />
          {showOrig && (
            <img className="over-img" src={item.origUrl} alt="Original" onError={() => setOrigOk(false)}
              style={{ clipPath: `inset(0 ${100 - pos}% 0 0)` }} />
          )}
          {!showOrig && item.origUrl && (
            <img src={item.origUrl} alt="" hidden onError={() => setOrigOk(false)} />
          )}
          {showOrig && (
            <div className="divider" style={{ left: `${pos}%` }} role="slider" tabIndex={0}
              aria-label="Comparison divider" aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round(pos)}
              onPointerDown={(e) => { e.currentTarget.setPointerCapture(e.pointerId); move(e) }}
              onPointerMove={(e) => e.buttons && move(e)}
              onKeyDown={(e) => {
                if (e.key === 'ArrowLeft') setPos((p) => Math.max(0, p - 2))
                if (e.key === 'ArrowRight') setPos((p) => Math.min(100, p + 2))
              }} />
          )}
          {showOrig && <span className="tag" style={{ left: 6 }}>Original</span>}
          <span className="tag" style={{ right: 6 }}>Squish</span>
        </div>
      </div>
    </div>
  )
}

function Stats({ it }) {
  const r = it.res
  const rows = [
    ['Format', `v${r.format_version} (SQI${r.format_version})`],
    ['Dimensions', `${r.width} × ${r.height}`],
    ['Channels', r.channels],
    it.file && !isSqi(it.file) && ['Original file', fmt(it.file.size)],
    r.png_bytes != null && ['PNG (optimized)', fmt(r.png_bytes)],
    ['SQI size', fmt(r.sqi_bytes)],
    r.png_bytes != null && ['SQI vs PNG', `${((r.sqi_bytes / r.png_bytes) * 100).toFixed(1)}% (${(r.png_bytes / r.sqi_bytes).toFixed(1)}× smaller)`],
    r.bpp != null && ['Bits/pixel', r.bpp.toFixed(3)],
    'psnr' in r && ['PSNR', r.psnr == null ? 'bit-exact' : `${r.psnr.toFixed(2)} dB`],
    ['Mode used', r.mode === 'lossless' && it.requestedLossy ? 'lossless (smaller than lossy)' : r.mode + (r.quality != null ? ` (q${r.quality})` : '')],
    r.encode_ms != null && ['Encode', `${r.encode_ms} ms`],
    ['Decode', `${r.decode_ms} ms`],
  ].filter(Boolean)
  return (
    <dl className="stats">
      {rows.map(([k, v]) => <div key={k}><dt>{k}</dt><dd>{v}</dd></div>)}
    </dl>
  )
}

export function App() {
  const [items, setItems] = useState([])
  const [selId, setSelId] = useState(null)
  const [full, setFull] = useState(false)
  const [over, setOver] = useState(false)
  const itemsRef = useRef(items)
  itemsRef.current = items
  const timers = useRef({})
  const reqs = useRef({})

  const patch = (id, p) => setItems((xs) => xs.map((x) => (x.id === id ? { ...x, ...(typeof p === 'function' ? p(x) : p) } : x)))

  const run = async (id, file, lossless, quality) => {
    const req = (reqs.current[id] = (reqs.current[id] || 0) + 1)
    patch(id, { status: 'encoding', error: null })
    try {
      const sqi = isSqi(file)
      const res = sqi
        ? await api('/api/decode', file)
        : await api(`/api/encode?quality=${quality}&lossless=${lossless ? 1 : 0}`, file)
      if (reqs.current[id] !== req) return // stale
      const decUrl = URL.createObjectURL(b64Blob(res.decoded_png_b64, 'image/png'))
      patch(id, (x) => {
        if (x.decUrl) URL.revokeObjectURL(x.decUrl)
        return { status: 'done', res, decUrl, requestedLossy: !lossless }
      })
    } catch (e) {
      if (reqs.current[id] === req) patch(id, { status: 'error', error: e.message })
    }
  }

  const addFiles = (files) => {
    const added = [...files]
      .filter((f) => f.type.startsWith('image/') || isSqi(f))
      .map((file) => ({
        id: nextId++, file, status: 'encoding', lossless: false, quality: 85,
        origUrl: isSqi(file) ? null : URL.createObjectURL(file),
      }))
    if (!added.length) return
    setItems((xs) => [...xs, ...added])
    setSelId((s) => s ?? added[0].id)
    added.forEach((x) => run(x.id, x.file, x.lossless, x.quality))
  }

  const free = (x) => {
    clearTimeout(timers.current[x.id])
    reqs.current[x.id] = -1
    ;[x.origUrl, x.decUrl].forEach((u) => u && URL.revokeObjectURL(u))
  }
  const remove = (id) => {
    const x = itemsRef.current.find((i) => i.id === id)
    if (x) free(x)
    setItems((xs) => xs.filter((i) => i.id !== id))
    if (selId === id) setSelId(null)
  }
  const clearAll = () => { itemsRef.current.forEach(free); setItems([]); setSelId(null) }

  const change = (x, p) => {
    const n = { ...x, ...p }
    patch(x.id, p)
    clearTimeout(timers.current[x.id])
    timers.current[x.id] = setTimeout(() => run(x.id, x.file, n.lossless, n.quality), 300)
  }

  const sel = items.find((i) => i.id === selId) ?? items[0]
  const thumb = (x) => x.origUrl || x.decUrl
  const [thumbBad, setThumbBad] = useState({})

  return (
    <div className="app">
      <aside>
        <header>
          <h1>Squish playground</h1>
          <label className="drop" data-over={over} onDragOver={(e) => { e.preventDefault(); setOver(true) }}
            onDragLeave={() => setOver(false)}
            onDrop={(e) => { e.preventDefault(); setOver(false); addFiles(e.dataTransfer.files) }}
            style={over ? { borderColor: '#7aa2ff' } : undefined}>
            Drop images or .sqi here
            <input type="file" multiple accept="image/*,.sqi" hidden
              onChange={(e) => { addFiles(e.target.files); e.target.value = '' }} />
            <div><span role="button" tabIndex={0} style={{ display: 'inline-block', marginTop: 8 }} className="btn">Choose files…</span></div>
          </label>
          {items.length > 0 && <button onClick={clearAll}>Clear all</button>}
        </header>
        <ul>
          {items.map((x) => (
            <li key={x.id} className={x.id === sel?.id ? 'sel' : ''} onClick={() => setSelId(x.id)}>
              {thumb(x) && !thumbBad[x.id]
                ? <img src={thumb(x)} alt="" onError={() => x.decUrl && x.origUrl ? setThumbBad((b) => ({ ...b, [x.id]: 1 })) : null} />
                : x.decUrl ? <img src={x.decUrl} alt="" /> : <div className="ph" />}
              <div className="info">
                <div className="name" title={x.file.name}>{x.file.name}</div>
                {x.status === 'encoding' && 'encoding…'}
                {x.status === 'error' && <span className="err">error</span>}
                {x.status === 'done' && (x.res.png_bytes != null
                  ? `${fmt(x.res.sqi_bytes)} · ${((x.res.sqi_bytes / x.res.png_bytes) * 100).toFixed(0)}% of PNG`
                  : fmt(x.res.sqi_bytes))}
              </div>
              <button aria-label={`Remove ${x.file.name}`} onClick={(e) => { e.stopPropagation(); remove(x.id) }}>✕</button>
            </li>
          ))}
        </ul>
      </aside>
      <main>
        {!sel && <p className="empty">Load an image to get started.</p>}
        {sel && (
          <>
            <div className="bar">
              <strong>{sel.file.name}</strong>
              {!isSqi(sel.file) && (
                <>
                  <label><input type="checkbox" checked={sel.lossless}
                    onChange={(e) => change(sel, { lossless: e.target.checked })} /> Lossless</label>
                  <label>Quality {sel.quality}{' '}
                    <input type="range" min="1" max="100" value={sel.quality} disabled={sel.lossless}
                      onChange={(e) => change(sel, { quality: +e.target.value })} />
                  </label>
                </>
              )}
              {sel.status === 'encoding' && <span role="status">encoding…</span>}
              <span style={{ flex: 1 }} />
              <button onClick={() => setFull((f) => !f)} disabled={!sel.decUrl}>{full ? '100%' : 'Fit'} (toggle)</button>
              <button disabled={!sel.res} onClick={() => download(
                sel.res.sqi_b64 ? b64Blob(sel.res.sqi_b64, 'application/octet-stream') : sel.file,
                `${baseName(sel.file.name)}.sqi`)}>Download .sqi</button>
              <button disabled={!sel.res} onClick={() => download(b64Blob(sel.res.decoded_png_b64, 'image/png'), `${baseName(sel.file.name)}.png`)}>Download decoded PNG</button>
            </div>
            {sel.error && <div className="err" role="alert">{sel.error}</div>}
            {sel.res && <Stats it={sel} />}
            {sel.decUrl && !sel.origUrl && (
              <div className="view" style={{ background: undefined }}><div className="stage"><img src={sel.decUrl} alt="Decoded" style={full ? undefined : { maxWidth: '100%' }} /></div></div>
            )}
            {sel.decUrl && sel.origUrl && <CompareWrap sel={sel} full={full} />}
          </>
        )}
      </main>
    </div>
  )
}

function CompareWrap({ sel, full }) {
  const [bad, setBad] = useState(false)
  useEffect(() => setBad(false), [sel.origUrl])
  return (
    <>
      <Compare item={sel} full={full} />
      <img src={sel.origUrl} alt="" hidden onError={() => setBad(true)} />
      {bad && <div className="note">Browser can't display this original format; showing only the decoded Squish image.</div>}
    </>
  )
}
