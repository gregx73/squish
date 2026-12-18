// Types for <sqi-img> in React 19 JSX. Add once to your project: import type {} from 'squish-image/react'
import type { DetailedHTMLProps, HTMLAttributes } from 'react'
import type { SqiImg } from './index.js'

declare module 'react' {
  namespace JSX {
    interface IntrinsicElements {
      'sqi-img': DetailedHTMLProps<HTMLAttributes<SqiImg>, SqiImg> & {
        src?: string
        alt?: string
        'max-pixels'?: number | string
        onload?: (event: Event) => void
        onerror?: (event: ErrorEvent) => void
      }
    }
  }
}
