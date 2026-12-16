import AppKit

let directory = URL(fileURLWithPath: CommandLine.arguments[1])

func renderIcon(size: Int) -> Data {
    let bitmap = NSBitmapImageRep(
        bitmapDataPlanes: nil, pixelsWide: size, pixelsHigh: size, bitsPerSample: 8,
        samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB,
        bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.saveGraphicsState()
    defer { NSGraphicsContext.restoreGraphicsState() }
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: bitmap)
    let context = NSGraphicsContext.current!.cgContext
    context.scaleBy(x: CGFloat(size) / 1024, y: CGFloat(size) / 1024)
    let background = NSBezierPath(
        roundedRect: CGRect(x: 98, y: 98, width: 828, height: 828), xRadius: 188, yRadius: 188)
    let navy = NSColor(srgbRed: 0.04, green: 0.09, blue: 0.18, alpha: 1)
    let blue = NSColor(srgbRed: 0.10, green: 0.30, blue: 0.49, alpha: 1)
    NSGradient(starting: navy, ending: blue)!.draw(in: background, angle: 70)
    context.translateBy(x: 512, y: 512)
    context.setLineCap(.round)
    context.setLineWidth(56)
    context.setStrokeColor(NSColor.white.cgColor)
    for _ in 0..<4 {
        context.move(to: CGPoint(x: 130, y: 264))
        context.addArc(tangent1End: CGPoint(x: 264, y: 264), tangent2End: CGPoint(x: 264, y: 130), radius: 80)
        context.addLine(to: CGPoint(x: 264, y: 130))
        context.strokePath()
        context.rotate(by: .pi / 2)
    }
    context.rotate(by: .pi / 4)
    context.setStrokeColor(NSColor(srgbRed: 0.15, green: 0.89, blue: 1, alpha: 1).cgColor)
    for offset in [-170, -30] {
        context.addPath(
            CGPath(
                roundedRect: CGRect(x: offset, y: -77, width: 200, height: 154),
                cornerWidth: 74, cornerHeight: 74, transform: nil))
        context.strokePath()
    }
    return bitmap.representation(using: .png, properties: [:])!
}

for base in [16, 32, 128, 256, 512] {
    for scale in [1, 2] {
        let suffix = scale == 1 ? "" : "@2x"
        let url = directory.appendingPathComponent("icon_\(base)x\(base)\(suffix).png")
        try renderIcon(size: base * scale).write(to: url)
    }
}
