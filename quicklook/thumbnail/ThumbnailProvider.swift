// Finder icon thumbnails for .sqi files.
import CoreGraphics
import Foundation
import QuickLookThumbnailing

@objc(ThumbnailProvider)
final class ThumbnailProvider: QLThumbnailProvider {
    override func provideThumbnail(for request: QLFileThumbnailRequest, _ handler: @escaping (QLThumbnailReply?, Error?) -> Void) {
        do {
            let data = try Data(contentsOf: request.fileURL), info = try Squish.info(data)
            let max = request.maximumSize
            // large lossless photos carry a small preview: use it unless it would be enlarged more than 1.5x, or if the
            // image is over the limit. Slightly soft at once beats sharp after several seconds.
            let image: CGImage
            if let p = Squish.preview(data), Swift.max(max.width, max.height) * request.scale <= 1.5 * CGFloat(Swift.max(p.width, p.height))
                || info.width * info.height > Squish.quickLookMaxPixelsV4 { image = p }
            else { image = try Squish.decode(data, quickLook: true).0 }
            let s = min(max.width / CGFloat(info.width), max.height / CGFloat(info.height), 1)
            let size = CGSize(width: Swift.max(1, (CGFloat(info.width) * s).rounded()),
                              height: Swift.max(1, (CGFloat(info.height) * s).rounded()))
            handler(QLThumbnailReply(contextSize: size) { ctx -> Bool in
                ctx.interpolationQuality = .high
                // bitmap context may be 2x (Retina): fill its real pixel bounds, not the point size
                ctx.draw(image, in: ctx.width > 0 ? CGRect(x: 0, y: 0, width: ctx.width, height: ctx.height) : CGRect(origin: .zero, size: size))
                return true
            }, nil)
        } catch {
            handler(nil, error)
        }
    }
}
