// SPDX-License-Identifier: GPL-2.0-or-later
#if DEBUG && targetEnvironment(simulator)
import Flutter
import GameController
import UIKit

// The simulator's normal UIKit path remains the only source of primary
// clicks. The menu bar helper supplies right-button, hover and wheel events.
@MainActor
final class SimulatorWindow {
    private let channel: FlutterMethodChannel
    private let name: String
    private var link: UnsafeMutablePointer<N98Link>?
    private var timer: Timer?
    private var nextAttempt: TimeInterval = 0
    private var held = false
    weak var window: UIWindow?
    var active = false { didSet { if !active { cancel() } } }

    init?(channel: FlutterMethodChannel) {
        guard let name = ProcessInfo.processInfo.environment["NEO98_SIM_RIGHT"],
              n98_valid_name(name) != 0 else { return nil }
        self.channel = channel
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

    private func cancel() {
        guard held else { return }
        held = false
        channel.invokeMethod("simulatorRight", arguments: [4, 0.0, 0.0] as [Any])
    }

    func calibrate(x: Double, y: Double) {
        guard let link, active, !held, window?.isKeyWindow == true else { return }
        n98_calibrate(link, x, y, n98_now())
    }

    private func poll() {
        if link == nil {
            let now = ProcessInfo.processInfo.systemUptime
            guard now >= nextAttempt else { return }
            nextAttempt = now + 0.25
            link = n98_map(name, 0)
        }
        guard let link else { return }
        let size = window?.bounds.size ?? .zero
        let enabled = active && window?.isKeyWindow == true && size != .zero
            && GCMouse.mice().isEmpty
        let rotated = n98_size(link, UInt32(size.width), UInt32(size.height)) != 0
        guard n98_tick(link, enabled ? 1 : 0) != 0 else {
            cancel()
            n98_close(link, nil)
            self.link = nil
            return
        }
        if !enabled || rotated { cancel() }
        var e = N98Input()
        for _ in 0..<N98Capacity {
            guard n98_pop(link, &e) != 0 else { break }
            guard enabled, !rotated else { continue }
            switch Int(e.kind) {
            case N98Down: cancel(); held = true
            case N98Drag: guard held else { continue }
            case N98Up: guard held else { continue }; held = false
            case N98Hover: guard !held else { continue }
            case N98Scroll: guard e.vertical != 0 || e.horizontal != 0 else { continue }
            default: cancel(); continue
            }
            let unit = Double(N98Unit)
            var args: [Any] = [Int(e.kind), Double(e.x) / unit, Double(e.y) / unit]
            if Int(e.kind) == N98Scroll {
                args.append(Int(e.vertical))
                args.append(Int(e.horizontal))
            }
            channel.invokeMethod("simulatorRight", arguments: args)
        }
    }
}
#endif
