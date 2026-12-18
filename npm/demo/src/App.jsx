import { useEffect, useRef, useState } from 'react'
import { decode } from 'squish-image'   // also defines <sqi-img>

const SAMPLES = [
  { src: 'photo.sqi', alt: 'Two parrots, one red and one blue and yellow', title: 'Lossy photo' },
  { src: 'large.sqi', alt: 'The same two parrots, enlarged', title: 'Large lossless photo', note: 'Shows its built-in preview first.' },
  { src: 'icon.sqi', alt: 'Squish app icon', title: 'Transparent image', checker: true },
  { src: 'chart.sqi', alt: 'Bar chart of made-up monthly values', title: 'Graphics, lossless' },
  { src: 'missing.sqi', alt: 'This text is the alt text', title: 'Missing file' },
]

function Sample({ src, alt, title, note, checker }) {
  const [status, setStatus] = useState('loading…')
  const [start] = useState(() => performance.now())
  return (
    <figure>
      {/* React 19 listens to a custom element's events through lowercase props: onload, not onLoad */}
      <sqi-img
        src={src}
        alt={alt}
        class={checker ? 'checker' : undefined}
        onload={(e) => setStatus(`${e.target.naturalWidth} × ${e.target.naturalHeight}, shown after ${Math.round(performance.now() - start)} ms`)}
        onerror={(e) => setStatus(`could not load: ${e.message}`)}
      />
      <figcaption><strong>{title}</strong> {note} <span role="status">{status}</span></figcaption>
    </figure>
  )
}

function OpenFile() {
  const canvas = useRef(null)
  const [image, setImage] = useState(null)
  const [status, setStatus] = useState('')

  useEffect(() => {
    if (image) canvas.current.getContext('2d').putImageData(new ImageData(image.rgba, image.width, image.height), 0, 0)
  }, [image])

  async function open(file) {
    if (!file) return
    setStatus('decoding…')
    try {
      const img = await decode(file, { maxPixels: 268_000_000 })   // chosen on purpose: allow any size
      setImage({ ...img, name: file.name })
      setStatus(`${img.width} × ${img.height}, ${img.lossless ? 'lossless' : `lossy q${img.quality}`}, format v${img.version}`)
    } catch (e) {
      setImage(null)
      setStatus(`could not open ${file.name}: ${e.message}`)
    }
  }

  return (
    <section>
      <h2>Open your own file</h2>
      <label>Choose a .sqi file: <input type="file" accept=".sqi" onChange={(e) => open(e.target.files[0])} /></label>
      <p role="status">{status}</p>
      {image && <canvas ref={canvas} width={image.width} height={image.height} role="img" aria-label={image.name} />}
    </section>
  )
}

export function App() {
  return (
    <main>
      <h1>squish-image demo</h1>
      <p><code>.sqi</code> images decoded in the browser, with no extension.</p>
      <div className="grid">{SAMPLES.map((s) => <Sample key={s.src} {...s} />)}</div>
      <OpenFile />
    </main>
  )
}
