import AppKit
import ScreenCaptureKit

struct BridgeError: LocalizedError {
    let message: String
    init(_ message: String) { self.message = message }
    var errorDescription: String? { message }
}

struct Crop: Equatable {
    var top = 0
    var sides = 0
    var bottom = 0

    static func suggested(for size: CGSize) -> Crop {
        let excess = Int((size.height - size.width * 9 / 16).rounded())
        return Crop(top: (19...45).contains(excess) ? excess : 0)
    }
}

struct Viewport {
    let capture: CGRect
    let game: CGRect

    init(capture: CGRect, crop: Crop) throws {
        self.capture = capture
        game = CGRect(
            x: capture.minX + CGFloat(crop.sides), y: capture.minY + CGFloat(crop.top),
            width: capture.width - CGFloat(crop.sides * 2),
            height: capture.height - CGFloat(crop.top + crop.bottom))
        guard game.size.width >= 400, game.size.height >= 225, capture.contains(game) else {
            throw BridgeError("裁剪范围过大，请减小边距。")
        }
    }

    func point(horizontal: Int, vertical: Int) -> (Int32, Int32) {
        let positionX = game.minX + CGFloat(horizontal) * game.width / CGFloat(Frame.width)
        let positionY = game.minY + CGFloat(vertical) * game.height / CGFloat(Frame.height)
        return (
            Int32(min(game.maxX - 1, positionX.rounded())),
            Int32(min(game.maxY - 1, positionY.rounded()))
        )
    }

    func frame(from image: CGImage) throws -> Frame {
        let scaleX = CGFloat(image.width) / capture.width
        let scaleY = CGFloat(image.height) / capture.height
        let pixels = CGRect(
            x: ((game.minX - capture.minX) * scaleX).rounded(),
            y: ((game.minY - capture.minY) * scaleY).rounded(),
            width: (game.width * scaleX).rounded(), height: (game.height * scaleY).rounded())
        guard let cropped = image.cropping(to: pixels) else { throw BridgeError("无法裁剪窗口画面。") }
        return try Frame(image: cropped)
    }
}

struct Frame {
    static let width = 1280
    static let height = 720
    private static let color = CGColorSpace(name: CGColorSpace.sRGB)!
    private static let format = CGBitmapInfo.byteOrder32Big.rawValue | CGImageAlphaInfo.premultipliedLast.rawValue
    let rgba: Data

    init(image: CGImage) throws {
        var pixels = Data(count: Self.width * Self.height * 4)
        try pixels.withUnsafeMutableBytes { buffer in
            guard
                let context = CGContext(
                    data: buffer.baseAddress, width: Self.width, height: Self.height,
                    bitsPerComponent: 8, bytesPerRow: Self.width * 4,
                    space: Self.color, bitmapInfo: Self.format)
            else {
                throw BridgeError("无法创建截图缓冲区。")
            }
            context.interpolationQuality = .high
            context.draw(image, in: CGRect(x: 0, y: 0, width: Self.width, height: Self.height))
        }
        rgba = pixels
    }

    var preview: CGImage? {
        guard let provider = CGDataProvider(data: rgba as CFData) else { return nil }
        return CGImage(
            width: Self.width, height: Self.height, bitsPerComponent: 8, bitsPerPixel: 32,
            bytesPerRow: Self.width * 4, space: Self.color, bitmapInfo: CGBitmapInfo(rawValue: Self.format),
            provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent)
    }

    func bgr() throws -> Data {
        var pixels = Data(count: Self.width * Self.height * 3)
        let success = pixels.withUnsafeMutableBytes { output in
            rgba.withUnsafeBytes { input in
                convertPixels(
                    input.bindMemory(to: UInt8.self).baseAddress, output.bindMemory(to: UInt8.self).baseAddress,
                    Int32(Self.width), Int32(Self.height))
            }
        }
        guard success else { throw BridgeError("截图色彩转换失败。") }
        return pixels
    }
}

@MainActor final class GameWindow {
    static let bundleID = "com.hypergryph.arknights"
    static var runningGames: [NSRunningApplication] {
        NSRunningApplication.runningApplications(withBundleIdentifier: bundleID).filter {
            $0.bundleURL?.path.contains("io.playcover.PlayCover") != true
        }
    }
    private let window: SCWindow
    private let filter: SCContentFilter
    private let configuration = SCStreamConfiguration()
    let bounds: CGRect
    var windowFrame: CGRect { window.frame }
    var windowID: CGWindowID { window.windowID }

    static func find() async throws -> GameWindow {
        guard CGPreflightScreenCaptureAccess() else { throw BridgeError("请先允许方舟直连录屏并重新打开应用。") }
        let content = try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: true)
        let gamePIDs = Set(runningGames.map(\.processIdentifier))
        let matches = content.windows.filter { window in
            guard let owner = window.owningApplication else { return false }
            return owner.bundleIdentifier == bundleID && gamePIDs.contains(owner.processID) && window.windowLayer == 0
                && window.frame.width >= 600 && window.frame.height >= 300 && window.frame.width > window.frame.height
        }
        guard let game = matches.first else { throw BridgeError("请打开国服《明日方舟》，将横向游戏窗口放在当前桌面。") }
        guard matches.count == 1 else { throw BridgeError("检测到多个游戏窗口，请仅保留一个。") }
        return try GameWindow(window: game)
    }

    private init(window: SCWindow) throws {
        self.window = window
        filter = SCContentFilter(desktopIndependentWindow: window)
        let rect = filter.contentRect
        let scale = min(CGFloat(filter.pointPixelScale), 1920 / max(rect.width, 1))
        guard rect.width > 0, rect.height > 0, scale > 0 else { throw BridgeError("窗口尺寸无效，请重新预览。") }
        let local = rect.offsetBy(dx: -window.frame.minX, dy: -window.frame.minY)
        let windowBounds = CGRect(origin: .zero, size: window.frame.size).insetBy(dx: -1, dy: -1)
        if windowBounds.contains(local) {
            bounds = local
        } else if windowBounds.contains(rect) {
            bounds = rect
        } else {
            throw BridgeError("无法定位游戏区域，请退出全屏后重试。")
        }
        configuration.showsCursor = false
        configuration.ignoreShadowsSingleWindow = true
        configuration.width = Int((scale * rect.width).rounded())
        configuration.height = Int((scale * rect.height).rounded())
    }

    func validate() throws {
        guard let info = CGWindowListCopyWindowInfo(.optionIncludingWindow, windowID) as? [[String: Any]],
            let details = info.first, let owner = window.owningApplication,
            details[kCGWindowOwnerPID as String] as? pid_t == owner.processID,
            details[kCGWindowIsOnscreen as String] as? Bool == true,
            let values = details[kCGWindowBounds as String] as? NSDictionary,
            let rect = CGRect(dictionaryRepresentation: values),
            abs(rect.width - window.frame.width) < 1, abs(rect.height - window.frame.height) < 1
        else {
            throw BridgeError("游戏窗口已隐藏、关闭或改变大小。请恢复窗口并重新预览。")
        }
    }

    func capture() async throws -> CGImage {
        try validate()
        let image = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: configuration)
        try validate()
        guard abs(image.width - configuration.width) <= 1, abs(image.height - configuration.height) <= 1 else {
            throw BridgeError("截图尺寸已改变，请重新预览。")
        }
        return image
    }
}

@MainActor protocol BridgeTarget: AnyObject {
    var rectangles: (window: CGRect, content: CGRect) { get }
    func screenshot() async throws -> Frame
    func press(horizontal: Int, vertical: Int) throws
    func move(horizontal: Int, vertical: Int) throws
    func release() throws
}

@MainActor final class GameTarget: BridgeTarget {
    private let window: GameWindow
    private let viewport: Viewport
    private let input: OpaquePointer

    init(window: GameWindow, viewport: Viewport) throws {
        try window.validate()
        guard AXIsProcessTrusted(), let input = gameInputCreate(window.windowID) else {
            throw BridgeError("无法启用手势。请在辅助功能中允许方舟直连并重新打开应用。")
        }
        self.input = input
        self.window = window
        self.viewport = viewport
    }

    deinit { gameInputDestroy(input) }

    var rectangles: (window: CGRect, content: CGRect) { (window.windowFrame, viewport.game) }

    func screenshot() async throws -> Frame { try viewport.frame(from: await window.capture()) }

    func press(horizontal: Int, vertical: Int) throws {
        try window.validate()
        let point = viewport.point(horizontal: horizontal, vertical: vertical)
        guard AXIsProcessTrusted(), gameTouchDown(input, point.0, point.1) else {
            throw BridgeError("按下手势失败，请检查辅助功能权限。")
        }
    }

    func move(horizontal: Int, vertical: Int) throws {
        try window.validate()
        let point = viewport.point(horizontal: horizontal, vertical: vertical)
        guard gameTouchMove(input, point.0, point.1) else { throw BridgeError("游戏窗口未能接收拖动手势。") }
    }

    func release() throws {
        guard gameTouchUp(input) else { throw BridgeError("手势释放失败，请重新连接。") }
    }
}
