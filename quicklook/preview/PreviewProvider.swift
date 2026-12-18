// Quick Look (spacebar) preview for .sqi files.
import CoreGraphics
import Foundation
import QuickLookUI

@objc(PreviewProvider)
final class PreviewProvider: QLPreviewProvider, QLPreviewingController {
    func providePreview(for request: QLFilePreviewRequest) async throws -> QLPreviewReply {
        let (image, _) = try Squish.decode(try Data(contentsOf: request.fileURL), maxPixels: Squish.quickLookMaxPixels)
        // cap the drawing surface; Quick Look scales the bitmap to the window anyway
        let scale = min(1, 4096 / CGFloat(max(image.width, image.height)))
        let size = CGSize(width: (CGFloat(image.width) * scale).rounded(), height: (CGFloat(image.height) * scale).rounded())
        return QLPreviewReply(contextSize: size, isBitmap: true) { ctx, _ in
            ctx.interpolationQuality = .high
            // bitmap context may be 2x (Retina): fill its real pixel bounds, not the point size
            ctx.draw(image, in: ctx.width > 0 ? CGRect(x: 0, y: 0, width: ctx.width, height: ctx.height) : CGRect(origin: .zero, size: size))
        }
    }
}
