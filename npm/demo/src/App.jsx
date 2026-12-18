import { useEffect, useRef, useState } from 'react'
import { decode } from 'squish-image'   // also defines <sqi-img>
import 'squish-image/img'               // ordinary <img> and CSS images

const SAMPLES = [
  { src: 'photo.sqi', alt: 'Two parrots, one red and one blue and yellow', title: 'Lossy photo' },
  { src: 'large.sqi', alt: 'The same two parrots, enlarged', title: 'Large lossless photo', note: 'Shows its built-in preview first.' },
  { src: 'icon.sqi', alt: 'Squish app icon', title: 'Transparent image', checker: true },
  { src: 'chart.sqi', alt: 'Bar chart of made-up monthly values', title: 'Graphics, lossless' },
  { src: 'missing.sqi', alt: 'This text is the alt text', title: 'Missing file' },
]

// Ordinary <img> and CSS, made to work by 'squish-image/img'
function ImgSample() {
  const [status, setStatus] = useState('loading…')
  return (
    <figure>
      <pre><code>{`<img src="photo.sqi"\n  alt="Two parrots">`}</code></pre>
      {/* no onError here: the browser first fails to read the .sqi itself, before the decoded image replaces it */}
      <img src="photo.sqi" alt="Two parrots" onLoad={(e) => setStatus(`${e.target.naturalWidth} × ${e.target.naturalHeight}`)} />
      <figcaption><strong>Ordinary &lt;img&gt;</strong> <span role="status">{status}</span></figcaption>
    </figure>
  )
}

function CssSample() {
  return (
    <figure>
      <pre><code>{`.css-image {\n  background-image: url(/icon.sqi) }`}</code></pre>
      <div className="css-image" role="img" aria-label="Squish app icon, repeated" />
      <figcaption><strong>CSS background</strong></figcaption>
    </figure>
  )
}

function Sample({ src, alt, title, note, checker }) {
  const [status, setStatus] = useState('loading…')
  const [loaded, setLoaded] = useState(false)
  const [start] = useState(() => performance.now())
  return (
    <figure>
      <pre><code>{`<sqi-img src="${src}"\n  alt="${alt}"></sqi-img>`}</code></pre>
      {/* React 19 listens to a custom element's events through lowercase props: onload, not onLoad */}
      <sqi-img
        src={src}
        alt={alt}
        class={checker ? 'checker' : undefined}
        onload={(e) => {
          setLoaded(true)
          setStatus(`${e.target.naturalWidth} × ${e.target.naturalHeight}, shown after ${Math.round(performance.now() - start)} ms`)
        }}
        onerror={(e) => setStatus(`could not load: ${e.message}`)}
      />
      <figcaption>
        <strong>{title}</strong> {note} <span role="status">{status}</span>
        {/* the browser's "Save image as…" would save the decoded pixels as PNG */}
        {loaded && <a href={src} download aria-label={`Download ${src}`}>Download .sqi</a>}
      </figcaption>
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
      <div className="grid"><ImgSample /><CssSample />{SAMPLES.map((s) => <Sample key={s.src} {...s} />)}</div>
      <OpenFile />
    </main>
  )
}
