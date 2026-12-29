// SPDX-License-Identifier: GPL-2.0-or-later
#if DEBUG && targetEnvironment(simulator)
import CoreVideo
import Foundation

// A development-only second view of the live simulator texture. The worker
// remains the sole owner of the guest. No UIEvents are synthesized on iOS.
@MainActor
final class SimulatorWindow {
    private let name: String
    private var link: UnsafeMutablePointer<N98Link>?
    private var timer: Timer?
    private var nextAttempt: TimeInterval = 0
    private var nextFrame: TimeInterval = 0
    private var buttons: Int32 = 0
    private var keys = Set<Int32>()
    weak var worker: WindowsWorker?
    var dirty = true
    var active = false

    init?() {
        guard let name = ProcessInfo.processInfo.environment["NEO98_SIM_WINDOW"],
              n98_valid_name(name) != 0 else { return nil }
        self.name = name
        let timer = Timer(timeInterval: 1.0 / 120, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.poll() }
        }
        self.timer = timer
        RunLoop.main.add(timer, forMode: .common)
    }

    deinit {
        timer?.invalidate()
        if let link { n98_close(link, nil) }
    }

    private func release() {
        if buttons != 0 || !keys.isEmpty { worker?.releaseInput() }
        buttons = 0
        keys.removeAll()
    }

    private func poll() {
        let now = ProcessInfo.processInfo.systemUptime
        if link == nil {
            guard now >= nextAttempt else { return }
            nextAttempt = now + 0.25
            link = n98_map(name, 0)
            dirty = true
        }
        guard let link else { return }
        guard n98_tick(link, active && worker != nil ? 1 : 0) != 0 else {
            release()
            n98_close(link, nil)
            self.link = nil
            return
        }
        if !active || worker == nil {
            release()
            var dropped = N98Input()
            for _ in 0..<N98Capacity { if n98_pop(link, &dropped) == 0 { break } }
            return
        }
        guard let worker else { return }
        var event = N98Input()
        for _ in 0..<N98Capacity {
            if n98_pop(link, &event) == 0 { break }
            switch Int(event.kind) {
            case N98Move:
                guard (0...7).contains(event.buttons), (0..<4096).contains(event.x),
                      (0..<4096).contains(event.y) else { continue }
                worker.send(.pointer(event.x, event.y, UInt32(event.buttons)))
                buttons = event.buttons
            case N98Wheel:
                worker.send(.scroll(event.x, event.y))
            case N98Key:
                guard (4...0x65).contains(event.x) || (0xe0...0xe6).contains(event.x) else { continue }
                if event.y == 1 {
                    if keys.insert(event.x).inserted { worker.send(.hardware(UInt32(event.x), true)) }
                } else if keys.remove(event.x) != nil {
                    worker.send(.hardware(UInt32(event.x), false))
                }
            case N98Win:
                worker.send(.key(event.x == 0x5c ? 0x5c : 0x5b, 0))
            case N98Release:
                release()
            default: break
            }
        }
        // Read only a completed, retained texture. Skip contended frames
        // instead of making Flutter or the Windows worker wait for the Mac.
        guard dirty, now >= nextFrame,
              let image = worker.texture.copyPixelBuffer()?.takeRetainedValue(),
              CVPixelBufferLockBaseAddress(image, .readOnly) == kCVReturnSuccess else { return }
        defer { CVPixelBufferUnlockBaseAddress(image, .readOnly) }
        if n98_frame(link, CVPixelBufferGetBaseAddress(image), CVPixelBufferGetBytesPerRow(image),
                     CVPixelBufferGetWidth(image), CVPixelBufferGetHeight(image)) != 0 {
            dirty = false
            nextFrame = now + 1.0 / 60
        }
    }
}
#endif
