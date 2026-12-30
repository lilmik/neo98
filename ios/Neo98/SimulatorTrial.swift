// SPDX-License-Identifier: GPL-2.0-or-later
#if NEO98_DEVICE_TESTING
import UIKit
import CoreVideo

/// A test-only display lease. The brightness receipt belongs to the run that
/// changed the display, and restoring the lease is safe on repeated events.
@MainActor
final class TrialDisplay {
    private let run: String
    private(set) var originalBrightness: CGFloat?
    private var originalIdle: Bool?

    init(run: String) { self.run = run }

    func activate(dim: Bool) {
        guard originalIdle == nil, UIApplication.shared.applicationState == .active else { return }
        originalIdle = UIApplication.shared.isIdleTimerDisabled
        if dim {
            originalBrightness = UIScreen.main.brightness
            UIScreen.main.brightness = min(UIScreen.main.brightness, 0.04)
        }
        UIApplication.shared.isIdleTimerDisabled = true
    }

    func restore() {
        guard let idle = originalIdle else { return }
        originalIdle = nil
        UIApplication.shared.isIdleTimerDisabled = idle
        guard let brightness = originalBrightness else { return }
        originalBrightness = nil
        UIScreen.main.brightness = brightness
        let ack = FileManager.default.temporaryDirectory.appendingPathComponent(run + "-restored.json")
        try? JSONSerialization.data(withJSONObject: ["run": run, "original": brightness,
            "restored": UIScreen.main.brightness]).write(to: ack, options: .atomic)
    }
}

/// The real Win98 browser on a disposable copy. No network server, custom
/// browser settings or host JavaScript engine. The page uses ES3-era APIs.
@MainActor
final class SimulatorTrial {
    nonisolated static let energy = ProcessInfo.processInfo.arguments.contains("--test-energy")
    nonisolated static let homeOnly = ProcessInfo.processInfo.arguments.contains("--test-browser-home")
    nonisolated static let requested = homeOnly || ProcessInfo.processInfo.arguments.contains("--test-browser-bench")

    nonisolated static let page = """
    <!doctype html><html><head><title>N98start</title>
    <style>body{margin:8px;font:14px Arial}div{padding:6px;border-bottom:1px solid #fff}</style>
    <script>
    function time() {return new Date().getTime()}
    function run() {
      var i,j,v,t=time(),box=document.getElementById('list');
      for(j=0;j<4;j++) {
        v=7;
        for(i=0;i<60000;i++) v=((v*33)^i)&65535;
        if(v!=58887) { document.title='N98error'; return }
      }
      var js=time()-t;
      t=time();
      for(i=0;i<120;i++) {
        var row=document.createElement('div');
        row.style.backgroundColor=i%2?'#e4f4ff':'#d4e4ee';
        row.appendChild(document.createTextNode('Neo98 / row '+(i+1)+' / RetroZilla layout test'));
        box.appendChild(row);
      }
      var width=0;
      for(i=0;i<20;i++) {
        box.style.width=(i%2?420:320)+'px';
        width+=box.offsetWidth;
      }
      var layout=time()-t,step=0;
      if(width!=7400) { document.title='N98error'; return }
      t=time();
      function next() {
        window.scrollTo(0,32*(++step));
        if(step<24) {setTimeout(next,30);return}
        document.title='N98done_'+js+'_'+layout+'_'+(time()-t)+'_'+v+'_'+window.pageYOffset+'_';
      }
      setTimeout(next,30);
    }
    </script></head><body onload="setTimeout(run,200)">
    <h2>Neo98 local browser test</h2><div id="list" style="padding:0;border:0"></div></body></html>
    """

    private let run: String, machine: String, worker: WindowsWorker, start: TimeInterval
    private var now: TimeInterval { ProcessInfo.processInfo.systemUptime }
    private var size = CGSize.zero, window = ""
    private var desktop = 0.0, title = 0.0, home = 0.0, opened = 0.0, done = 0.0
    private var homeCPU = 0.0, workCPU = 0.0, cpuStart: clock_t = 0
    private var thermalStart = ProcessInfo.processInfo.thermalState.rawValue
    private var thermalEnd: Int?
    private var prompt = false
    private var readings = [Int]()
    var shell = false { didSet { checkDesktop() } }
    private enum Failure: Error { case timeout, interrupted, page, invalidResult }
    private var stage = "desktop"
    private var frames = 0
    var directFrames = 0
    private var samples = [[String: Any]]()
    private var hot = false
    private let display: TrialDisplay

    func restoreDisplay() { display.restore() }

    private func holdDisplay() async {
        let release = FileManager.default.temporaryDirectory.appendingPathComponent(run + "-release")
        let deadline = now + 900
        while display.originalBrightness != nil && now < deadline &&
                !FileManager.default.fileExists(atPath: release.path) {
            if ProcessInfo.processInfo.thermalState.rawValue >= 2 { break }
            let device = UIDevice.current
            if device.batteryState == .unplugged && device.batteryLevel >= 0 && device.batteryLevel < 0.15 { break }
            do { try await Task.sleep(nanoseconds: 1_000_000_000) } catch { break }
        }
    }

    private func sample(_ marker: String) {
        let info = ProcessInfo.processInfo
        let device = UIDevice.current
        let a = neo98_trial_stats()
        let level = device.batteryLevel
        if info.thermalState.rawValue >= ProcessInfo.ThermalState.serious.rawValue ||
            (device.batteryState == .unplugged && level >= 0 && level < 0.15) { hot = true }
        samples.append([
            "at_ms": (now - start) * 1000, "marker": marker, "stage": stage,
            "cpu_ms": Double(clock()) * 1000 / Double(CLOCKS_PER_SEC),
            "main_us": clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) / 1000, "worker_us": a.worker_cpu,
            "thermal": info.thermalState.rawValue, "battery": level,
            "brightness": UIScreen.main.brightness, "power": device.batteryState.rawValue, "low_power": info.isLowPowerModeEnabled,
            "frames": frames, "pumps": a.pumps, "sleeps": a.sleeps, "audio": a.audio,
            "direct_frames": directFrames, "pool_misses": worker.texture.poolMissCount,
            "shared": a.shared, "resident": a.resident, "copies": a.copies, "unchanged": a.unchanged,
            "engine_us": a.engine, "display_us": a.display, "display_wait_us": a.display_wait
        ])
    }

    private func exerciseDesktop() async throws {
        stage = "idle"
        sample("idle_begin")
        try await wait(6000)
        sample("idle_end")
        guard window.hasPrefix("Progman|") else { throw Failure.interrupted }
        stage = "pointer"
        sample("pointer_begin")
        let origin = now
        // About four seconds of pointer-only Win98 redraws, no clicks or buttons.
        for i in 0..<240 {
            let x = Int32(size.width / 2) + Int32(abs(i % 120 - 60) - 30) * 5
            worker.send(.pointer(x, Int32(size.height / 2), 0))
            let remaining = origin + Double(i + 1) / 60 - now
            if remaining > 0 { try await wait(UInt64(remaining * 1000)) }
        }
        try await wait(150)
        sample("pointer_end")
        worker.send(.pointer(Int32(size.width / 2), Int32(size.height / 2), 0))
        try await wait(350)
    }

    init(run: String, machine: String, worker: WindowsWorker, start: TimeInterval) {
        self.run = run
        self.display = TrialDisplay(run: run)
        self.machine = machine
        self.worker = worker
        self.start = start
    }

    private func checkDesktop() {
        if shell && desktop == 0 && window.hasPrefix("Progman|") { desktop = now }
    }

    func frame(_ extent: CGSize, _ description: String?) {
        frames += 1
        size = extent
        window = description ?? ""
        checkDesktop()
        if opened > 0 && home == 0 && window.contains("RetroZilla Home") {
            if title == 0 { title = now }
            if homeLogoVisible() {
                home = now
                homeCPU = cpuElapsed()
                thermalEnd = ProcessInfo.processInfo.thermalState.rawValue
            }
        }
        if stage == "page", done == 0, let marker = window.range(of: "N98done_") {
            done = now
            workCPU = cpuElapsed()
            readings = window[marker.upperBound...].split(separator: "_").prefix(5).compactMap { Int($0) }
        }
    }

    // The initial title appears before the local home page is painted.
    // Require a white document around the logo so the splash and toolbar
    // cannot trigger the page timer. Sample the grid from the browser UI test.
    private func homeLogoVisible() -> Bool {
        guard let p = worker.texture.copyPixelBuffer()?.takeRetainedValue(),
              CVPixelBufferGetPixelFormatType(p) == kCVPixelFormatType_32BGRA,
              CVPixelBufferLockBaseAddress(p, .readOnly) == kCVReturnSuccess else { return false }
        defer { CVPixelBufferUnlockBaseAddress(p, .readOnly) }
        guard let base = CVPixelBufferGetBaseAddress(p)?.assumingMemoryBound(to: UInt8.self) else { return false }
        let w = CVPixelBufferGetWidth(p), h = CVPixelBufferGetHeight(p)
        let stride = CVPixelBufferGetBytesPerRow(p)
        var count = 0, white = 0
        for y in 12..<52 {
            let line = base + (y * h / 64) * stride
            for x in 32..<64 {
                let i = (x * w / 96) * 4
                if line[i+2] > 180 && line[i+1] < 190 && line[i] < 80 { count += 1 }
                if line[i+2] > 240 && line[i+1] > 240 && line[i] > 240 { white += 1 }
            }
        }
        return count > 20 && white > 700
    }

    private func cpuElapsed() -> Double {
        Double(clock() - cpuStart) * 1000 / Double(CLOCKS_PER_SEC)
    }

    private func wait(_ ms: UInt64) async throws {
        try await Task.sleep(nanoseconds: ms * 1_000_000)
        guard !hot, UIApplication.shared.applicationState == .active else { throw Failure.interrupted }
    }

    private func until(_ seconds: Double, _ condition: () -> Bool) async throws {
        let end = now + seconds
        while !condition() {
            if now > end { throw Failure.timeout }
            if window.contains("N98error") { throw Failure.page }
            if stage == "home" && !prompt && window.hasSuffix("|Session Manager") {
                prompt = true
                worker.send(.key(27, 0))
            }
            try await wait(25)
        }
    }

    private func measurePage() async throws -> TimeInterval {
        // Home finishes building the location bar after first paint.
        // These waits and typing are outside both timed intervals.
        try await wait(2300)
        worker.send(.key(0x4c, 2)) // Ctrl+L
        try await wait(500)
        worker.send(.text("file:///C:/N98CPU.HTM"))
        try await wait(1500)
        stage = "page"
        let navigate = now
        cpuStart = clock()
        worker.send(.key(13, 0))
        try await until(40) { done > 0 }
        guard readings.count == 5, readings[3] == 58887, readings[4] == 768 else {
            throw Failure.invalidResult
        }
        try await wait(300)
        return navigate
    }

    func measure(_ path: String) async {
        let root = FileManager.default.temporaryDirectory
        let previous = UIApplication.shared.isIdleTimerDisabled
        if Self.energy && ProcessInfo.processInfo.arguments.contains("--test-dim") {
            display.activate(dim: true)
        }
        UIApplication.shared.isIdleTimerDisabled = true
        let battery = UIDevice.current.isBatteryMonitoringEnabled
        var monitor: Task<Void, Never>?
        if Self.energy {
            UIDevice.current.isBatteryMonitoringEnabled = true
            sample("start")
            monitor = Task {
                while !Task.isCancelled {
                    do { try await Task.sleep(nanoseconds: 1_000_000_000) } catch { break }
                    sample("tick")
                }
            }
        }
        defer {
            restoreDisplay()
            monitor?.cancel()
            if Self.energy { UIDevice.current.isBatteryMonitoringEnabled = battery }
            UIApplication.shared.isIdleTimerDisabled = previous
        }
        var status = "ok", navigate = 0.0
        do {
            try await until(15) { desktop > 0 }
            try await wait(1500)
            guard window.hasPrefix("Progman|") else { throw Failure.interrupted }
            if Self.energy { try await exerciseDesktop() }
            stage = "home"
            if Self.energy { sample("home_begin") }
            thermalStart = ProcessInfo.processInfo.thermalState.rawValue
            opened = now
            cpuStart = clock()
            worker.send(.launch(path))
            try await until(75) { home > 0 }
            if Self.energy { sample("home_end") }
            try worker.texture.saveTestFrame(to: root.appendingPathComponent(run + "-home.png"))
            if !Self.homeOnly { navigate = try await measurePage() }
            if Self.energy {
                try await wait(1500)
                stage = "browser_idle"
                sample("browser_begin")
                try await wait(6000)
                sample("browser_end")
            }
        } catch { status = stage + "-" + String(describing: error) }
        var report: [String: Any] = [
            "run": run, "status": status, "prompt": prompt, "machine": machine,
            "thermal_start": thermalStart, "thermal_end": thermalEnd ?? ProcessInfo.processInfo.thermalState.rawValue,
            "desktop": [Int(size.width), Int(size.height)],
            "boot_ms": max(0, desktop - start) * 1000, "home_ms": max(0, home - opened) * 1000,
            "title_ms": max(0, title - opened) * 1000, "home_cpu_ms": homeCPU
        ]
        if !Self.homeOnly {
            report["local_ms"] = navigate > 0 ? max(0, done - navigate) * 1000 : 0
            report["work_cpu_ms"] = workCPU
            for (key, value) in zip(["js_ms","layout_ms","scroll_ms","checksum","scroll_y"], readings) {
                report[key] = value
            }
        }
        if Self.energy {
            sample("end")
            let a = neo98_trial_stats()
            report["samples"] = samples
            report["boot_stages_ms"] = worker.bootStagesMilliseconds(since: start)
            report["startup_us"] = ["mount": a.mount, "fonts": a.fonts, "registry": a.registry,
                                    "replay": a.replay, "setup": a.setup, "video": a.video, "start": a.start]
        }
        if !Self.homeOnly || status != "ok" {
            try? worker.texture.saveTestFrame(to: root.appendingPathComponent(run + "-browser.png"))
        }
        monitor?.cancel()
        if Self.energy { worker.setPaused(true) }
        try? JSONSerialization.data(withJSONObject: report).write(
            to: root.appendingPathComponent(run + "-browser.json"), options: .atomic)
        if status == "ok" && !hot && display.originalBrightness != nil {
            await holdDisplay()
        }
    }
}
#endif
