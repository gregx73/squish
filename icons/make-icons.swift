// Draws the Squish icons (app + .sqi document) in code and writes iconsets for iconutil.
// Usage: swift icons/make-icons.swift <outdir>
//   -> <outdir>/AppIcon.iconset, <outdir>/SquishDoc.iconset, <outdir>/preview.png
// Concept: a photo squashed like jelly between [ ] brackets, arrows pushing inward ("squish" an image). Cartoon style.
// Everything is drawn on a 1024-unit canvas; sizes <= 32 px get a simplified drawing.
import AppKit
import CoreGraphics
import ImageIO

func rgb(_ hex: UInt32, _ a: CGFloat = 1) -> CGColor {
    CGColor(srgbRed: CGFloat(hex >> 16 & 255) / 255, green: CGFloat(hex >> 8 & 255) / 255, blue: CGFloat(hex & 255) / 255, alpha: a)
}
let teal = rgb(0x14B8A6), violet = rgb(0x7C3AED), deepViolet = rgb(0x4C1D95), midViolet = rgb(0x6D28D9)
let sun = rgb(0xFCD34D)

func gradient(_ colors: [CGColor]) -> CGGradient {
    CGGradient(colorsSpace: CGColorSpace(name: CGColorSpace.sRGB), colors: colors as CFArray, locations: nil)!
}

/// Squashed glossy ball resting on y = cy - h/2. `px` is the output size (for minimum line widths).
/// Photo card squeezed from the sides: straight left/right edges, top and bottom bulging outward.
func cardPath(_ r: CGRect, radius: CGFloat, bulge: CGFloat) -> CGPath {
    let p = CGMutablePath()
    p.move(to: CGPoint(x: r.minX + radius, y: r.minY))
    p.addQuadCurve(to: CGPoint(x: r.maxX - radius, y: r.minY), control: CGPoint(x: r.midX, y: r.minY - bulge))
    p.addArc(tangent1End: CGPoint(x: r.maxX, y: r.minY), tangent2End: CGPoint(x: r.maxX, y: r.minY + radius), radius: radius)
    p.addLine(to: CGPoint(x: r.maxX, y: r.maxY - radius))
    p.addArc(tangent1End: CGPoint(x: r.maxX, y: r.maxY), tangent2End: CGPoint(x: r.maxX - radius, y: r.maxY), radius: radius)
    p.addQuadCurve(to: CGPoint(x: r.minX + radius, y: r.maxY), control: CGPoint(x: r.midX, y: r.maxY + bulge))
    p.addArc(tangent1End: CGPoint(x: r.minX, y: r.maxY), tangent2End: CGPoint(x: r.minX, y: r.maxY - radius), radius: radius)
    p.addLine(to: CGPoint(x: r.minX, y: r.minY + radius))
    p.addArc(tangent1End: CGPoint(x: r.minX, y: r.minY), tangent2End: CGPoint(x: r.minX + radius, y: r.minY), radius: radius)
    p.closeSubpath()
    return p
}

/// The motif on a 1024 canvas around (cx, cy), scaled by `k`: a photo card squashed like jelly between chunky
/// [ ] brackets, cartoon style: ink outlines, hard offset shadows, a smiling sun, pop marks where it bulges.
func drawMotif(_ c: CGContext, cx: CGFloat, cy: CGFloat, k: CGFloat, small: Bool, unit: CGFloat,
               bracket: CGColor, chevrons: Bool) {
    let ink = rgb(0x2E1065), inkW = max(20 * k, 1.2 * unit)
    let cw = 430 * k, ch = 420 * k
    let card = CGRect(x: cx - cw / 2, y: cy - ch / 2, width: cw, height: ch)
    let path = cardPath(card, radius: 48 * k, bulge: 62 * k)
    func sticker(_ p: CGPath, _ fill: CGColor) {   // hard cartoon shadow, fill, ink outline
        if !small { c.saveGState(); c.translateBy(x: 10 * k, y: -16 * k); c.addPath(p); c.setFillColor(rgb(0x1E1B4B, 0.35)); c.fillPath(); c.restoreGState() }
        c.addPath(p); c.setFillColor(fill); c.fillPath()
        c.addPath(p); c.setStrokeColor(ink); c.setLineWidth(inkW); c.setLineJoin(.round); c.strokePath()
    }
    func stickerLine(_ line: CGPath, _ width: CGFloat, _ fill: CGColor) {   // same look for stroked shapes, no seams
        c.setLineCap(.round); c.setLineJoin(.round)
        if !small { c.saveGState(); c.translateBy(x: 10 * k, y: -16 * k); c.addPath(line); c.setStrokeColor(rgb(0x1E1B4B, 0.35)); c.setLineWidth(width + inkW); c.strokePath(); c.restoreGState() }
        c.addPath(line); c.setStrokeColor(ink); c.setLineWidth(width + inkW); c.strokePath()
        c.addPath(line); c.setStrokeColor(fill); c.setLineWidth(width - inkW); c.strokePath()
    }
    sticker(path, rgb(0xFFFFFF))
    let frame = max(26 * k, 1.5 * unit)
    let inner = card.insetBy(dx: frame, dy: frame)
    let innerPath = cardPath(inner, radius: 26 * k, bulge: 54 * k)
    c.saveGState()
    c.addPath(innerPath); c.clip()
    c.drawLinearGradient(gradient([rgb(0x67E8F9), rgb(0xF0ABFC)]), start: CGPoint(x: 0, y: inner.maxY + 54 * k),
                         end: CGPoint(x: 0, y: inner.minY), options: [])
    func hills(_ pts: [(CGFloat, CGFloat)], _ color: CGColor) {   // rounded cartoon hills, points in inner-rect fractions
        let P = pts.map { CGPoint(x: inner.minX + $0.0 * inner.width, y: inner.minY + $0.1 * inner.height) }
        let hp = CGMutablePath()
        hp.move(to: P[0])
        for i in 1..<P.count - 1 { hp.addArc(tangent1End: P[i], tangent2End: P[i + 1], radius: 40 * k) }
        hp.addLine(to: P[P.count - 1]); hp.closeSubpath()
        c.addPath(hp); c.setFillColor(color); c.fillPath()
        if !small { c.addPath(hp); c.setStrokeColor(ink); c.setLineWidth(inkW * 0.7); c.setLineJoin(.round); c.strokePath() }
    }
    // sun with a happy face
    let sunC = CGPoint(x: inner.minX + inner.width * 0.68, y: inner.minY + inner.height * 0.68), r = inner.width * 0.17
    let sunRect = CGRect(x: sunC.x - r, y: sunC.y - r, width: 2 * r, height: 2 * r)
    c.setFillColor(sun); c.fillEllipse(in: sunRect)
    if !small {
        c.setStrokeColor(ink); c.setLineWidth(inkW * 0.7); c.strokeEllipse(in: sunRect)
        c.setLineCap(.round); c.setLineWidth(inkW * 0.55)
        for side in [-1.0, 1.0] as [CGFloat] {   // ^ ^ eyes
            let ex = sunC.x + side * r * 0.38, ey = sunC.y + r * 0.12
            c.beginPath(); c.addArc(center: CGPoint(x: ex, y: ey - r * 0.12), radius: r * 0.2, startAngle: .pi * 0.2, endAngle: .pi * 0.8, clockwise: false); c.strokePath()
        }
        c.beginPath(); c.addArc(center: CGPoint(x: sunC.x, y: sunC.y - r * 0.12), radius: r * 0.34, startAngle: .pi * 1.15, endAngle: .pi * 1.85, clockwise: false); c.strokePath()
        c.setFillColor(rgb(0xFB7185, 0.7))   // blush
        for side in [-1.0, 1.0] as [CGFloat] {
            c.fillEllipse(in: CGRect(x: sunC.x + side * r * 0.62 - r * 0.16, y: sunC.y - r * 0.28, width: r * 0.32, height: r * 0.2))
        }
    }
    if !small { hills([(-0.15, -0.2), (0.3, 0.55), (0.62, 0.22), (1.15, -0.2)], rgb(0xA78BFA)) }
    hills([(-0.15, -0.2), (0.12, 0.34), (0.5, 0.08), (0.82, 0.4), (1.15, -0.2)], rgb(0x7C3AED))
    c.restoreGState()
    if !small { c.addPath(innerPath); c.setStrokeColor(ink); c.setLineWidth(inkW * 0.7); c.strokePath() }

    // bounce arcs where the squashed card bulges out
    if !small {
        c.setStrokeColor(rgb(0x8B5CF6, 0.85)); c.setLineCap(.round)
        for sy in [1.0, -1.0] as [CGFloat] {
            for (i, (dist, span)) in [(CGFloat(40), CGFloat(0.28)), (CGFloat(80), CGFloat(0.2))].enumerated() {
                c.setLineWidth((i == 0 ? 18 : 14) * k)
                let y0 = cy + sy * (ch / 2 + 62 * k + dist * k), half = cw * span
                c.beginPath()
                c.move(to: CGPoint(x: cx - half, y: y0 - sy * 10 * k))
                c.addQuadCurve(to: CGPoint(x: cx + half, y: y0 - sy * 10 * k), control: CGPoint(x: cx, y: y0 + sy * 22 * k))
                c.strokePath()
            }
        }
    }

    // chunky [ ] brackets squeezing the card
    let lw = max(54 * k, 2.4 * unit), gap = 20 * k, arm = 74 * k, over = 18 * k
    let brackets = CGMutablePath()
    for side in [-1.0, 1.0] as [CGFloat] {
        let x = cx + side * (cw / 2 + gap + lw / 2), top = card.maxY + over, bottom = card.minY - over
        brackets.move(to: CGPoint(x: x - side * arm, y: top))
        brackets.addLine(to: CGPoint(x: x, y: top))
        brackets.addLine(to: CGPoint(x: x, y: bottom))
        brackets.addLine(to: CGPoint(x: x - side * arm, y: bottom))
    }
    stickerLine(brackets, lw, bracket)
    // fat outlined arrows pushing inward
    guard chevrons && !small else { return }
    for side in [-1.0, 1.0] as [CGFloat] {
        let tip = cx + side * (cw / 2 + gap + lw + 36 * k), back = tip + side * 48 * k, half = 50 * k
        let a = CGMutablePath()
        a.move(to: CGPoint(x: back, y: cy + half)); a.addLine(to: CGPoint(x: tip, y: cy)); a.addLine(to: CGPoint(x: back, y: cy - half))
        stickerLine(a, 40 * k, rgb(0xFDE047))
    }
}

/// Small white four-point sparkle.
func sparkle(_ c: CGContext, _ p: CGPoint, _ r: CGFloat) {
    let s = CGMutablePath()
    s.move(to: CGPoint(x: p.x, y: p.y + r))
    s.addQuadCurve(to: CGPoint(x: p.x + r, y: p.y), control: p)
    s.addQuadCurve(to: CGPoint(x: p.x, y: p.y - r), control: p)
    s.addQuadCurve(to: CGPoint(x: p.x - r, y: p.y), control: p)
    s.addQuadCurve(to: CGPoint(x: p.x, y: p.y + r), control: p)
    c.addPath(s); c.setFillColor(rgb(0xFDE047)); c.fillPath()
    c.addPath(s); c.setStrokeColor(rgb(0x2E1065)); c.setLineWidth(r * 0.22); c.setLineJoin(.round); c.strokePath()
}

/// Apple's continuous-corner icon shape (superellipse), inset to the macOS icon grid.
func squircle(_ r: CGRect) -> CGPath {
    let p = CGMutablePath(), n: CGFloat = 5, steps = 360
    for i in 0..<steps {
        let t = CGFloat(i) / CGFloat(steps) * 2 * .pi
        let ct = cos(t), st = sin(t)
        let x = pow(abs(ct), 2 / n) * (ct < 0 ? -1 : 1), y = pow(abs(st), 2 / n) * (st < 0 ? -1 : 1)
        let pt = CGPoint(x: r.midX + x * r.width / 2, y: r.midY + y * r.height / 2)
        i == 0 ? p.move(to: pt) : p.addLine(to: pt)
    }
    p.closeSubpath()
    return p
}

func drawApp(_ c: CGContext, px: Int) {
    let small = px <= 32, unit = 1024 / CGFloat(px)
    let tile = CGRect(x: 100, y: 100, width: 824, height: 824)
    let path = squircle(tile)
    // drop shadow like system icons
    c.saveGState()
    c.setShadow(offset: CGSize(width: 0, height: -12), blur: 30, color: rgb(0x000000, 0.30))
    c.addPath(path); c.setFillColor(rgb(0xFFFFFF)); c.fillPath()
    c.restoreGState()
    c.saveGState()
    c.addPath(path); c.clip()
    c.drawLinearGradient(gradient([rgb(0xFFFFFF), rgb(0xF5F3FF)]), start: CGPoint(x: 0, y: tile.maxY),
                         end: CGPoint(x: 0, y: tile.minY), options: [])
    if !small {   // polka dots
        c.setFillColor(rgb(0x8B5CF6, 0.08))
        for row in 0..<9 { for col in 0..<9 where (row + col) % 2 == 0 {
            let p = CGPoint(x: tile.minX + 46 + CGFloat(col) * 92, y: tile.minY + 46 + CGFloat(row) * 92)
            c.fillEllipse(in: CGRect(x: p.x - 14, y: p.y - 14, width: 28, height: 28))
        } }
    }
    // top-lit sheen
    c.drawLinearGradient(gradient([rgb(0xFFFFFF, 0.22), rgb(0xFFFFFF, 0)]), start: CGPoint(x: 0, y: tile.maxY),
                         end: CGPoint(x: 0, y: tile.midY), options: [])
    c.restoreGState()
    if !small {   // faint inner rim
        c.saveGState()
        c.addPath(path); c.clip()
        c.addPath(path); c.setStrokeColor(rgb(0x000000, 0.12)); c.setLineWidth(6); c.strokePath()
        c.restoreGState()
    }
    drawMotif(c, cx: 512, cy: 512, k: small ? 1.0 : 0.8, small: small, unit: unit, bracket: rgb(0x8B5CF6), chevrons: true)
    if !small {
        sparkle(c, CGPoint(x: 230, y: 790), 34); sparkle(c, CGPoint(x: 800, y: 250), 28); sparkle(c, CGPoint(x: 790, y: 800), 18)
    }
}

func drawDoc(_ c: CGContext, px: Int) {
    let small = px <= 32, unit = 1024 / CGFloat(px)
    let x: CGFloat = 182, y: CGFloat = 70, w: CGFloat = 660, h: CGFloat = 884, fold: CGFloat = 190
    let page = CGMutablePath()
    let rc: CGFloat = 26   // softly rounded page corners, like system document icons
    page.move(to: CGPoint(x: x + rc, y: y))
    page.addArc(tangent1End: CGPoint(x: x + w, y: y), tangent2End: CGPoint(x: x + w, y: y + rc), radius: rc)
    page.addLine(to: CGPoint(x: x + w, y: y + h - fold)); page.addLine(to: CGPoint(x: x + w - fold, y: y + h))
    page.addArc(tangent1End: CGPoint(x: x, y: y + h), tangent2End: CGPoint(x: x, y: y + h - rc), radius: rc)
    page.addArc(tangent1End: CGPoint(x: x, y: y), tangent2End: CGPoint(x: x + rc, y: y), radius: rc)
    page.closeSubpath()
    c.saveGState()
    c.setShadow(offset: CGSize(width: 0, height: -8), blur: 18, color: rgb(0x000000, 0.25))
    c.addPath(page); c.setFillColor(rgb(0xFFFFFF)); c.fillPath()
    c.restoreGState()
    c.addPath(page); c.setStrokeColor(rgb(0xA1A1AA, 0.6)); c.setLineWidth(max(5, unit)); c.strokePath()
    let corner = CGMutablePath()
    corner.move(to: CGPoint(x: x + w - fold, y: y + h)); corner.addLine(to: CGPoint(x: x + w - fold, y: y + h - fold))
    corner.addLine(to: CGPoint(x: x + w, y: y + h - fold)); corner.closeSubpath()
    c.saveGState()
    c.addPath(corner); c.clip()
    c.drawLinearGradient(gradient([rgb(0xF4F4F5), rgb(0xD4D4D8)]), start: CGPoint(x: x + w - fold, y: y + h - fold),
                         end: CGPoint(x: x + w - fold / 2, y: y + h - fold / 2), options: [])
    c.restoreGState()
    c.addPath(corner); c.setStrokeColor(rgb(0xA1A1AA, 0.6)); c.setLineWidth(max(5, unit)); c.strokePath()

    // Apple-style document icon: the app icon in the middle, the extension in gray below
    let iconSize: CGFloat = small ? 560 : 430
    c.saveGState()
    c.translateBy(x: 512 - iconSize / 2, y: (small ? 470 : 520) - iconSize / 2)
    c.scaleBy(x: iconSize / 1024, y: iconSize / 1024)
    drawApp(c, px: max(16, Int(CGFloat(px) * iconSize / 1024)))
    c.restoreGState()
    guard px >= 64 else { return }
    let font = NSFont.systemFont(ofSize: 118, weight: .semibold)
    let text = NSAttributedString(string: "SQI", attributes: [.font: font, .foregroundColor: NSColor(srgbRed: 0.56, green: 0.56, blue: 0.58, alpha: 1), .kern: 4])
    let line = CTLineCreateWithAttributedString(text)
    let b = CTLineGetBoundsWithOptions(line, .useOpticalBounds)
    c.textPosition = CGPoint(x: 512 - b.width / 2 - b.minX, y: 150 - b.minY)
    CTLineDraw(line, c)
}

func render(_ px: Int, _ draw: (CGContext, Int) -> Void) -> CGImage {
    let c = CGContext(data: nil, width: px, height: px, bitsPerComponent: 8, bytesPerRow: 0,
                      space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    c.interpolationQuality = .high
    c.scaleBy(x: CGFloat(px) / 1024, y: CGFloat(px) / 1024)
    draw(c, px)
    return c.makeImage()!
}

func writePNG(_ img: CGImage, _ url: URL) {
    let d = CGImageDestinationCreateWithURL(url as CFURL, "public.png" as CFString, 1, nil)!
    CGImageDestinationAddImage(d, img, nil)
    precondition(CGImageDestinationFinalize(d), "failed to write \(url.path)")
}

let out = URL(fileURLWithPath: CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "build/icons")
let icons: [(String, (CGContext, Int) -> Void)] = [("AppIcon", drawApp), ("SquishDoc", drawDoc)]
for (name, draw) in icons {
    let dir = out.appendingPathComponent("\(name).iconset")
    try? FileManager.default.removeItem(at: dir)
    try! FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    for pt in [16, 32, 128, 256, 512] {
        writePNG(render(pt, draw), dir.appendingPathComponent("icon_\(pt)x\(pt).png"))
        writePNG(render(pt * 2, draw), dir.appendingPathComponent("icon_\(pt)x\(pt)@2x.png"))
    }
}

// contact sheet: each icon at 512 (from 1024), 128, 64, 32, 16 on light and dark backgrounds
let cols = [512, 128, 64, 32, 16], gap = 24
let sheetW = cols.reduce(0, +) + gap * (cols.count + 1), rowH = 512 + 2 * gap
let sheet = CGContext(data: nil, width: sheetW, height: rowH * 4, bitsPerComponent: 8, bytesPerRow: 0,
                      space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
for (row, (bg, icon)) in [(0xF5F5F7, 0), (0xF5F5F7, 1), (0x1C1C1E, 0), (0x1C1C1E, 1)].enumerated() {
    let y = rowH * (3 - row)
    sheet.setFillColor(rgb(UInt32(bg))); sheet.fill(CGRect(x: 0, y: y, width: sheetW, height: rowH))
    var x = gap
    for s in cols {
        let img = render(s == 512 ? 1024 : s, icons[icon].1)
        sheet.interpolationQuality = s == 512 ? .high : .none
        sheet.draw(img, in: CGRect(x: x, y: y + gap + (512 - s) / 2, width: s, height: s))
        x += s + gap
    }
}
writePNG(sheet.makeImage()!, out.appendingPathComponent("preview.png"))
print("icons written to \(out.path)")
