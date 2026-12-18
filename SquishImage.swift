// Swift binding of the Squish C codec (sqi.h), shared by the app and the Quick Look extensions.
import AppKit
import CoreGraphics
import Foundation
import ImageIO

struct SquishInfo {
    let version: Int, width: Int, height: Int, channels: Int, lossless: Bool, quality: Int   // version: digit in the magic, 4 = "SQI4"
    var summary: String { lossless ? "lossless" : "lossy q\(quality)" }
    var format: String { "format v\(version)" }
}

enum SquishError: LocalizedError {
    case codec(Int32), unreadable, tooLarge(Int, Int)
    var errorDescription: String? {
        switch self {
        case .codec(-1): return "Not a valid Squish (.sqi) file, or it is damaged."
        case .codec(-2): return "Out of memory."
        case .codec(-4): return "This .sqi format version is not supported. Encode the image again from the original."
        case .codec(let c): return "Squish codec error \(c)."
        case .unreadable: return "The image could not be read."
        case .tooLarge(let w, let h): return "\(w) × \(h) is too large to preview. Open it in Squish Viewer."
        }
    }
}

enum Squish {
    static func info(_ data: Data) throws -> SquishInfo {
        var w: Int32 = 0, h: Int32 = 0, ch: Int32 = 0, ll: Int32 = 0, q: Int32 = 0
        let r = data.withUnsafeBytes { sqi_info($0.bindMemory(to: UInt8.self).baseAddress, data.count, &w, &h, &ch, &ll, &q) }
        guard r == 0 else { throw SquishError.codec(r) }
        return SquishInfo(version: Int(data[data.startIndex + 3]) - 48, width: Int(w), height: Int(h), channels: Int(ch), lossless: ll != 0, quality: Int(q))
    }

    /// Decode .sqi bytes to a CGImage (sRGB, or gray for 1-channel files).
    /// Quick Look decodes files without a click (Finder thumbnails), so it refuses headers claiming more pixels than this:
    /// a few bytes can claim a huge image (decompression bomb). Opening a file in the app has no extra limit.
    /// Lossless SQI4 files decode several times slower, so they get a lower limit.
    static let quickLookMaxPixels = 50_000_000, quickLookMaxPixelsV4 = 12_500_000

    static func decode(_ data: Data, quickLook: Bool = false) throws -> (CGImage, SquishInfo) {
        let info = try info(data)
        let maxPixels = !quickLook ? Int.max : info.version >= 4 ? quickLookMaxPixelsV4 : quickLookMaxPixels
        guard info.width * info.height <= maxPixels else { throw SquishError.tooLarge(info.width, info.height) }
        var px = [UInt8](repeating: 0, count: info.width * info.height * info.channels)
        let r = data.withUnsafeBytes { src in
            px.withUnsafeMutableBufferPointer { sqi_decode(src.bindMemory(to: UInt8.self).baseAddress, data.count, $0.baseAddress) }
        }
        guard r == 0 else { throw SquishError.codec(r) }
        return (try makeImage(px, info.width, info.height, info.channels), info)
    }

    /// The small image stored inside large lossless photos, or nil. Takes milliseconds.
    static func preview(_ data: Data) -> CGImage? {
        let small: Data? = data.withUnsafeBytes {
            var p: UnsafePointer<UInt8>? = nil, n = 0
            guard sqi_preview($0.bindMemory(to: UInt8.self).baseAddress, data.count, &p, &n) == 0, let p else { return nil }
            return Data(bytes: p, count: n)
        }
        return small.flatMap { try? decode($0).0 }
    }

    /// Encode a CGImage. Fully opaque alpha is dropped; gray images are stored as 1 (or 2) channels.
    static func encode(_ image: CGImage, quality: Int, lossless: Bool) throws -> Data {
        let (px, ch) = try pixels(image)
        var out: UnsafeMutablePointer<UInt8>? = nil
        var len = 0
        let r = px.withUnsafeBufferPointer {
            sqi_encode($0.baseAddress, Int32(image.width), Int32(image.height), Int32(ch), Int32(quality), lossless ? 1 : 0, &out, &len)
        }
        guard r == 0, let out else { throw SquishError.codec(r) }
        defer { sqi_free(out) }
        return Data(bytes: out, count: len)
    }

    /// Load any image macOS can read. Raster formats go through ImageIO with EXIF orientation applied;
    /// vector formats ImageIO can't decode (SVG, EPS, PDF…) are rasterized by AppKit at 2x their natural size.
    static func loadImage(_ url: URL) throws -> CGImage {
        if let src = CGImageSourceCreateWithURL(url as CFURL, nil), CGImageSourceGetCount(src) > 0 {
            let props = CGImageSourceCopyPropertiesAtIndex(src, 0, nil) as? [CFString: Any] ?? [:]
            let w = props[kCGImagePropertyPixelWidth] as? Int ?? 0, h = props[kCGImagePropertyPixelHeight] as? Int ?? 0
            if w > 0, h > 0, let img = CGImageSourceCreateThumbnailAtIndex(src, 0, [
                kCGImageSourceCreateThumbnailFromImageAlways: true,
                kCGImageSourceCreateThumbnailWithTransform: true,   // honor EXIF orientation
                kCGImageSourceThumbnailMaxPixelSize: max(w, h),     // full size, no downscale
                kCGImageSourceShouldCacheImmediately: true,
            ] as CFDictionary) { return img }
            if let img = CGImageSourceCreateImageAtIndex(src, 0, nil) { return img }
        }
        guard let ns = NSImage(contentsOf: url), ns.size.width > 0, ns.size.height > 0 else { throw SquishError.unreadable }
        let scale = min(2, 8192 / max(ns.size.width, ns.size.height))
        let w = max(1, Int(ns.size.width * scale)), h = max(1, Int(ns.size.height * scale))
        guard let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0,
                                  space: CGColorSpace(name: CGColorSpace.sRGB)!,
                                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { throw SquishError.unreadable }
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = NSGraphicsContext(cgContext: ctx, flipped: false)
        ns.draw(in: NSRect(x: 0, y: 0, width: w, height: h))
        NSGraphicsContext.restoreGraphicsState()
        guard let img = ctx.makeImage() else { throw SquishError.unreadable }
        return img
    }

    static func pngData(_ image: CGImage) -> Data? {
        let out = NSMutableData()
        guard let dst = CGImageDestinationCreateWithData(out, "public.png" as CFString, 1, nil) else { return nil }
        CGImageDestinationAddImage(dst, image, nil)
        return CGImageDestinationFinalize(dst) ? out as Data : nil
    }

    // MARK: - pixel conversion

    private static func makeImage(_ px: [UInt8], _ w: Int, _ h: Int, _ ch: Int) throws -> CGImage {
        // expand to RGBA (non-premultiplied alpha) or RGBX; 1-channel stays gray
        let gray = ch == 1
        let bpp = gray ? 1 : 4
        var buf = [UInt8](repeating: 255, count: w * h * bpp)
        if gray { buf = px } else {
            for i in 0..<(w * h) {
                let s = i * ch, d = i * 4
                switch ch {
                case 2: buf[d] = px[s]; buf[d + 1] = px[s]; buf[d + 2] = px[s]; buf[d + 3] = px[s + 1]
                case 3: buf[d] = px[s]; buf[d + 1] = px[s + 1]; buf[d + 2] = px[s + 2]
                default: buf[d] = px[s]; buf[d + 1] = px[s + 1]; buf[d + 2] = px[s + 2]; buf[d + 3] = px[s + 3]
                }
            }
        }
        let alpha: CGImageAlphaInfo = gray ? .none : (ch == 2 || ch == 4) ? .last : .noneSkipLast
        guard let provider = CGDataProvider(data: Data(buf) as CFData),
              let img = CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: bpp * 8, bytesPerRow: w * bpp,
                                space: gray ? CGColorSpaceCreateDeviceGray() : CGColorSpace(name: CGColorSpace.sRGB)!,
                                bitmapInfo: CGBitmapInfo(rawValue: alpha.rawValue), provider: provider,
                                decode: nil, shouldInterpolate: true, intent: .defaultIntent)
        else { throw SquishError.unreadable }
        return img
    }

    /// Render to sRGB RGBA8, un-premultiply, then pick the smallest channel layout that loses nothing.
    private static func pixels(_ image: CGImage) throws -> ([UInt8], Int) {
        let w = image.width, h = image.height, n = w * h
        var rgba = [UInt8](repeating: 0, count: n * 4)
        let ok = rgba.withUnsafeMutableBytes { buf -> Bool in
            guard let ctx = CGContext(data: buf.baseAddress, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w * 4,
                                      space: CGColorSpace(name: CGColorSpace.sRGB)!,
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }
            ctx.draw(image, in: CGRect(x: 0, y: 0, width: w, height: h))
            return true
        }
        guard ok else { throw SquishError.unreadable }
        var opaque = true, gray = true
        for i in 0..<n {
            let d = i * 4, a = Int(rgba[d + 3])
            if a < 255 {
                opaque = false
                if a > 0 { for c in 0..<3 { rgba[d + c] = UInt8(min(255, (Int(rgba[d + c]) * 255 + a / 2) / a)) } }
            }
            if rgba[d] != rgba[d + 1] || rgba[d] != rgba[d + 2] { gray = false }
        }
        let keep: [Int] = gray ? (opaque ? [0] : [0, 3]) : (opaque ? [0, 1, 2] : [0, 1, 2, 3])
        if keep.count == 4 { return (rgba, 4) }
        var out = [UInt8](repeating: 0, count: n * keep.count)
        for i in 0..<n { for (k, c) in keep.enumerated() { out[i * keep.count + k] = rgba[i * 4 + c] } }
        return (out, keep.count)
    }
}
