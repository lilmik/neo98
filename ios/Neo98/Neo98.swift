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
        if #available(iOS 16.0, *), ProcessInfo.processInfo.arguments.contains("--test-mark") {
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
    private let planeFactory = GuestPlaneFactory()
    private var supportsDisplayChoice = false
    private var usePlane = false
    private let host = n98_host_create()!
    private var worker: WindowsWorker?
    #if DEBUG && targetEnvironment(simulator)
    private lazy var simulatorWindow = SimulatorWindow(channel: channel)
    private func syncSimulatorWindow() {
        simulatorWindow?.window = window
        simulatorWindow?.active = n98_host_interactive(host)
    }
    #endif
    private var job: Task<Machine, Error>?
    private var pendingPicker: FlutterResult?
    private var stopped: String?
    private var volume: [String: Any] = [:]
    private var bootID: UInt64 { n98_host_state(host).generation }
    private var activeID: String { String(cString: n98_host_active(host)) }
    private var startupProgram: String { String(cString: n98_host_startup(host)) }
    private var paused: Bool { n98_host_state(host).paused }
    private var foreground: Bool { n98_host_state(host).foreground }
    private var ready: Bool { n98_host_state(host).ready }
    private var frameSize: CGSize {
        let status = n98_host_state(host)
        return CGSize(width: Int(status.width), height: Int(status.height))
    }
    private var frameDescription: String? {
        n98_host_description(host).map { String(cString: $0) }
    }
    private var programs: [String] {
        (0..<n98_host_program_count(host)).compactMap {
            n98_host_program_id(host, $0).map { String(cString: $0) }
        }
    }
    private func programPath(_ id: String) -> String? {
        n98_host_program_path(host, id).map { String(cString: $0) }
    }
    deinit { n98_host_destroy(host) }

    #if NEO98_DEVICE_TESTING
    private var trial: SimulatorTrial?
    private let testRun = ProcessInfo.processInfo.environment["NEO98_TEST_RUN"].flatMap { value in
        UUID(uuidString: value) == nil ? nil : value
    }
    private var lastDisplayPath = "pending"
    private var demoStart: TimeInterval?
    private var demoFrames = [TimeInterval]()
    private var demoDirectFrames = 0
    private var demoSamples = [[String: Any]]()
    private var demoDisplay: TrialDisplay?
    private var demoMonitor: Task<Void, Never>?
    private var demoBatteryMonitoring = false
    private var demoInterruption: String?
    private let demoDim = ProcessInfo.processInfo.arguments.contains("--test-dim")

    private func beginDemoTiming(_ run: String) {
        demoStart = ProcessInfo.processInfo.systemUptime
        demoDisplay = TrialDisplay(run: run)
        demoBatteryMonitoring = UIDevice.current.isBatteryMonitoringEnabled
        UIDevice.current.isBatteryMonitoringEnabled = true
        sampleDemo()
        demoMonitor = Task { [weak self] in
            while !Task.isCancelled {
                do { try await Task.sleep(nanoseconds: 1_000_000_000) } catch { break }
                guard let self, self.demoStart != nil else { break }
                self.sampleDemo()
            }
        }
    }

    private func interruptDemo(_ reason: String) {
        guard demoStart != nil, demoInterruption == nil else { return }
        demoInterruption = reason
        demoDisplay?.restore()
        worker?.requestDemoStop()
    }

    private func sampleDemo(checkSafety: Bool = true) {
        guard let start = demoStart else { return }
        let info = ProcessInfo.processInfo, device = UIDevice.current
        if checkSafety && demoInterruption == nil && foreground { demoDisplay?.activate(dim: demoDim) }
        demoSamples.append([
            "at_ms": (info.systemUptime - start) * 1000,
            "thermal": info.thermalState.rawValue, "battery": device.batteryLevel,
            "power": device.batteryState.rawValue, "brightness": UIScreen.main.brightness,
            "cpu_ms": Double(clock()) * 1000 / Double(CLOCKS_PER_SEC)
        ])
        if checkSafety {
            if !foreground || UIApplication.shared.applicationState == .background {
                interruptDemo("background")
            } else if info.thermalState.rawValue >= ProcessInfo.ThermalState.serious.rawValue {
                interruptDemo("thermal")
            } else if device.batteryState == .unplugged && device.batteryLevel >= 0 && device.batteryLevel < 0.15 {
                interruptDemo("battery")
            }
        }
    }

    private func finishDemoTiming(_ event: WindowsWorker.Event) {
        guard let run = testRun, demoStart != nil else { return }
        // Write once, outside the render loop. Times record texture handoff
        // to the host. The display compositor may still drop or repeat frames.
        sampleDemo(checkSafety: false)
        demoDisplay?.restore()
        demoMonitor?.cancel()
        UIDevice.current.isBatteryMonitoringEnabled = demoBatteryMonitoring
        var status = "failed"
        if case .stopped(let reason) = event, reason == "Direct3D 测试已完成" { status = "ok" }
        if demoInterruption != nil { status = "interrupted" }
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(run + "-demo-frames.json")
        let timing: [String: Any] = [
            "run": run, "seconds": demoFrames, "samples": demoSamples,
            "status": status, "interruption": demoInterruption ?? "",
            "direct_frames": demoDirectFrames, "pool_misses": worker?.texture.poolMissCount ?? 0,
            "uncapped": ProcessInfo.processInfo.environment["NEO98_UNCAPPED"] != nil
        ]
        try? JSONSerialization.data(withJSONObject: timing).write(to: url, options: .atomic)
        demoStart = nil
        demoFrames.removeAll()
        demoSamples.removeAll()
        demoDirectFrames = 0
        demoDisplay = nil
        demoMonitor = nil
        demoInterruption = nil
    }

    // A development-signed, opt-in build can report state to devicectl.
    // Never record document text, paths on the device or the display contents.
    private func report(_ phase: String) {
        guard let run = testRun else { return }
        let panel = window?.windowScene?.screen.nativeBounds.size ?? .zero
        let fields: [String: Any] = [
            "run": run, "phase": phase, "id": activeID,
            "testCopy": ProcessInfo.processInfo.arguments.contains("--test-copy"),
            "programs": programs.sorted(), "ready": ready, "systems": Machine.installed().count,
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
        if let registrar = engine.registrar(forPlugin: "Neo98Screen") {
            registrar.register(planeFactory, withId: "org.neo98/screen")
            // The video compositor may smooth an enlarged frame even with
            // nearest CALayer filters. Keep pixel art on the unfiltered
            // Flutter texture by default. Both paths share the same buffer.
            supportsDisplayChoice = true
            usePlane = UserDefaults.standard.bool(forKey: "directVideoPlane")
            #if NEO98_DEVICE_TESTING || (DEBUG && targetEnvironment(simulator))
            let process = ProcessInfo.processInfo
            if process.arguments.contains("--test-inspect") || process.environment["NEO98_TEST_RUN"] != nil {
                // Keep the previous paired QA runs reproducible independently
                // of the device's saved display preference.
                usePlane = process.environment["NEO98_FLUTTER_TEXTURE"] != "1"
            } else if process.environment["NEO98_FLUTTER_TEXTURE"] == "1" {
                usePlane = false
            }
            #endif
            planeFactory.fallback = { [weak self] in
                guard let self, self.usePlane else { return }
                self.usePlane = false
                self.channel.invokeMethod("textureFallback", arguments: nil)
                if self.textureID >= 0 { self.engine.textureRegistry.textureFrameAvailable(self.textureID) }
            }
        }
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
            guard let self, n98_host_interactive(self.host) else { return }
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

    // Flutter auto-starts the first item. A stale or ambiguous test target
    // must leave the library empty for that run, never boot a different drive.
    private var launchMachines: [Machine] {
        let installed = Machine.installed()
        #if NEO98_DEVICE_TESTING
        let args = ProcessInfo.processInfo.arguments
        let prefix = "--test-machine="
        let selectors = args.filter { $0 == "--test-machine" || $0.hasPrefix(prefix) }
        if SimulatorTrial.requested {
            guard testRun != nil, args.contains("--test-copy"), args.contains("--test-inspect"),
                  !selectors.isEmpty || installed.count == 1 else { return [] }
        }
        if !selectors.isEmpty {
            guard selectors.count == 1,
                  let id = UUID(uuidString: String(selectors[0].dropFirst(prefix.count))) else { return [] }
            return installed.filter { $0.id == id }
        }
        #endif
        return installed
    }

    private var compatibility: Int {
        (UserDefaults.standard.object(forKey: "compatibility") as? Int ?? 7) & 7
    }

    private func state() -> [String: Any] {
        let size = window?.windowScene?.screen.nativeBounds.size ?? CGSize(width: 800, height: 600)
        var info: [String: Any] = [
            "machines": launchMachines.map { item -> [String: Any] in
                var title = item.title
                #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
                if ProcessInfo.processInfo.arguments.contains("--test-copy") { title += "（测试副本）" }
                #endif
                return ["id": item.id.uuidString, "title": title, "language": item.language, "bytes": item.bytes,
                 "elementalArts": item.hasElementalArts]
            },
            "panel": [Int(max(size.width, size.height)), Int(min(size.width, size.height))],
            "resolution": UserDefaults.standard.string(forKey: "display") ?? "",
            "compatibility": compatibility,
            "active": activeID, "programs": programs, "startupProgram": startupProgram,
            "texture": textureID, "width": Int(frameSize.width), "height": Int(frameSize.height),
            "screenPlane": usePlane, "supportsDisplayChoice": supportsDisplayChoice,
            "ready": ready, "paused": paused, "stopped": stopped ?? "", "window": frameDescription ?? "",
            "halfWidth": n98_host_state(host).half_width, "supportsPointerLock": GuestWindow.supportsPointerLock,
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
        case "compatibility":
            if worker == nil, let flags = call.arguments as? Int, (0...7).contains(flags) {
                UserDefaults.standard.set(flags, forKey: "compatibility")
            }
            result(state())
        case "screenPlane":
            guard supportsDisplayChoice, let next = call.arguments as? Bool else {
                result(usePlane)
                return
            }
            // Selection is made in the library. Keep the Windows session
            // and registered texture alive when returning to the desktop.
            usePlane = next
            UserDefaults.standard.set(next, forKey: "directVideoPlane")
            if next {
                planeFactory.texture = worker?.texture
            } else {
                planeFactory.texture = nil
                planeFactory.plane = nil
                if textureID >= 0 { engine.textureRegistry.textureFrameAvailable(textureID) }
            }
            result(usePlane)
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
                // A run-specific folder keeps separate test packages from
                // colliding with a previously staged Win98SE-zh-CN.zip.
                if let name = ProcessInfo.processInfo.environment["NEO98_TEST_PACKAGE"] {
                    guard let run = testRun, !name.hasPrefix("."), name.hasSuffix(".zip"),
                          !name.contains("/"), !name.contains("\\") else {
                        fail("测试包文件名无效", result)
                        return
                    }
                    report("importing")
                    let package = url.appendingPathComponent(run, isDirectory: true)
                        .appendingPathComponent(name)
                    let previous = UIApplication.shared.isIdleTimerDisabled
                    UIApplication.shared.isIdleTimerDisabled = true
                    restore(package) { value in
                        UIApplication.shared.isIdleTimerDisabled = previous
                        if value is [String: Any], url == FileManager.default.temporaryDirectory {
                            try? FileManager.default.removeItem(at: package)
                        }
                        result(value)
                    }
                    return
                }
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
            guard let item = machine(call.arguments), item.id.uuidString != activeID else { fail("无法移除当前系统。", result); return }
            do {
                try FileManager.default.removeItem(at: item.folder)
                result(state())
            } catch { fail(error.localizedDescription, result) }
        case "start":
            guard let item = machine(args["id"]), job == nil,
                  let width = args["width"] as? Int, let height = args["height"] as? Int else {
                fail("切换系统前请先保存工作并重新打开 Neo98。", result)
                return
            }
            let launch = args["program"] as? String ?? ""
            let action = n98_host_start(host, item.id.uuidString, item.drive.path, width, height, launch)
            if action == N98BootInvalid {
                fail("切换系统前请先保存工作并重新打开 Neo98。", result)
                return
            }
            if action == N98BootMissingProgram {
                fail("这套系统中没有找到游戏或游戏数据。", result)
                return
            }
            if action == N98BootNew {
                for (id, path) in args["programs"] as? [String: String] ?? [:] {
                    _ = n98_host_add_program(host, id, path)
                }
                stopped = nil
                volume = [:]
                #if NEO98_DEVICE_TESTING
                lastDisplayPath = "pending"
                #endif
                let generation = bootID
                let machine = WindowsWorker { [weak self] event in
                    guard let self, self.bootID == generation else { return }
                    self.receive(event)
                }
                worker = machine
                window?.worker = machine
                textureID = engine.textureRegistry.register(machine.texture)
                planeFactory.texture = usePlane ? machine.texture : nil
                var path = String(cString: n98_host_boot_path(host))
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
                   programPath("demo3d") != nil {
                    path = "C:\\N98TEST\\DEMO3D.EXE"
                    // The worker stops the isolated demo after 35 seconds.
                    if let run = testRun { beginDemoTiming(run) }
                }
                #endif
                #endif
                n98_set_compatibility(UInt32(compatibility))
                machine.start(item, program: path, screen: CGSize(width: width, height: height))
            }
            worker?.setPaused(n98_host_suspended(host))
            #if DEBUG && targetEnvironment(simulator)
            syncSimulatorWindow()
            #endif
            result(state())
        case "resize", "hardware", "arrow", "scroll", "touchScroll", "pointer", "trackpad", "key":
            if let worker, let values = call.arguments as? [Int] {
                values.withUnsafeBufferPointer { buffer in
                    _ = n98_host_input(host, worker.session, call.method, buffer.baseAddress, buffer.count,
                                       window?.capturing == true, window?.locked == true)
                }
            }
            result(nil)
        case "pause":
            n98_host_pause(host, (call.arguments as? Bool) ?? true)
            if paused { window?.capture(false) }
            worker?.setPaused(n98_host_suspended(host))
            #if DEBUG && targetEnvironment(simulator)
            syncSimulatorWindow()
            #endif
            result(nil)
        case "capture":
            window?.capture(call.arguments as? Bool == true && n98_host_interactive(host))
            result(["enabled": window?.capturing == true, "locked": window?.locked == true])
        case "releaseInput":
            worker?.releaseInput()
            result(nil)
        case "program":
            if let id = call.arguments as? String, let path = programPath(id) {
                worker?.send(.launch(path))
            }
            result(nil)
        #if DEBUG && targetEnvironment(simulator)
        case "simulatorCalibration":
            if let point = call.arguments as? [Double], point.count == 2 {
                simulatorWindow?.calibrate(x: point[0], y: point[1])
            }
            result(nil)
        #endif
        case "text":
            if let text = call.arguments as? String { worker?.send(.text(text)) }
            result(nil)
        default: result(FlutterMethodNotImplemented)
        }
    }

    private func machine(_ id: Any?) -> Machine? {
        guard let key = id as? String else { return nil }
        return launchMachines.first { $0.id.uuidString == key }
    }

    func setForeground(_ active: Bool) {
        n98_host_foreground(host, active)
        if !active { window?.capture(false) }
        #if NEO98_DEVICE_TESTING
        if active && demoInterruption == nil {
            demoDisplay?.activate(dim: demoDim)
        } else if !active {
            trial?.restoreDisplay()
            interruptDemo("background")
        }
        #endif
        worker?.setPaused(n98_host_suspended(host))
        if active && usePlane { _ = planeFactory.refresh() }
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
        case .trialStart(let time):
            if let run = testRun, let worker, machine(activeID) != nil,
               let path = programPath("retrozilla") {
                trial = SimulatorTrial(run: run, machine: activeID, worker: worker, start: time)
                if let trial {
                    Task { await trial.measure(path) }
                }
            }
        case .completedBenchmark:
            UIApplication.shared.isIdleTimerDisabled = false
            report("benchmark-ended")
            testFrame(after: 0.4)
        #endif
        case .frame(let size, let description, let hint):
            let wasUsingPlane = usePlane
            let direct = wasUsingPlane && planeFactory.refresh()
            // The fallback callback already submitted this frame if the layer failed.
            if !direct && usePlane == wasUsingPlane && textureID >= 0 {
                engine.textureRegistry.textureFrameAvailable(textureID)
            }
            #if NEO98_DEVICE_TESTING
            if direct { trial?.directFrames += 1 }
            trial?.frame(size, description)
            if let start = demoStart, ready, size == CGSize(width: 1024, height: 768), demoFrames.count < 8192 {
                demoFrames.append(ProcessInfo.processInfo.systemUptime - start)
                if direct { demoDirectFrames += 1 }
            }
            #endif
            let changed = n98_host_frame(host, Int32(size.width), Int32(size.height), hint, description)
            if changed {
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
            n98_host_ready(host)
            #if DEBUG && targetEnvironment(simulator)
            syncSimulatorWindow()
            #endif
            #if NEO98_DEVICE_TESTING
            trial?.shell = true
            report("ready")
            if ProcessInfo.processInfo.arguments.contains("--test-programs") {
                Task { await self.checkPrograms() }
            } else if !ProcessInfo.processInfo.arguments.contains("--test-mark") &&
                        !SimulatorTrial.requested {
                testFrame(after: 3.0)
            }
            #endif
            channel.invokeMethod("ready", arguments: nil)
        case .stopped, .reboot:
            window?.capture(false)
            window?.worker = nil
            // Ignore a last asynchronous Metal completion from the old boot.
            n98_host_stop(host)
            let restart: Bool
            if case .stopped(let reason) = event {
                stopped = reason
                restart = false
            } else {
                stopped = "正在重新启动 Windows"
                restart = true
            }
            if textureID >= 0 { engine.textureRegistry.unregisterTexture(textureID) }
            planeFactory.texture = nil
            planeFactory.plane = nil
            textureID = -1
            #if NEO98_DEVICE_TESTING
            if demoStart != nil {
                finishDemoTiming(event)
            } else {
                UIApplication.shared.isIdleTimerDisabled = false
            }
            #endif
            worker = nil
            #if DEBUG && targetEnvironment(simulator)
            syncSimulatorWindow()
            #endif
            #if NEO98_DEVICE_TESTING
            trial = nil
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
            guard let file = programPath(id) else { throw CheckError.program }
            worker.send(.launch(file))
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
