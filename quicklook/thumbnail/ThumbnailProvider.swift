// Finder icon thumbnails for .sqi files.
import CoreGraphics
import Foundation
import QuickLookThumbnailing

@objc(ThumbnailProvider)
final class ThumbnailProvider: QLThumbnailProvider {
    override func provideThumbnail(for request: QLFileThumbnailRequest, _ handler: @escaping (QLThumbnailReply?, Error?) -> Void) {
        do {
            // ponytail: full decode even for small thumbnails; a DC-only low-res decode is the upgrade if slow
            let (image, _) = try Squish.decode(try Data(contentsOf: request.fileURL), maxPixels: Squish.quickLookMaxPixels)
            let max = request.maximumSize
            let s = min(max.width / CGFloat(image.width), max.height / CGFloat(image.height), 1)
            let size = CGSize(width: Swift.max(1, (CGFloat(image.width) * s).rounded()),
                              height: Swift.max(1, (CGFloat(image.height) * s).rounded()))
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
