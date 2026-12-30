// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
import CoreGraphics

enum GuestInput {
    case pointer(Int32, Int32, UInt32)
    case trackpad(Int32, Int32, UInt32)
    case scroll(Int32, Int32)
    case hardware(UInt32, Bool)
    case key(UInt32, UInt32)
    case gameKey(UInt32)
    case text(String)
    case launch(String)
    case resize(Int32, Int32)
}

// The x86 engine switches guest fibers. All calls into USER/GDI, including
// screen copies and input, must stay on this one OS thread for its lifetime.
final class WindowsWorker: @unchecked Sendable {
    enum Event {
        case frame(CGSize, String?, Bool)
        case volume(Int32, Bool)
        case shell
        case stopped(String)
        case reboot
        #if NEO98_DEVICE_TESTING
        case completedBenchmark
        case trialStart(TimeInterval)
        #endif
    }

    let texture = ScreenTexture()
    let session = n98_session_create(nil)!
    private let receive: @MainActor (Event) -> Void

    init(receive: @escaping @MainActor (Event) -> Void) {
        self.receive = receive
    }

    func start(_ machine: Machine, program: String, screen: CGSize) {
        let thread = Thread { [self] in run(machine, program: program, screen: screen) }
        thread.name = "Neo98.Windows"
        thread.qualityOfService = .userInitiated
        thread.stackSize = 16 * 1024 * 1024
        thread.start()
    }

    deinit { n98_session_destroy(session) }

    func send(_ event: GuestInput) {
        func submit(_ kind: Int, _ x: Int32, _ y: Int32, _ flags: UInt32 = 0) {
            n98_session_send(session, Int32(kind), x, y, flags, nil)
        }
        switch event {
        case .pointer(let x, let y, let buttons): submit(N98SessionPointer, x, y, buttons)
        case .trackpad(let dx, let dy, let buttons): submit(N98SessionTrackpad, dx, dy, buttons)
        case .scroll(let vertical, let horizontal): submit(N98SessionScroll, vertical, horizontal)
        case .hardware(let usage, let down): submit(N98SessionHardware, Int32(usage), 0, down ? 1 : 0)
        case .key(let key, let modifiers): submit(N98SessionKey, Int32(key), 0, modifiers)
        case .gameKey(let key): submit(N98SessionGameKey, Int32(key), 0)
        case .text(var text):
            text.withUTF8 { n98_session_text(session, $0.baseAddress, $0.count) }
        case .launch(let path): n98_session_send(session, Int32(N98SessionLaunch), 0, 0, 0, path)
        case .resize(let width, let height): submit(N98SessionResize, width, height)
        }
    }

    func releaseInput() { n98_session_release(session) }
    func setPaused(_ value: Bool) { n98_session_pause(session, value ? 1 : 0) }

    #if NEO98_DEVICE_TESTING
    // Each milestone has one producer, but delivery can finish off the worker
    // thread. Keep the partial record available even on an interrupted boot.
    private final class BootStages: @unchecked Sendable {
        private let lock = NSLock()
        private var times: [String: TimeInterval] = [:]

        func record(_ stage: String) {
            let time = ProcessInfo.processInfo.systemUptime
            lock.lock()
            if times[stage] == nil { times[stage] = time }
            lock.unlock()
        }

        func milliseconds(since start: TimeInterval) -> [String: Double] {
            lock.lock()
            defer { lock.unlock() }
            return times.mapValues { ($0 - start) * 1000 }
        }
    }

    private let bootStages = BootStages()
    @MainActor private var pendingMainShell = false
    @MainActor private var pendingMainProgman = false

    func bootStagesMilliseconds(since start: TimeInterval) -> [String: Double] {
        bootStages.milliseconds(since: start)
    }

    @MainActor private func recordMainBootStage(_ event: Event) {
        switch event {
        case .trialStart:
            pendingMainShell = SimulatorTrial.energy
            pendingMainProgman = SimulatorTrial.energy
        case .shell where pendingMainShell:
            bootStages.record("main_shell")
            pendingMainShell = false
        case .frame(_, let description, _) where pendingMainProgman:
            if description?.hasPrefix("Progman|") == true {
                bootStages.record("main_progman")
                pendingMainProgman = false
            }
        default: break
        }
    }

    private let demoStopLock = NSLock()
    private var demoStop = false

    func requestDemoStop() {
        demoStopLock.lock()
        demoStop = true
        demoStopLock.unlock()
    }

    private var demoStopRequested: Bool {
        demoStopLock.lock()
        defer { demoStopLock.unlock() }
        return demoStop
    }
    #endif

    private func publish(_ event: Event) {
        DispatchQueue.main.async { [self] in
            #if NEO98_DEVICE_TESTING
            recordMainBootStage(event)
            #endif
            receive(event)
            if case .frame = event { n98_session_frame_done(session, 0) }
        }
    }

    #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
    // Keep scripted boots out of the installed C drive, including its sibling
    // registry journal. Use a fresh location per process, reused on guest reboot.
    private static let tests = FileManager.default.temporaryDirectory
        .appendingPathComponent("Neo98-Checks", isDirectory: true)
    private static let scratch = tests.appendingPathComponent(UUID().uuidString, isDirectory: true)

    static func discardPreviousTestCopies() {
        // A live C drive is mounted for the process lifetime. Only a new
        // process can reclaim a previous test run. Require our exact marker
        // and a generated UUID inside the private test directory.
        let fm = FileManager.default
        guard let folders = try? fm.contentsOfDirectory(at: tests,
            includingPropertiesForKeys: [.isDirectoryKey, .isSymbolicLinkKey]) else { return }
        for folder in folders {
            let name = folder.lastPathComponent
            guard name != scratch.lastPathComponent, UUID(uuidString: name)?.uuidString == name,
                  let attrs = try? folder.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey]),
                  attrs.isDirectory == true, attrs.isSymbolicLink == false,
                  let marker = try? Data(contentsOf: folder.appendingPathComponent(".neo98-test")),
                  marker == Data(name.utf8) else { continue }
            try? fm.removeItem(at: folder)
        }
    }

    private func testCopy(of machine: Machine) throws -> URL {
        let fm = FileManager.default
        let folder = Self.scratch.appendingPathComponent(machine.id.uuidString, isDirectory: true)
        if !fm.fileExists(atPath: folder.path) {
            try fm.createDirectory(at: Self.scratch, withIntermediateDirectories: true)
            try Data(Self.scratch.lastPathComponent.utf8).write(
                to: Self.scratch.appendingPathComponent(".neo98-test"), options: .atomic)
            let staging = Self.scratch.appendingPathComponent(UUID().uuidString, isDirectory: true)
            try fm.copyItem(at: machine.folder, to: staging)
            try fm.moveItem(at: staging, to: folder)
        }
        return folder.appendingPathComponent("C", isDirectory: true)
    }
    #endif

    private func run(_ machine: Machine, program: String, screen: CGSize) {
        #if NEO98_DEVICE_TESTING
        if ProcessInfo.processInfo.environment["NEO98_PROFILE"] == "1",
           let run = ProcessInfo.processInfo.environment["NEO98_TEST_RUN"],
           UUID(uuidString: run) != nil {
            neo98_profile_begin(FileManager.default.temporaryDirectory.appendingPathComponent(run + ".csv").path)
        }
        // Run one isolated desktop fixture per process. The tests share
        // shader IDs, so never reuse their backend in a guest session.
        if let name = ProcessInfo.processInfo.environment["NEO98_METAL_CHECK"],
           let run = ProcessInfo.processInfo.environment["NEO98_TEST_RUN"],
           UUID(uuidString: run) != nil {
            let log = FileManager.default.temporaryDirectory.appendingPathComponent(run + ".metal.log")
            let status = autoreleasepool { neo98_metal_check(name, log.path) }
            publish(.stopped(status == 0 ? "Metal 自检通过" : status == 77 ? "设备不支持该格式" : "Metal 自检失败"))
            return
        }
        #endif
        #if NEO98_DEVICE_TESTING
        if program == "C:\\N98TEST\\DEMO3D.EXE" &&
           ProcessInfo.processInfo.arguments.contains("--test-copy") && demoStopRequested {
            publish(.stopped("Direct3D 测试已中断"))
            return
        }
        #endif
        var drive = machine.drive
        var afterPump: (@convention(c) () -> Void)?
        #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
        if ProcessInfo.processInfo.arguments.contains("--test-copy") {
            do {
                drive = try testCopy(of: machine)
            } catch {
                publish(.stopped("复制测试系统失败，请检查设备剩余空间。"))
                return
            }
        }
        let inspect = ProcessInfo.processInfo.arguments.contains("--test-inspect")
        var checkAudio = ProcessInfo.processInfo.arguments.contains("--test-audio")
        if ProcessInfo.processInfo.arguments.contains("--test-mark") {
            let path = FileManager.default.temporaryDirectory.appendingPathComponent("3DMark.log").path
            neo98_mark_begin(path, ProcessInfo.processInfo.arguments.contains("--test-default") ? 0 : 1)
            afterPump = neo98_mark_tick
        }
        #endif
        #if NEO98_DEVICE_TESTING
        var traceBoot = false
        if drive != machine.drive && inspect && program == "C:\\WINDOWS\\EXPLORER.EXE" &&
           SimulatorTrial.requested {
            if !SimulatorTrial.homeOnly {
                do {
                    try Data(SimulatorTrial.page.utf8).write(to: drive.appendingPathComponent("N98CPU.HTM"),
                                                            options: .withoutOverwriting)
                } catch {
                    publish(.stopped("无法写入浏览器测试页"))
                    return
                }
            }
            traceBoot = SimulatorTrial.energy
            publish(.trialStart(ProcessInfo.processInfo.systemUptime))
        }
        #endif
        #if NEO98_DEVICE_TESTING
        let isolatedDemo = program == "C:\\N98TEST\\DEMO3D.EXE" && drive != machine.drive
        if isolatedDemo && demoStopRequested {
            publish(.stopped("Direct3D 测试已中断"))
            return
        }
        #endif
        let started = autoreleasepool {
            n98_session_start(session, drive.path, program, Int32(screen.width), Int32(screen.height))
        }
        #if NEO98_DEVICE_TESTING
        if traceBoot { bootStages.record("session_start_return") }
        var pendingProgmanCapture = traceBoot
        #endif
        guard started == 1 else {
            publish(.stopped(String(cString: n98_session_error(session))))
            return
        }
        autoreleasepool { texture.configure() }
        #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
        if checkAudio { _ = neo98_test_audio() }
        let checkAudioAt = ProcessInfo.processInfo.systemUptime + 3
        #endif
        #if NEO98_DEVICE_TESTING
        // End the unattended demo even if Wi-Fi disconnects during a run.
        let stopDemo = isolatedDemo ? ProcessInfo.processInfo.systemUptime + 35 : .infinity
        #endif
        while true {
            let step = autoreleasepool { n98_session_step(session, afterPump) }
            #if NEO98_DEVICE_TESTING
            if traceBoot && step.shell != 0 { bootStages.record("worker_shell") }
            #endif
            #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
            if afterPump != nil && neo98_mark_active() == 0 {
                afterPump = nil
                #if NEO98_DEVICE_TESTING
                publish(.completedBenchmark)
                #endif
            }
            #endif
            switch Int(step.status) {
            case N98SessionRunning: break
            case N98SessionReboot: publish(.reboot); return
            case N98SessionStopped: publish(.stopped("Windows 已关闭")); return
            default: publish(.stopped(String(cString: n98_session_error(session)))); return
            }
            if step.shell != 0 { publish(.shell) }
            if step.volume >= 0 { publish(.volume(step.volume, step.muted != 0)) }
            #if NEO98_DEVICE_TESTING
            if stopDemo.isFinite && (demoStopRequested || ProcessInfo.processInfo.systemUptime >= stopDemo) {
                if step.present != 0 { n98_session_frame_done(session, 0) }
                autoreleasepool { n98_session_stop(session) }
                publish(.stopped(demoStopRequested ? "Direct3D 测试已中断" : "Direct3D 测试已完成"))
                break
            }
            #endif
            #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
            if checkAudio && ProcessInfo.processInfo.systemUptime >= checkAudioAt {
                // Callback count only. Do not record or export guest audio.
                let url = FileManager.default.temporaryDirectory.appendingPathComponent("Neo98Audio.txt")
                try? String(neo98_test_audio()).write(to: url, atomically: true, encoding: .utf8)
                checkAudio = false
            }
            #endif
            if step.present != 0 {
                let hint = step.half_width != 0
                var description: String?
                #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
                if inspect { description = String(cString: neo98_test_window()) }
                #endif
                #if NEO98_DEVICE_TESTING
                let firstProgmanCapture = pendingProgmanCapture && description?.hasPrefix("Progman|") == true
                if firstProgmanCapture {
                    bootStages.record("progman_capture")
                    pendingProgmanCapture = false
                }
                #endif
                autoreleasepool {
                    texture.present { [self, description] delivery in
                        #if NEO98_DEVICE_TESTING
                        if firstProgmanCapture { bootStages.record("progman_callback") }
                        #endif
                        switch delivery {
                        case .frame(let size): publish(.frame(size, description, hint))
                        case .retry: n98_session_frame_done(session, 1)
                        case .unchanged: n98_session_frame_done(session, 0)
                        }
                    }
                }
            }
            n98_session_idle(session)
        }
    }
}
