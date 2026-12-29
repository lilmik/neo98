// SPDX-License-Identifier: GPL-2.0-or-later
import Flutter
import UIKit
import UniformTypeIdentifiers
#if NEO98_DEVICE_TESTING
import Metal
#endif

@main
@objc class AppDelegate: FlutterAppDelegate {
    // The process owns one guest, including across scene reconnections.
    let engine = FlutterEngine(name: "Neo98")
    lazy var host = MobileHost(engine)

    override func application(_ application: UIApplication,
                              didFinishLaunchingWithOptions options: [UIApplication.LaunchOptionsKey: Any]? = nil) -> Bool {
        #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
        DispatchQueue.global(qos: .utility).async { WindowsWorker.discardPreviousTestCopies() }
        #endif
        // Existing SwiftUI installs may reconnect a saved scene whose previous
        // delegate is no longer in this binary. Don't discard their data.
        NotificationCenter.default.addObserver(self, selector: #selector(sceneChanged(_:)),
            name: UIScene.didActivateNotification, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(sceneChanged(_:)),
            name: UIScene.willDeactivateNotification, object: nil)
        return super.application(application, didFinishLaunchingWithOptions: options)
    }

    @objc private func sceneChanged(_ notice: Notification) {
        guard let scene = notice.object as? UIWindowScene, scene.session.role == .windowApplication else { return }
        let active = notice.name == UIScene.didActivateNotification
        if active && window?.windowScene !== scene { attach(scene) }
        if window?.windowScene === scene { host.setForeground(active) }
    }

    func attach(_ scene: UIWindowScene) {
        let window = GuestWindow(windowScene: scene)
        self.window = window
        host.connect(window)
        window.makeKeyAndVisible()
        #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
        if ProcessInfo.processInfo.arguments.contains("--test-mark") {
            scene.requestGeometryUpdate(.iOS(interfaceOrientations: .landscapeLeft))
        }
        #endif
    }

    override func application(_ application: UIApplication, configurationForConnecting session: UISceneSession,
                              options: UIScene.ConnectionOptions) -> UISceneConfiguration {
        let configuration = UISceneConfiguration(name: "Neo98", sessionRole: session.role)
        configuration.delegateClass = SceneDelegate.self
        return configuration
    }
}

final class SceneDelegate: UIResponder, UIWindowSceneDelegate {
    func scene(_ scene: UIScene, willConnectTo session: UISceneSession,
               options connectionOptions: UIScene.ConnectionOptions) {
        guard let scene = scene as? UIWindowScene,
              let delegate = UIApplication.shared.delegate as? AppDelegate else { return }
        delegate.attach(scene)
    }
}

/// Thin iOS host. All app screens, gesture recognition, program choices and
/// keyboard controls live in mobile/lib. Pixel buffers stay outside Dart.
@MainActor
final class MobileHost: NSObject, UIDocumentPickerDelegate {
    private let engine: FlutterEngine
    private let channel: FlutterMethodChannel
    private weak var window: GuestWindow?
    private var textureID: Int64 = -1
    private var active: Machine?
    private var worker: WindowsWorker?
    #if DEBUG && targetEnvironment(simulator)
    private lazy var simulatorWindow = SimulatorWindow(channel: channel)
    private func syncSimulatorWindow() {
        simulatorWindow?.window = window
        simulatorWindow?.active = foreground && !paused && ready && worker != nil
    }
    #endif
    private var bootID = UUID()
    private var job: Task<Machine, Error>?
    private var pendingPicker: FlutterResult?
    private var paused = false
    private var foreground = true
    private var ready = false
    private var stopped: String?
    private var frameSize = CGSize.zero
    private var frameDescription: String?
    private var halfWidth = false
    private var volume: [String: Any] = [:]
    private var programs: [String: String] = [:]
    private var startupProgram = ""

    #if NEO98_DEVICE_TESTING
    private let testRun = ProcessInfo.processInfo.environment["NEO98_TEST_RUN"].flatMap { value in
        UUID(uuidString: value) == nil ? nil : value
    }
    private var lastDisplayPath = "pending"
    private var demoStart: TimeInterval?
    private var demoFrames = [TimeInterval]()

    private func finishDemoTiming() {
        guard let run = testRun, demoStart != nil else { return }
        // Write once, outside the render loop. Times record texture handoff
        // to Flutter. The display compositor may still drop or repeat frames.
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(run + "-demo-frames.json")
        let timing: [String: Any] = [
            "run": run, "seconds": demoFrames,
            "uncapped": ProcessInfo.processInfo.environment["NEO98_UNCAPPED"] != nil
        ]
        try? JSONSerialization.data(withJSONObject: timing).write(to: url, options: .atomic)
        demoStart = nil
        demoFrames.removeAll()
    }

    // A development-signed, opt-in build can report state to devicectl.
    // Never record document text, paths on the device or the display contents.
    private func report(_ phase: String) {
        guard let run = testRun else { return }
        let panel = window?.windowScene?.screen.nativeBounds.size ?? .zero
        let fields: [String: Any] = [
            "run": run, "phase": phase, "id": active?.id.uuidString ?? "",
            "testCopy": ProcessInfo.processInfo.arguments.contains("--test-copy"),
            "programs": programs.keys.sorted(), "ready": ready, "systems": Machine.installed().count,
            "displayPath": lastDisplayPath,
            "linearAlignment": MTLCreateSystemDefaultDevice()?.minimumLinearTextureAlignment(for: .bgra8Unorm) ?? 0,
            "panel": [Int(max(panel.width, panel.height)), Int(min(panel.width, panel.height))],
            "frame": [Int(frameSize.width), Int(frameSize.height)]
        ]
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("Neo98Device.json")
        try? JSONSerialization.data(withJSONObject: fields).write(to: url, options: .atomic)
    }

    private func testFrame(after delay: TimeInterval) {
        guard let run = testRun else { return }
        let generation = bootID
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(run + ".png")
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
            guard let self, self.bootID == generation, self.foreground, let worker = self.worker else { return }
            if self.startupProgram == "elemarts" && self.frameDescription?.hasPrefix("#32770|") != true { return }
            try? worker.texture.saveTestFrame(to: url)
        }
    }
    #endif

    init(_ engine: FlutterEngine) {
        self.engine = engine
        engine.run()
        channel = FlutterMethodChannel(name: "org.neo98/mobile", binaryMessenger: engine.binaryMessenger)
        super.init()
        channel.setMethodCallHandler { [weak self] call, result in
            self?.handle(call, result)
        }
    }
    func connect(_ window: GuestWindow) {
        self.window?.capture(false)
        self.window?.worker = nil
        self.window = window
        if engine.viewController != nil { engine.viewController = nil }
        window.rootViewController = GuestViewController(engine: engine, nibName: nil, bundle: nil)
        window.worker = worker
        window.captureChanged = { [weak self] enabled, locked in
            #if DEBUG || NEO98_DEVICE_TESTING
            // Record mode changes only. Never log key codes, text or coordinates.
            NSLog("Neo98 input capture=%d pointerLocked=%d", enabled ? 1 : 0, locked ? 1 : 0)
            #endif
            self?.channel.invokeMethod("capture", arguments: ["enabled": enabled, "locked": locked])
        }
        window.openStartMenu = { [weak self] in
            guard let self, self.foreground, self.ready, !self.paused else { return }
            self.channel.invokeMethod("openStartMenu", arguments: nil)
        }
        window.observeDevices()
        #if NEO98_DEVICE_TESTING
        report("connected")
        #endif
    }

    private func fail(_ message: String, _ result: FlutterResult) {
        result(FlutterError(code: "neo98", message: message, details: nil))
    }

    private func state() -> [String: Any] {
        let size = window?.windowScene?.screen.nativeBounds.size ?? CGSize(width: 800, height: 600)
        var info: [String: Any] = [
            "machines": Machine.installed().map { item -> [String: Any] in
                var title = item.title
                #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
                if ProcessInfo.processInfo.arguments.contains("--test-copy") { title += "（测试副本）" }
                #endif
                return ["id": item.id.uuidString, "title": title, "language": item.language, "bytes": item.bytes,
                 "elementalArts": item.hasElementalArts]
            },
            "panel": [Int(max(size.width, size.height)), Int(min(size.width, size.height))],
            "resolution": UserDefaults.standard.string(forKey: "display") ?? "",
            "active": active?.id.uuidString ?? "", "programs": Array(programs.keys), "startupProgram": startupProgram,
            "texture": textureID, "width": Int(frameSize.width), "height": Int(frameSize.height),
            "ready": ready, "paused": paused, "stopped": stopped ?? "", "window": frameDescription ?? "",
            "halfWidth": halfWidth, "supportsPointerLock": GuestWindow.supportsPointerLock,
            "volume": volume
        ]
        #if targetEnvironment(simulator)
        // Device Hub can present a Mac click as a direct finger contact.
        // This is independent of whether the host allows pointer locking.
        info["touchAsMouse"] = true
        #if DEBUG
        info["simulatorCalibration"] = simulatorWindow != nil
        #endif
        #endif
        #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
        info["test"] = ProcessInfo.processInfo.arguments.filter { $0.hasPrefix("--test-") }
        #endif
        return info
    }

    private func handle(_ call: FlutterMethodCall, _ result: @escaping FlutterResult) {
        let args = call.arguments as? [String: Any] ?? [:]
        switch call.method {
        case "state": result(state())
        case "resolution":
            if let name = call.arguments as? String, worker == nil {
                UserDefaults.standard.set(name, forKey: "display")
            }
            result(nil)
        case "import":
            guard pendingPicker == nil, job == nil, let controller = window?.rootViewController,
                  controller.presentedViewController == nil else { fail("当前无法选择系统包。", result); return }
            #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
            if ProcessInfo.processInfo.arguments.contains("--test-import") {
                #if targetEnvironment(simulator)
                // simulator.py stages packages in Documents, including
                // builds exercising the physical-device diagnostic hooks.
                let url = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
                #else
                let url = FileManager.default.temporaryDirectory
                #endif
                #if NEO98_DEVICE_TESTING
                report("importing")
                #endif
                let game = ProcessInfo.processInfo.arguments.contains("--test-elemarts")
                restore(url.appendingPathComponent(game ? "魔法少年.zip" : "Win98SE-zh-CN.zip"), result)
                return
            }
            #endif
            pendingPicker = result
            let picker = UIDocumentPickerViewController(forOpeningContentTypes: [.zip], asCopy: false)
            picker.delegate = self
            controller.present(picker, animated: true)
        case "cancelImport": job?.cancel(); result(nil)
        case "remove":
            guard let item = machine(call.arguments), item != active else { fail("无法移除当前系统。", result); return }
            do {
                try FileManager.default.removeItem(at: item.folder)
                result(state())
            } catch { fail(error.localizedDescription, result) }
        case "start":
            guard let item = machine(args["id"]), job == nil, active == nil || active == item,
                  let width = args["width"] as? Int, let height = args["height"] as? Int,
                  (640...4096).contains(width), (480...4096).contains(height) else {
                fail("切换系统前请先保存工作并重新打开 Neo98。", result)
                return
            }
            if worker == nil {
                let launch = args["program"] as? String ?? ""
                guard launch.isEmpty || (launch == "elemarts" && item.hasElementalArts) else {
                    fail("这套系统中没有找到游戏或游戏数据。", result)
                    return
                }
                startupProgram = launch
                programs = (args["programs"] as? [String: String] ?? [:]).filter { _, relative in
                    !relative.hasPrefix("/") && !relative.contains("\\") && !relative.contains(":") &&
                    !relative.split(separator: "/").contains("..") &&
                    FileManager.default.fileExists(atPath: item.drive.appendingPathComponent(relative).path)
                }
                if !item.hasElementalArts { programs.removeValue(forKey: "elemarts") }
                active = item
                stopped = nil
                ready = false
                frameSize = .zero
                frameDescription = nil
                halfWidth = false
                volume = [:]
                #if NEO98_DEVICE_TESTING
                lastDisplayPath = "pending"
                #endif
                let generation = UUID()
                bootID = generation
                let machine = WindowsWorker { [weak self] event in
                    guard let self, self.bootID == generation else { return }
                    self.receive(event)
                }
                worker = machine
                window?.worker = machine
                textureID = engine.textureRegistry.register(machine.texture)
                var path = launch == "elemarts" ? "C:\\Elemarts\\FT.exe" : "C:\\WINDOWS\\EXPLORER.EXE"
                #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
                if ProcessInfo.processInfo.arguments.contains("--test-mark") {
                    path = "C:\\Program Files\\MadOnion.com\\3DMark2000\\3DMark2000.exe"
                    #if NEO98_DEVICE_TESTING
                    UIApplication.shared.isIdleTimerDisabled = true
                    #endif
                }
                #if NEO98_DEVICE_TESTING
                if ProcessInfo.processInfo.arguments.contains("--test-demo"),
                   ProcessInfo.processInfo.arguments.contains("--test-copy"),
                   !ProcessInfo.processInfo.arguments.contains("--test-mark"),
                   programs["demo3d"] != nil {
                    path = "C:\\N98TEST\\DEMO3D.EXE"
                    // The worker stops the isolated demo after 35 seconds.
                    // Restore the idle timer on every terminal event below.
                    if testRun != nil {
                        demoStart = ProcessInfo.processInfo.systemUptime
                        UIApplication.shared.isIdleTimerDisabled = true
                    }
                }
                #endif
                #endif
                machine.start(item, program: path, screen: CGSize(width: width, height: height))
            }
            paused = false
            worker?.setPaused(!foreground)
            #if DEBUG && targetEnvironment(simulator)
            syncSimulatorWindow()
            #endif
            result(state())
        case "resize":
            if let size = call.arguments as? [Int], size.count == 2,
               (640...4096).contains(size[0]), (480...4096).contains(size[1]) {
                worker?.send(.resize(Int32(size[0]), Int32(size[1])))
            }
            result(nil)
        case "pause":
            paused = (call.arguments as? Bool) ?? true
            if paused { window?.capture(false) }
            worker?.setPaused(paused || !foreground)
            #if DEBUG && targetEnvironment(simulator)
            syncSimulatorWindow()
            #endif
            result(nil)
        case "capture":
            window?.capture(call.arguments as? Bool == true && foreground && ready && !paused)
            result(["enabled": window?.capturing == true, "locked": window?.locked == true])
        case "releaseInput":
            worker?.releaseInput()
            result(nil)
        case "hardware":
            if window?.capturing != true, let v = call.arguments as? [Int], v.count == 2,
               (4...255).contains(v[0]), (0...1).contains(v[1]) {
                worker?.send(.hardware(UInt32(v[0]), v[1] != 0))
            }
            result(nil)
        case "scroll":
            if window?.locked != true, let v = call.arguments as? [Int], v.count == 2 {
                worker?.send(.scroll(Int32(clamping: v[0]), Int32(clamping: v[1])))
            }
            result(nil)
        case "program":
            if let id = call.arguments as? String, let path = programs[id] {
                worker?.send(.launch("C:\\" + path.replacingOccurrences(of: "/", with: "\\")))
            }
            result(nil)
        #if DEBUG && targetEnvironment(simulator)
        case "simulatorCalibration":
            if let point = call.arguments as? [Double], point.count == 2 {
                simulatorWindow?.calibrate(x: point[0], y: point[1])
            }
            result(nil)
        #endif
        case "pointer":
            if let v = call.arguments as? [Int], v.count == 3, (0...7).contains(v[2]) {
                worker?.send(.pointer(Int32(clamping: v[0]), Int32(clamping: v[1]), UInt32(v[2])))
            }
            result(nil)
        case "trackpad":
            if let v = call.arguments as? [Int], v.count == 3, (0...3).contains(v[2]) {
                worker?.send(.trackpad(Int32(clamping: v[0]), Int32(clamping: v[1]), UInt32(v[2])))
            }
            result(nil)
        case "key":
            if let v = call.arguments as? [Int], v.count == 2, (1...255).contains(v[0]) {
                if startupProgram == "elemarts" && v[1] == 0 && [13, 27, 37, 38, 39, 40].contains(v[0]) {
                    worker?.send(.gameKey(UInt32(v[0])))
                } else {
                    worker?.send(.key(UInt32(v[0]), UInt32(v[1] & 15)))
                }
            }
            result(nil)
        case "text":
            if let text = call.arguments as? String { worker?.send(.text(text)) }
            result(nil)
        default: result(FlutterMethodNotImplemented)
        }
    }

    private func machine(_ id: Any?) -> Machine? {
        guard let key = id as? String else { return nil }
        return Machine.installed().first { $0.id.uuidString == key }
    }

    func setForeground(_ active: Bool) {
        foreground = active
        if !active { window?.capture(false) }
        worker?.setPaused(!active || paused)
        #if DEBUG && targetEnvironment(simulator)
        syncSimulatorWindow()
        #endif
    }

    private func receive(_ event: WindowsWorker.Event) {
        switch event {
        case .volume(let level, let muted):
            volume = ["level": Int(level), "muted": muted]
            channel.invokeMethod("volume", arguments: volume)
        #if NEO98_DEVICE_TESTING
        case .completedBenchmark:
            UIApplication.shared.isIdleTimerDisabled = false
            report("benchmark-ended")
            testFrame(after: 0.4)
        #endif
        case .frame(let size, let description, let hint):
            engine.textureRegistry.textureFrameAvailable(textureID)
            #if NEO98_DEVICE_TESTING
            if let start = demoStart, ready, size == CGSize(width: 1024, height: 768), demoFrames.count < 8192 {
                demoFrames.append(ProcessInfo.processInfo.systemUptime - start)
            }
            #endif
            let changed = size != frameSize || description != frameDescription || hint != halfWidth
            if changed {
                frameSize = size
                frameDescription = description
                halfWidth = hint
                channel.invokeMethod("frame", arguments: ["width": Int(size.width), "height": Int(size.height),
                                                         "window": description ?? "", "halfWidth": hint] as [String: Any])
            }
            #if NEO98_DEVICE_TESTING
            // A game can switch from a CPU loading screen to a GPU-backed
            // surface without changing the window title or the resolution.
            if testRun != nil, let path = worker?.texture.lastDisplayPath,
               changed || path != lastDisplayPath {
                lastDisplayPath = path
                report("frame")
            }
            #endif
        case .shell:
            ready = true
            #if DEBUG && targetEnvironment(simulator)
            syncSimulatorWindow()
            #endif
            #if NEO98_DEVICE_TESTING
            report("ready")
            if ProcessInfo.processInfo.arguments.contains("--test-programs") {
                Task { await self.checkPrograms() }
            } else if !ProcessInfo.processInfo.arguments.contains("--test-mark") {
                testFrame(after: 3.0)
            }
            #endif
            channel.invokeMethod("ready", arguments: nil)
        case .stopped, .reboot:
            window?.capture(false)
            window?.worker = nil
            // Ignore a last asynchronous Metal completion from the old boot.
            bootID = UUID()
            let restart: Bool
            if case .stopped(let reason) = event {
                stopped = reason
                restart = false
            } else {
                stopped = "正在重新启动 Windows"
                restart = true
            }
            if textureID >= 0 { engine.textureRegistry.unregisterTexture(textureID) }
            textureID = -1
            worker = nil
            ready = false
            #if DEBUG && targetEnvironment(simulator)
            syncSimulatorWindow()
            #endif
            paused = false
            #if NEO98_DEVICE_TESTING
            UIApplication.shared.isIdleTimerDisabled = false
            finishDemoTiming()
            report("stopped")
            #endif
            channel.invokeMethod(restart ? "reboot" : "stopped", arguments: stopped)
        }
    }

    func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
        pendingPicker?(nil)
        pendingPicker = nil
    }
    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        guard let result = pendingPicker else { return }
        pendingPicker = nil
        if let url = urls.first { restore(url, result) } else { result(nil) }
    }
    private func restore(_ url: URL, _ result: @escaping FlutterResult) {
        channel.invokeMethod("progress", arguments: 0.0)
        let task = Task.detached(priority: .userInitiated) { [weak self] in
            try PackageImporter.restore(url) { [weak self] percent in
                DispatchQueue.main.async { [weak self] in
                    guard let self, self.job != nil else { return }
                    self.channel.invokeMethod("progress", arguments: percent)
                }
            }
        }
        job = task
        Task {
            defer { job = nil }
            do {
                let _ = try await task.value
                #if NEO98_DEVICE_TESTING
                report("imported")
                #endif
                result(state())
            } catch is CancellationError { result(nil) }
            catch {
                #if NEO98_DEVICE_TESTING
                report("import-failed")
                #endif
                fail(error.localizedDescription, result)
            }
        }
    }
}

#if NEO98_DEVICE_TESTING
// A fixed offline exercise for a development-signed test drive. It uses the
// worker input queue and saves only Windows textures. No system screenshots,
// test runner app, external commands or changes to the user's documents.
private extension MobileHost {
    enum CheckError: Error { case interrupted, window, program }

    func checkPrograms() async {
        let process = ProcessInfo.processInfo
        guard let run = testRun, process.arguments.contains("--test-copy"),
              process.arguments.contains("--test-inspect"), process.arguments.contains("--test-classic"),
              !process.arguments.contains("--test-mark"), let worker, Machine.installed().count == 1 else { return }
        let root = FileManager.default.temporaryDirectory
        UIApplication.shared.isIdleTimerDisabled = true
        defer { UIApplication.shared.isIdleTimerDisabled = false }
        var step = "desktop"
        var completed = [String]()
        func record(_ status: String) {
            let info: [String: Any] = ["status": status, "step": step, "completed": completed]
            try? JSONSerialization.data(withJSONObject: info).write(
                to: root.appendingPathComponent(run + "-checks.json"), options: .atomic)
        }
        func delay(_ ms: UInt64) async throws {
            try await Task.sleep(nanoseconds: ms * 1_000_000)
            guard self.worker === worker, foreground, !paused, stopped == nil else { throw CheckError.interrupted }
        }
        func expect(_ klass: String, _ text: String? = nil) async throws {
            for _ in 0..<150 {
                try await delay(100)
                if let value = frameDescription, value.hasPrefix(klass + "|"),
                   text.map({ value.hasSuffix("|" + $0) }) ?? true { return }
            }
            throw CheckError.window
        }
        func open(_ id: String, _ klass: String, _ text: String? = nil) async throws {
            step = id
            record("running")
            guard let file = programs[id] else { throw CheckError.program }
            worker.send(.launch("C:\\" + file.replacingOccurrences(of: "/", with: "\\")))
            try await expect(klass, text)
            try await delay(550)
            try await expect(klass, text)
        }
        func capture() async throws {
            try await delay(350)
            try worker.texture.saveTestFrame(to: root.appendingPathComponent(run + "-" + step + ".png"))
            completed.append(step)
        }
        do {
            record("running")
            try await expect("Progman")
            try await open("dos", "tty", "DOS")
            step = "version"
            worker.send(.text("ver"))
            worker.send(.key(13, 0))
            try await delay(400)
            try await expect("tty", "DOS")
            try await capture()
            step = "dos"
            for command in ["dir /a c:\\command.com", "dir c:\\windows\\calc.exe", "echo neo98-ipad"] {
                worker.send(.text(command))
                worker.send(.key(13, 0))
                try await delay(350)
            }
            try await expect("tty", "DOS")
            try await capture()
            step = "memory"
            worker.send(.text("mem"))
            worker.send(.key(13, 0))
            try await delay(500)
            try await expect("tty", "DOS")
            try await capture()
            worker.send(.text("exit"))
            worker.send(.key(13, 0))
            try await expect("Progman")
            try await open("calc", "SciCalc", "0.")
            let fields = (frameDescription ?? "").components(separatedBy: "|")
            guard fields.count == 4, let x = Int32(fields[1]), let y = Int32(fields[2]) else { throw CheckError.window }
            // 37 + 5 on the standard Win98 SE calculator.
            for (dx, dy) in [(153, 183), (75, 123), (192, 213), (114, 153), (231, 213)] {
                worker.send(.pointer(x + Int32(dx), y + Int32(dy), 1))
                try await delay(100)
                worker.send(.pointer(x + Int32(dx), y + Int32(dy), 0))
                try await delay(100)
            }
            try await expect("SciCalc", "42.")
            try await capture()
            try await open("notepad", "Notepad", "")
            worker.send(.text("Neo98 简体中文"))
            try await expect("Notepad", "Neo98 简体中文")
            try await capture()
            try await open("wordpad", "WordPadClass")
            worker.send(.text("Neo98 on iPad"))
            worker.send(.key(13, 0))
            worker.send(.text("写字板输入测试"))
            try await delay(550)
            try await expect("WordPadClass")
            try await capture()
            try await open("paint", "MSPaintApp")
            for n: Int32 in 0...20 {
                worker.send(.pointer(154 + 10 * n, 182 + 5 * n, 1))
                try await delay(25)
            }
            worker.send(.pointer(354, 282, 0))
            try await expect("MSPaintApp")
            try await capture()
            record("passed")
        } catch {
            record("failed")
        }
    }
}
#endif
