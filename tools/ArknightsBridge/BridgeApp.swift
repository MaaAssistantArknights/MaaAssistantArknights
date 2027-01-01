import ApplicationServices
import SwiftUI

@MainActor final class BridgeModel: ObservableObject {
    @Published var captureAllowed = false
    @Published var gesturesAllowed = false
    @Published var gameURL: URL?
    @Published var gameRunning = false
    @Published var preparing = false
    @Published var listening = false
    @Published var status = "请先打开游戏，再获取预览。"
    @Published var problem = false
    @Published var preview: CGImage?
    @Published var crop = Crop()
    @Published var frames = 0
    @Published var gameSize: CGSize = .zero
    private var initialImage: CGImage?
    private var gameWindow: GameWindow?
    private var server: BridgeServer?

    var isWide: Bool {
        gameSize.height > 0 && abs(gameSize.width / gameSize.height - 16 / 9) < 0.035
    }

    func refresh() {
        captureAllowed = CGPreflightScreenCaptureAccess()
        gesturesAllowed = AXIsProcessTrusted()
        gameRunning = !GameWindow.runningGames.isEmpty
        gameURL = NSWorkspace.shared.urlsForApplications(withBundleIdentifier: GameWindow.bundleID)
            .first { !$0.path.contains("io.playcover.PlayCover") }
        if listening && (!captureAllowed || !gesturesAllowed || !gameRunning) {
            stop()
            report("请检查游戏运行状态和两项系统权限，再重新预览。")
        }
    }

    func requestPermission(screen: Bool) {
        if screen {
            if !CGRequestScreenCaptureAccess() { openPrivacy("ScreenCapture") }
        } else {
            let options = [kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String: true]
            if !AXIsProcessTrustedWithOptions(options as CFDictionary) { openPrivacy("Accessibility") }
        }
        refresh()
    }

    private func openPrivacy(_ pane: String) {
        if let url = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_\(pane)") {
            NSWorkspace.shared.open(url)
        }
    }

    func openGame() {
        let storeURL = URL(string: "https://apps.apple.com/cn/app/id1454663939?platform=mac")!
        if !NSWorkspace.shared.open(gameURL ?? storeURL) { report("请从访达或 App Store 打开《明日方舟》。") }
    }

    func openMAA() {
        guard let url = NSWorkspace.shared.urlForApplication(withBundleIdentifier: BridgeServer.maaBundleID),
            NSWorkspace.shared.open(url)
        else {
            report("请在应用程序中打开 MAA.app。")
            return
        }
    }

    func loadPreview() async {
        guard !listening && !preparing else { return }
        preparing = true
        defer { preparing = false }
        problem = false
        status = "正在读取游戏窗口…"
        refresh()
        do {
            let next = try await GameWindow.find()
            let image = try await next.capture()
            if gameWindow?.windowID != next.windowID || gameWindow?.bounds != next.bounds {
                crop = Crop.suggested(for: next.bounds.size)
            }
            gameWindow = next
            initialImage = image
            frames = 0
            renderPreview()
        } catch {
            initialImage = nil
            gameWindow = nil
            preview = nil
            gameSize = .zero
            report(error.localizedDescription)
        }
    }

    func renderPreview() {
        guard !listening, let gameWindow, let initialImage else { return }
        do {
            let viewport = try Viewport(capture: gameWindow.bounds, crop: crop)
            gameSize = viewport.game.size
            preview = try viewport.frame(from: initialImage).preview
            problem = !isWide
            status = isWide ? "确认预览只包含游戏画面后，启动连接。" : "画面偏离 16∶9，识别可能有偏差。请检查裁剪和游戏窗口大小。"
        } catch {
            preview = nil
            report(error.localizedDescription)
        }
    }

    func start() {
        guard let gameWindow, preview != nil, !listening else { return }
        do {
            let viewport = try Viewport(capture: gameWindow.bounds, crop: crop)
            let target = try GameTarget(window: gameWindow, viewport: viewport)
            let service = BridgeServer(target: target)
            service.status = { [weak self] message in self?.status = message }
            service.failed = { [weak self] message in
                self?.stop()
                self?.report(message)
            }
            service.updatePreview = { [weak self] image, count in
                self?.preview = image
                self?.frames = count
            }
            try service.start()
            server = service
            status = "正在启动本机连接…"
            listening = true
            problem = false
            frames = 0
        } catch { report(error.localizedDescription) }
    }

    func stop() {
        server?.stop()
        server = nil
        listening = false
        frames = 0
        initialImage = nil
        preview = nil
        gameSize = .zero
        status = "连接已停止。请重新获取预览后再启动。"
        problem = false
    }

    private func report(_ message: String) {
        problem = true
        status = message
    }
}

struct BridgeView: View {
    @StateObject private var model = BridgeModel()
    @State private var copied = false

    var body: some View {
        VStack(spacing: 0) {
            HStack(alignment: .top, spacing: 26) {
                VStack(alignment: .leading, spacing: 14) {
                    HStack {
                        Text("游戏画面").font(.title3.bold())
                        Spacer()
                        if model.frames > 0 {
                            Text("已传送 \(model.frames) 帧").monospacedDigit().foregroundStyle(.secondary)
                        }
                        Button {
                            Task { await model.loadPreview() }
                        } label: {
                            Label(model.preview == nil ? "获取预览" : "刷新预览", systemImage: "arrow.clockwise")
                        }.disabled(model.preparing || model.listening || !model.captureAllowed)
                    }
                    ZStack {
                        RoundedRectangle(cornerRadius: 11).fill(Color(red: 0.08, green: 0.105, blue: 0.15))
                        if let image = model.preview {
                            Image(decorative: image, scale: 1).resizable().interpolation(.high)
                        } else if model.preparing {
                            ProgressView().controlSize(.large)
                        } else {
                            VStack(spacing: 14) {
                                Image(systemName: "viewfinder").font(.system(size: 40))
                                    .foregroundStyle(.cyan)
                                Text(model.gameRunning ? "已找到国服《明日方舟》" : "等待国服《明日方舟》启动")
                                    .font(.headline)
                                Text(model.captureAllowed ? "进入游戏主界面后，点击 ｢获取预览｣。" : "请先允许录屏，以读取游戏窗口。")
                                    .foregroundStyle(.white.opacity(0.74))
                            }.foregroundStyle(.white)
                        }
                    }.frame(width: 480, height: 270).clipShape(RoundedRectangle(cornerRadius: 11))
                    HStack {
                        Text("裁剪边距（点）").font(.headline)
                        Spacer()
                        if model.preview != nil {
                            Text("\(Int(model.gameSize.width)) × \(Int(model.gameSize.height)) → 1280 × 720")
                                .font(.callout.monospacedDigit()).foregroundStyle(.secondary)
                        }
                    }
                    HStack(spacing: 16) {
                        margin("顶部", value: $model.crop.top, limit: 220)
                        margin("底部", value: $model.crop.bottom, limit: 220)
                        margin("两侧", value: $model.crop.sides, limit: 360)
                        Spacer()
                        Button("清零") { model.crop = Crop() }
                    }.disabled(model.preparing || model.listening || model.gameSize == .zero)
                    Text("如果预览里有标题栏或黑边，请调整对应的边距。")
                        .foregroundStyle(.secondary).font(.callout)
                }.frame(width: 480)
                Divider()
                VStack(alignment: .leading, spacing: 14) {
                    HStack {
                        Text("连接准备").font(.title3.bold()).help("MaaFramework \(String(cString: controllerVersion()))")
                        Spacer()
                        Button {
                            model.refresh()
                        } label: {
                            Image(systemName: "arrow.clockwise")
                        }
                        .help("重新检查系统权限和游戏状态")
                    }
                    readiness("明日方舟", ready: model.gameRunning, button: model.gameURL == nil ? "App Store" : "打开") {
                        model.openGame()
                    }
                    readiness("屏幕录制", ready: model.captureAllowed, button: "去授权") {
                        model.requestPermission(screen: true)
                    }
                    readiness("辅助功能", ready: model.gesturesAllowed, button: "去授权") {
                        model.requestPermission(screen: false)
                    }
                    Divider().padding(.vertical, 2)
                    HStack {
                        Text("MAA 连接设置").font(.title3.bold())
                        Spacer()
                        Button("打开 MAA") { model.openMAA() }
                    }
                    LabeledContent("触控模式") { Text("MacPlayTools").frame(maxWidth: .infinity, alignment: .trailing) }
                    LabeledContent("截图模式") { Text("优化加速模式").frame(maxWidth: .infinity, alignment: .trailing) }
                    VStack(alignment: .leading, spacing: 6) {
                        Text("连接地址")
                        HStack {
                            Text(BridgeServer.address).font(.body.monospaced()).textSelection(.enabled)
                            Spacer()
                            Button(copied ? "已复制" : "复制") {
                                NSPasteboard.general.clearContents()
                                copied = NSPasteboard.general.setString(BridgeServer.address, forType: .string)
                            }
                        }
                    }
                    Text("手动进入游戏，关闭 MAA ｢开始唤醒｣ 中的 ｢自动启动客户端｣。")
                        .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                }.frame(width: 235)
            }.fixedSize(horizontal: false, vertical: true).padding(24)
            Divider()
            HStack(spacing: 10) {
                Image(
                    systemName: model.problem
                        ? "exclamationmark.triangle.fill" : model.listening ? "link" : "info.circle"
                )
                .foregroundStyle(model.problem ? Color.orange : Color.accentColor)
                Text(model.status).lineLimit(3).textSelection(.enabled)
                Spacer()
                if model.listening {
                    Button("停止连接", role: .destructive) { model.stop() }.keyboardShortcut(.cancelAction)
                } else {
                    Button("启动连接") { model.start() }.buttonStyle(.borderedProminent)
                        .disabled(
                            model.preview == nil || !model.captureAllowed || !model.gesturesAllowed || model.preparing)
                }
            }.controlSize(.large).padding(.horizontal, 24).frame(height: 68).background(.bar)
        }
        .frame(width: 816)
        .onAppear { model.refresh() }
        .onChange(of: model.crop) { model.renderPreview() }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
            model.refresh()
        }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.willTerminateNotification)) { _ in
            model.stop()
        }
        .onDisappear { model.stop() }
    }

    private func margin(_ label: String, value: Binding<Int>, limit: Int) -> some View {
        let bounded = Binding(get: { value.wrappedValue }, set: { value.wrappedValue = min(limit, max(0, $0)) })
        return HStack(spacing: 5) {
            Text(label).fixedSize()
            TextField(label, value: bounded, format: .number).frame(width: 43).multilineTextAlignment(.trailing)
            Stepper(label, value: value, in: 0...limit).labelsHidden().fixedSize()
        }
    }

    private func readiness(_ label: String, ready: Bool, button: String, action: @escaping () -> Void) -> some View {
        HStack {
            Image(systemName: ready ? "checkmark.circle.fill" : "circle.dashed")
                .foregroundStyle(ready ? Color.green : Color.secondary)
            Text(label)
            Spacer()
            if ready { Text("就绪").foregroundStyle(.secondary) } else { Button(button, action: action) }
        }.frame(height: 23)
    }
}

@main struct BridgeApp: App {
    var body: some Scene {
        Window("方舟直连 · MAA", id: "bridge") { BridgeView() }
            .windowResizability(.contentSize)
            .defaultPosition(.center)
    }
}
