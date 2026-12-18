// Quick Look (spacebar) preview for .sqi files.
import CoreGraphics
import Foundation
import QuickLookUI

@objc(PreviewProvider)
final class PreviewProvider: QLPreviewProvider, QLPreviewingController {
    func providePreview(for request: QLFilePreviewRequest) async throws -> QLPreviewReply {
        let data = try Data(contentsOf: request.fileURL), info = try Squish.info(data)
        // over the Quick Look limit: show the small preview that large lossless photos carry
        let image: CGImage
        do { image = try Squish.decode(data, quickLook: true).0 }
        catch SquishError.tooLarge(let w, let h) {
            guard let p = Squish.preview(data) else { throw SquishError.tooLarge(w, h) }
            image = p
        }
        // cap the drawing surface; Quick Look scales the bitmap to the window anyway
        let scale = min(1, 4096 / CGFloat(max(info.width, info.height)))
        let size = CGSize(width: (CGFloat(info.width) * scale).rounded(), height: (CGFloat(info.height) * scale).rounded())
        return QLPreviewReply(contextSize: size, isBitmap: true) { ctx, _ in
            ctx.interpolationQuality = .high
            // bitmap context may be 2x (Retina): fill its real pixel bounds, not the point size
            ctx.draw(image, in: ctx.width > 0 ? CGRect(x: 0, y: 0, width: ctx.width, height: ctx.height) : CGRect(origin: .zero, size: size))
        }
    }
}
