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

    var keyboard: Bool {
        switch self {
        // System requests must work even when the focused program stops
        // consuming its text queue.
        case .key(46, 6), .key(9, 4), .key(9, 5), .key(27, 2),
             .key(0x5b...0x5c, 0), .key(0xad...0xaf, 0): return false
        case .text, .key: return true
        default: return false
        }
    }

    var physical: Bool {
        switch self {
        case .pointer, .trackpad, .scroll, .hardware: return true
        default: return false
        }
    }

    func send() {
        switch self {
        case .pointer(let x, let y, let buttons): neo98_pointer(x, y, buttons)
        case .trackpad(let dx, let dy, let buttons): neo98_trackpad(dx, dy, buttons)
        case .scroll(let vertical, let horizontal): neo98_scroll(vertical, horizontal)
        case .hardware(let usage, let down): neo98_hardware_key(usage, down ? 1 : 0)
        case .key(let key, let modifiers): neo98_key(key, modifiers)
        case .gameKey(let key): neo98_game_key(key)
        case .text(let text): neo98_text(text)
        case .launch(let path): neo98_open(path)
        case .resize(let width, let height): neo98_resize_desktop(width, height)
        }
    }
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
        #endif
    }

    let texture = ScreenTexture()
    private let condition = NSCondition()
    private var waiting: [GuestInput] = []
    private var paused = false
    private var flushRequested = false
    private var releaseRequested = false
    private var sendingFrame = false
    private var retryFrame = false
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

    func send(_ event: GuestInput) {
        condition.lock()
        if case .resize = event {
            // Keep the latest orientation even if the desktop is paused.
            waiting.removeAll { if case .resize = $0 { return true }; return false }
            waiting.append(event)
            condition.signal()
        } else if !paused {
            // Keep the initial button transition at the original hit point.
            // Only intermediate motion in a drag may be coalesced.
            if case .pointer(_, _, let buttons) = event, waiting.count >= 2,
               case .pointer(_, _, buttons) = waiting[waiting.count - 1],
               case .pointer(_, _, buttons) = waiting[waiting.count - 2] {
                waiting[waiting.count - 1] = event
            } else if case .trackpad(let dx, let dy, let buttons) = event, waiting.count >= 2,
                      case .trackpad(let x, let y, buttons) = waiting[waiting.count - 1],
                      case .trackpad(_, _, buttons) = waiting[waiting.count - 2] {
                waiting[waiting.count - 1] = .trackpad(Int32(clamping: Int(x) + Int(dx)),
                                                       Int32(clamping: Int(y) + Int(dy)), buttons)
            } else if case .text(let text) = event, text.utf8.count > 16 {
                // Bound the number of key transitions per guest turn even
                // when the system keyboard pastes an entire document.
                var part = ""
                for scalar in text.unicodeScalars {
                    part.unicodeScalars.append(scalar)
                    if part.utf8.count >= 16 {
                        waiting.append(.text(part))
                        part = ""
                    }
                }
                if !part.isEmpty { waiting.append(.text(part)) }
            } else {
                waiting.append(event)
            }
            condition.signal()
        }
        condition.unlock()
    }

    // A focus change can race an outstanding batch on the Windows thread.
    // Drop its old physical transitions as well as the ones still in waiting.
    private func discardInputLocked() {
        waiting.removeAll { $0.physical }
        releaseRequested = true
    }

    func releaseInput() {
        condition.lock()
        discardInputLocked()
        condition.signal()
        condition.unlock()
    }

    func setPaused(_ value: Bool) {
        condition.lock()
        if value { discardInputLocked() }
        paused = value
        flushRequested = flushRequested || value
        condition.signal()
        condition.unlock()
    }

    private func publish(_ event: Event) {
        DispatchQueue.main.async { [self] in
            receive(event)
            if case .frame = event {
                condition.lock()
                sendingFrame = false
                condition.unlock()
            }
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
        var drive = machine.drive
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
        var benchmark = ProcessInfo.processInfo.arguments.contains("--test-mark")
        if benchmark {
            let path = FileManager.default.temporaryDirectory.appendingPathComponent("3DMark.log").path
            neo98_mark_begin(path, ProcessInfo.processInfo.arguments.contains("--test-default") ? 0 : 1)
        }
        #endif
        let started = autoreleasepool {
            neo98_start(drive.path, program, Int32(screen.width), Int32(screen.height))
        }
        guard started == 1 else {
            let reason = String(cString: neo98_error())
            _ = autoreleasepool { neo98_finish() }
            publish(.stopped(reason))
            return
        }
        autoreleasepool { texture.configure() }
        let framePeriod = 1.0 / 60
        var nextFrame = 0.0
        var lastPaced: UInt32 = 0
        var lastFlip = 0.0
        var flipPeriod = framePeriod
        #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
        if checkAudio { _ = neo98_test_audio() }
        let checkAudioAt = ProcessInfo.processInfo.systemUptime + 3
        #endif
        var nextFlush = ProcessInfo.processInfo.systemUptime + 15
        var lastFrame: UInt32?
        var hasShell = false
        var lastVolume: (Int32, Bool) = (-1, false)
        var nextVolumeCheck = 0.0
        var machinePaused = false
        var events = ArraySlice<GuestInput>()
        var blockedSince: TimeInterval?
        #if NEO98_DEVICE_TESTING
        // End the unattended demo even if Wi-Fi disconnects during a run.
        let stopDemo = program == "C:\\N98TEST\\DEMO3D.EXE" && drive != machine.drive
            ? ProcessInfo.processInfo.systemUptime + 35 : .infinity
        #endif
        while true {
            condition.lock()
            while paused && !flushRequested { condition.wait() }
            let release = releaseRequested
            releaseRequested = false
            if release { events.removeAll { $0.physical } }
            if events.isEmpty && !waiting.isEmpty {
                events = waiting[...]
                waiting = []
            }
            let flush = flushRequested
            flushRequested = false
            let suspend = paused
            condition.unlock()

            // Hardware input is ignored while the guest is paused. Resume
            // before dispatching the very first tap after returning to the app.
            if machinePaused && !suspend {
                neo98_pause(0)
                machinePaused = false
            }
            if release { neo98_release_input() }
            var interactive = false
            var changedKeys = Set<UInt32>()
            while let event = events.first {
                // Let a polling DirectInput client see both edges of a fast
                // tap. Other keys in a chord can still arrive together.
                if case .hardware(let usage, _) = event, !changedKeys.insert(usage).inserted { break }
                if event.keyboard && neo98_text_ready() == 0 {
                    // A game may poll its own state without ever consuming
                    // posted messages. Don't block touch input indefinitely.
                    let now = ProcessInfo.processInfo.systemUptime
                    if blockedSince == nil { blockedSince = now }
                    if now - (blockedSince ?? now) < 0.5 { break }
                }
                blockedSince = nil
                interactive = true
                if case .key(0xad...0xaf, 0) = event { nextVolumeCheck = 0 }
                events.removeFirst().send()
            }
            if events.isEmpty { events = [] }
            if machinePaused != suspend {
                neo98_pause(suspend ? 1 : 0)
                machinePaused = suspend
            }
            if flush { neo98_flush() }
            if suspend { continue }
            let result = autoreleasepool { neo98_pump() }
            #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
            if benchmark {
                neo98_mark_tick()
                if neo98_mark_active() == 0 {
                    benchmark = false
                    #if NEO98_DEVICE_TESTING
                    publish(.completedBenchmark)
                    #endif
                }
            }
            #endif
            if result <= 0 {
                let reason = result == 0 ? "Windows 已关闭" : String(cString: neo98_error())
                let restart = autoreleasepool { neo98_finish() }
                publish(result == 0 && restart != 0 ? .reboot : .stopped(reason))
                break
            }
            if !hasShell && neo98_shell_ready() == 1 {
                hasShell = true
                publish(.shell)
            }
            let now = ProcessInfo.processInfo.systemUptime
            // Reflect changes made in Win98 Volume Control as well as those
            // from the virtual keyboard. Only changed values cross to Flutter.
            if hasShell && now >= nextVolumeCheck {
                nextVolumeCheck = now + 0.25
                let volume = (neo98_master_volume(), neo98_master_muted() != 0)
                if volume != lastVolume {
                    lastVolume = volume
                    publish(.volume(volume.0, volume.1))
                }
            }
            #if NEO98_DEVICE_TESTING
            if now >= stopDemo {
                _ = autoreleasepool { neo98_finish() }
                publish(.stopped("Direct3D 测试已完成"))
                break
            }
            #endif
            #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
            if checkAudio && now >= checkAudioAt {
                // Callback count only. Do not record or export guest audio.
                let url = FileManager.default.temporaryDirectory.appendingPathComponent("Neo98Audio.txt")
                try? String(neo98_test_audio()).write(to: url, atomically: true, encoding: .utf8)
                checkAudio = false
            }
            #endif
            if now >= nextFlush {
                neo98_flush()
                nextFlush = now + 15
            }
            // A paced flip is already a complete frame. Return it immediately
            // and avoid sampling the old front again just before the next flip.
            let paced = neo98_paced_serial()
            let flipped = lastPaced != paced
            let grace = min(0.100, flipPeriod * 1.5)
            if flipped || (now >= nextFrame && (interactive || now - lastFlip >= grace)) {
                let serial = neo98_frame_serial()
                condition.lock()
                let capture = !sendingFrame && (flipped || serial != lastFrame || retryFrame)
                if capture {
                    sendingFrame = true
                    retryFrame = false
                }
                condition.unlock()
                if capture {
                    if flipped {
                        let elapsed = now - lastFlip
                        // Slow games can take several refresh periods. A
                        // stopped flip chain must still return to timed GDI.
                        flipPeriod = elapsed > 0.2 ? framePeriod :
                            max(framePeriod, flipPeriod * 0.65 + min(0.067, elapsed) * 0.35)
                        lastFlip = now
                    }
                    lastPaced = paced
                    nextFrame = (flipped || now - nextFrame > framePeriod * 0.5 ? now : nextFrame) + framePeriod
                    lastFrame = serial
                    let hint = neo98_half_width() == 1
                    var description: String?
                    #if (DEBUG && targetEnvironment(simulator)) || NEO98_DEVICE_TESTING
                    if inspect { description = String(cString: neo98_test_window()) }
                    #endif
                    autoreleasepool {
                        texture.present { [self, description] delivery in
                            switch delivery {
                            case .frame(let size):
                                publish(.frame(size, description, hint))
                            case .retry, .unchanged:
                                condition.lock()
                                if case .retry = delivery { retryFrame = true }
                                sendingFrame = false
                                condition.unlock()
                            }
                        }
                    }
                }
            }
            let delay = neo98_idle_wait_us()
            if delay > 0 {
                condition.lock()
                if (events.isEmpty || blockedSince != nil) && waiting.isEmpty && !paused && !flushRequested && !releaseRequested {
                    _ = condition.wait(until: Date(timeIntervalSinceNow: Double(delay) / 1_000_000))
                }
                condition.unlock()
            }
        }
    }
}
