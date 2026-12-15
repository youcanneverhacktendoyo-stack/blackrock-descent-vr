import Cocoa
import CoreGraphics
import CoreText

func makeContext(width: Int, height: Int) -> CGContext {
    let cs = CGColorSpaceCreateDeviceRGB()
    let ctx = CGContext(
        data: nil, width: width, height: height,
        bitsPerComponent: 8, bytesPerRow: width * 4, space: cs,
        bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
    )!
    ctx.interpolationQuality = .high
    ctx.setAllowsAntialiasing(true)
    ctx.setShouldAntialias(true)
    return ctx
}

func savePNG(_ ctx: CGContext, path: String) {
    let img = ctx.makeImage()!
    let rep = NSBitmapImageRep(cgImage: img)
    let data = rep.representation(using: .png, properties: [:])!
    try! data.write(to: URL(fileURLWithPath: path))
    print("Saved \(path) (\(img.width)x\(img.height))")
}

func roundedRectPath(_ rect: CGRect, radius: CGFloat) -> CGPath {
    return CGPath(roundedRect: rect, cornerWidth: radius, cornerHeight: radius, transform: nil)
}

func drawText(_ ctx: CGContext, _ text: String, x: CGFloat, y: CGFloat, size: CGFloat,
              color: NSColor, bold: Bool = true, align: NSTextAlignment = .center, maxW: CGFloat = 1000) {
    NSGraphicsContext.saveGraphicsState()
    let nsCtx = NSGraphicsContext(cgContext: ctx, flipped: false)
    NSGraphicsContext.current = nsCtx
    let font = NSFont(name: bold ? "PingFangSC-Semibold" : "PingFangSC-Regular", size: size)
        ?? NSFont.systemFont(ofSize: size, weight: bold ? .bold : .regular)
    let style = NSMutableParagraphStyle()
    style.alignment = align
    let attrs: [NSAttributedString.Key: Any] = [
        .font: font,
        .foregroundColor: color,
        .paragraphStyle: style
    ]
    let str = NSAttributedString(string: text, attributes: attrs)
    let rect = CGRect(x: align == .center ? x - maxW / 2 : x, y: y - size * 0.65, width: maxW, height: size * 1.4)
    str.draw(in: rect)
    NSGraphicsContext.restoreGraphicsState()
}

// 1. ui_panel.png (1600x960) — Sleek frosted dark-slate glass card
do {
    let W = 1600, H = 960
    let ctx = makeContext(width: W, height: H)
    ctx.clear(CGRect(x: 0, y: 0, width: W, height: H))

    let card = CGRect(x: 24, y: 24, width: W - 48, height: H - 48)
    let path = roundedRectPath(card, radius: 44)

    // Drop shadow + dark glass gradient
    ctx.saveGState()
    ctx.addPath(path)
    ctx.clip()
    let cs = CGColorSpaceCreateDeviceRGB()
    let grad = CGGradient(colorsSpace: cs, colors: [
        CGColor(red: 0.055, green: 0.082, blue: 0.115, alpha: 0.94),
        CGColor(red: 0.024, green: 0.036, blue: 0.052, alpha: 0.97)
    ] as CFArray, locations: [0.0, 1.0])!
    ctx.drawLinearGradient(grad, start: CGPoint(x: 0, y: CGFloat(H)), end: CGPoint(x: 0, y: 0), options: [])

    // Subtle alpine ridge accent glow at top
    let glow = CGGradient(colorsSpace: cs, colors: [
        CGColor(red: 1.0, green: 0.48, blue: 0.10, alpha: 0.18),
        CGColor(red: 1.0, green: 0.48, blue: 0.10, alpha: 0.0)
    ] as CFArray, locations: [0.0, 1.0])!
    ctx.drawRadialGradient(glow, startCenter: CGPoint(x: CGFloat(W) * 0.5, y: CGFloat(H) - 40),
                           startRadius: 20, endCenter: CGPoint(x: CGFloat(W) * 0.5, y: CGFloat(H) - 40),
                           endRadius: 680, options: [])

    // Top orange-gold accent bar
    ctx.setFillColor(CGColor(red: 1.0, green: 0.50, blue: 0.10, alpha: 0.95))
    ctx.fill(CGRect(x: 24, y: H - 34, width: W - 48, height: 10))
    ctx.restoreGState()

    // Crisp inner glass rim border
    ctx.addPath(path)
    ctx.setStrokeColor(CGColor(red: 0.45, green: 0.65, blue: 0.85, alpha: 0.30))
    ctx.setLineWidth(3.0)
    ctx.strokePath()

    savePNG(ctx, path: "app/assets/textures/ui_panel.png")
}

// 2. help_zh.png (1600x420) — 4-Card Visual Hand & Eye Control Guide
do {
    let W = 1600, H = 420
    let ctx = makeContext(width: W, height: H)
    ctx.clear(CGRect(x: 0, y: 0, width: W, height: H))

    struct CardSpec {
        let title: String
        let sub: String
        let accent: (CGFloat, CGFloat, CGFloat)
        let kind: Int
    }
    let cards = [
        CardSpec(title: "双手左右平移", sub: "左拐 / 右拐转向", accent: (0.22, 0.88, 1.00), kind: 0),
        CardSpec(title: "双手向上抬高", sub: "加速 / 高抬冲刺", accent: (0.24, 0.95, 0.56), kind: 1),
        CardSpec(title: "双手向下压低", sub: "刹车 / 减速控车", accent: (1.00, 0.36, 0.24), kind: 2),
        CardSpec(title: "捏合 / 注视", sub: "跳跃 / 对准开始", accent: (1.00, 0.72, 0.18), kind: 3),
    ]

    let gap: CGFloat = 24
    let padX: CGFloat = 16
    let cardW = (CGFloat(W) - padX * 2 - gap * 3) / 4.0
    let cardH: CGFloat = CGFloat(H) - 24

    for (i, c) in cards.enumerated() {
        let x = padX + CGFloat(i) * (cardW + gap)
        let y: CGFloat = 12
        let rect = CGRect(x: x, y: y, width: cardW, height: cardH)
        let path = roundedRectPath(rect, radius: 28)

        ctx.saveGState()
        ctx.addPath(path)
        ctx.clip()
        ctx.setFillColor(CGColor(red: 0.08, green: 0.12, blue: 0.17, alpha: 0.90))
        ctx.fill(rect)
        // Top color stripe
        ctx.setFillColor(CGColor(red: c.accent.0, green: c.accent.1, blue: c.accent.2, alpha: 0.92))
        ctx.fill(CGRect(x: x, y: y + cardH - 8, width: cardW, height: 8))
        ctx.restoreGState()

        ctx.addPath(path)
        ctx.setStrokeColor(CGColor(red: c.accent.0, green: c.accent.1, blue: c.accent.2, alpha: 0.45))
        ctx.setLineWidth(2.5)
        ctx.strokePath()

        // Icon circle
        let cx = x + cardW * 0.5
        let cy = y + cardH * 0.63
        let r: CGFloat = 56
        ctx.setFillColor(CGColor(red: c.accent.0, green: c.accent.1, blue: c.accent.2, alpha: 0.16))
        ctx.fillEllipse(in: CGRect(x: cx - r, y: cy - r, width: r * 2, height: r * 2))

        ctx.setStrokeColor(CGColor(red: c.accent.0, green: c.accent.1, blue: c.accent.2, alpha: 1.0))
        ctx.setFillColor(CGColor(red: c.accent.0, green: c.accent.1, blue: c.accent.2, alpha: 1.0))
        ctx.setLineWidth(6.0)
        ctx.setLineCap(.round)
        ctx.setLineJoin(.round)

        if c.kind == 0 {
            // Left-Right Steering arrows + handlebar bar
            ctx.move(to: CGPoint(x: cx - 34, y: cy))
            ctx.addLine(to: CGPoint(x: cx + 34, y: cy))
            ctx.strokePath()
            // Left arrowhead
            ctx.move(to: CGPoint(x: cx - 22, y: cy + 14))
            ctx.addLine(to: CGPoint(x: cx - 38, y: cy))
            ctx.addLine(to: CGPoint(x: cx - 22, y: cy - 14))
            ctx.strokePath()
            // Right arrowhead
            ctx.move(to: CGPoint(x: cx + 22, y: cy + 14))
            ctx.addLine(to: CGPoint(x: cx + 38, y: cy))
            ctx.addLine(to: CGPoint(x: cx + 22, y: cy - 14))
            ctx.strokePath()
        } else if c.kind == 1 {
            // Upward acceleration arrow + speed chevrons
            ctx.move(to: CGPoint(x: cx, y: cy - 30))
            ctx.addLine(to: CGPoint(x: cx, y: cy + 30))
            ctx.strokePath()
            ctx.move(to: CGPoint(x: cx - 20, y: cy + 10))
            ctx.addLine(to: CGPoint(x: cx, y: cy + 32))
            ctx.addLine(to: CGPoint(x: cx + 20, y: cy + 10))
            ctx.strokePath()
            ctx.move(to: CGPoint(x: cx - 16, y: cy - 14))
            ctx.addLine(to: CGPoint(x: cx, y: cy + 4))
            ctx.addLine(to: CGPoint(x: cx + 16, y: cy - 14))
            ctx.strokePath()
        } else if c.kind == 2 {
            // Downward brake arrow + stop bar
            ctx.move(to: CGPoint(x: cx, y: cy + 30))
            ctx.addLine(to: CGPoint(x: cx, y: cy - 18))
            ctx.strokePath()
            ctx.move(to: CGPoint(x: cx - 20, y: cy - 2))
            ctx.addLine(to: CGPoint(x: cx, y: cy - 22))
            ctx.addLine(to: CGPoint(x: cx + 20, y: cy - 2))
            ctx.strokePath()
            ctx.move(to: CGPoint(x: cx - 28, y: cy - 34))
            ctx.addLine(to: CGPoint(x: cx + 28, y: cy - 34))
            ctx.strokePath()
        } else {
            // Pinch / Eye ring
            ctx.strokeEllipse(in: CGRect(x: cx - 28, y: cy - 20, width: 56, height: 40))
            ctx.fillEllipse(in: CGRect(x: cx - 10, y: cy - 10, width: 20, height: 20))
        }

        drawText(ctx, c.title, x: cx, y: y + 122, size: 34,
                 color: NSColor(red: 0.96, green: 0.98, blue: 1.0, alpha: 1), bold: true, maxW: cardW - 20)
        drawText(ctx, c.sub, x: cx, y: y + 58, size: 28,
                 color: NSColor(red: c.accent.0, green: c.accent.1, blue: c.accent.2, alpha: 1), bold: false, maxW: cardW - 20)
    }

    savePNG(ctx, path: "app/assets/textures/help_zh.png")
}

// 3. guide_hud_zh.png (1600x240) — In-ride floating onboarding guide pill
do {
    let W = 1600, H = 240
    let ctx = makeContext(width: W, height: H)
    ctx.clear(CGRect(x: 0, y: 0, width: W, height: H))

    let rect = CGRect(x: 16, y: 16, width: CGFloat(W) - 32, height: CGFloat(H) - 32)
    let path = roundedRectPath(rect, radius: 36)
    ctx.saveGState()
    ctx.addPath(path)
    ctx.clip()
    ctx.setFillColor(CGColor(red: 0.03, green: 0.05, blue: 0.08, alpha: 0.86))
    ctx.fill(rect)
    ctx.setFillColor(CGColor(red: 0.22, green: 0.88, blue: 1.0, alpha: 0.85))
    ctx.fill(CGRect(x: 16, y: CGFloat(H) - 22, width: CGFloat(W) - 32, height: 6))
    ctx.restoreGState()

    ctx.addPath(path)
    ctx.setStrokeColor(CGColor(red: 0.30, green: 0.78, blue: 0.95, alpha: 0.42))
    ctx.setLineWidth(2.5)
    ctx.strokePath()

    drawText(ctx, "操作指引  ·  无手柄手追模式", x: CGFloat(W) * 0.5, y: 170, size: 30,
             color: NSColor(red: 1.0, green: 0.72, blue: 0.22, alpha: 1), bold: true, maxW: 1200)

    let items: [(String, NSColor)] = [
        ("◀ 左移/右移双手 : 左拐/右拐 ▶", NSColor(red: 0.30, green: 0.92, blue: 1.0, alpha: 1)),
        ("▲ 抬高双手 : 加速/冲刺", NSColor(red: 0.30, green: 0.96, blue: 0.58, alpha: 1)),
        ("▼ 压低双手 : 刹车减速", NSColor(red: 1.0, green: 0.42, blue: 0.28, alpha: 1)),
        ("● 捏合手指 : 跳跃", NSColor(red: 1.0, green: 0.82, blue: 0.30, alpha: 1)),
    ]
    let colW = (CGFloat(W) - 80) / 4.0
    for (i, item) in items.enumerated() {
        let cx = 40 + colW * (CGFloat(i) + 0.5)
        drawText(ctx, item.0, x: cx, y: 92, size: 28, color: item.1, bold: true, maxW: colW - 8)
    }

    savePNG(ctx, path: "app/assets/textures/guide_hud_zh.png")
}
