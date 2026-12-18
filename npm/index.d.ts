export interface DecodedImage {
  width: number
  height: number
  /** 4 bytes per pixel, ready for `new ImageData(rgba, width, height)` */
  rgba: Uint8ClampedArray<ArrayBuffer>
  lossless: boolean
  /** 1 to 100, or null for lossless files */
  quality: number | null
  /** channels stored in the file: 1 gray, 2 gray + alpha, 3 RGB, 4 RGBA */
  channels: 1 | 2 | 3 | 4
  version: number
}

export interface DecodeOptions {
  /** Refuse larger images. Default: 50 million, or 12.5 million for lossless SQI4 files. */
  maxPixels?: number
  signal?: AbortSignal
}

export function decode(source: string | URL | ArrayBuffer | Uint8Array | Blob, options?: DecodeOptions): Promise<DecodedImage>

/** `<sqi-img src alt max-pixels>`. Fires `load`, or `error` (an ErrorEvent with a message). */
export class SqiImg extends HTMLElement {
  src: string
  alt: string
  readonly naturalWidth: number
  readonly naturalHeight: number
  readonly complete: boolean
}

declare global {
  interface HTMLElementTagNameMap { 'sqi-img': SqiImg }
}
