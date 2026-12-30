// SPDX-License-Identifier: GPL-2.0-or-later
import Flutter
import GameController
import UIKit

final class GuestViewController: FlutterViewController {
    override var prefersStatusBarHidden: Bool {
        UIDevice.current.userInterfaceIdiom == .pad || super.prefersStatusBarHidden
    }

    #if targetEnvironment(simulator)
    // Device Hub owns the Mac pointer. Keep the simulator on UIKit's
    // absolute path even when Neo98 has captured the external keyboard.
    override var prefersPointerLocked: Bool { false }
    #else
    var requestLock = false {
        didSet {
            if oldValue != requestLock { setNeedsUpdateOfPrefersPointerLocked() }
        }
    }
    override var prefersPointerLocked: Bool { requestLock }
    #endif
}

// Only this app's foreground Windows view can opt into physical input.
// Keep the normal Flutter path for an unlocked pointer, touch and text input.
final class GuestWindow: UIWindow {
    weak var worker: WindowsWorker?
    var captureChanged: ((Bool, Bool) -> Void)?
    var openStartMenu: (() -> Void)?
    private var input = N98HostInput()
    var capturing: Bool { input.capturing }
    #if targetEnvironment(simulator)
    static let supportsPointerLock = false
    var locked: Bool { false }
    #else
    static let supportsPointerLock = true
    var locked: Bool { input.locked }
    private var mouse: GCMouseInput?
    private var controller: GuestViewController? { rootViewController as? GuestViewController }
    #endif

    func observeDevices() {
        let center = NotificationCenter.default
        #if !targetEnvironment(simulator)
        for name in [UIPointerLockState.didChangeNotification, .GCMouseDidConnect,
                     .GCMouseDidDisconnect, .GCMouseDidBecomeCurrent] {
            center.addObserver(self, selector: #selector(refreshMouse), name: name, object: nil)
        }
        #endif
        center.addObserver(self, selector: #selector(lostFocus), name: UIWindow.didResignKeyNotification, object: self)
        center.addObserver(self, selector: #selector(lostFocus), name: .GCKeyboardDidDisconnect, object: nil)
    }

    @objc private func lostFocus() {
        let wasCapturing = capturing
        n98_input_lose_focus(&input)
        if wasCapturing { didChangeCapture() } else { worker?.releaseInput() }
    }

    func capture(_ enable: Bool) {
        if n98_input_capture(&input, enable, isKeyWindow, worker != nil) { didChangeCapture() }
    }

    private func didChangeCapture() {
        worker?.releaseInput()
        #if !targetEnvironment(simulator)
        refreshMouse()
        #endif
        captureChanged?(capturing, locked)
    }

    #if !targetEnvironment(simulator)
    @objc private func refreshMouse() {
        let device = capturing ? (GCMouse.current ?? GCMouse.mice().first) : nil
        let active = device?.mouseInput
        guard mouse !== active else {
            updateLock()
            return
        }
        mouse?.mouseMovedHandler = nil
        mouse?.scroll.valueChangedHandler = nil
        for button in [mouse?.leftButton, mouse?.rightButton, mouse?.middleButton] {
            button?.pressedChangedHandler = nil
        }
        mouse = active
        controller?.requestLock = false
        updateLock()
        guard let active else { return }
        // GameController uses the main queue by default. The Windows VM
        // receives relative packets on its worker, including at screen edges.
        active.mouseMovedHandler = { [weak self, weak active] _, dx, dy in
            guard let self, let active, self.mouse === active else { return }
            // Some devices expose buttons but only absolute positions. Locking
            // those would freeze the Win98 pointer at the last UIKit position.
            // Wait for real motion and never change paths in the middle of a drag.
            if !self.locked {
                let dragging = active.leftButton.isPressed || active.rightButton?.isPressed == true ||
                    active.middleButton?.isPressed == true
                if RelativeMouse.canLock(dx, dy, dragging: dragging) {
                    self.controller?.requestLock = true
                    self.updateLock()
                }
                return
            }
            let (x, y) = self.input.mouse.move(dx, dy)
            if x != 0 || y != 0 { self.worker?.send(.trackpad(x, y, self.input.mouse.buttons)) }
        }
        for (index, button) in [active.leftButton, active.rightButton, active.middleButton].enumerated() {
            button?.pressedChangedHandler = { [weak self, weak active] _, _, down in
                guard let self, let active, self.mouse === active, self.locked else { return }
                if self.input.mouse.change(index, down: down) {
                    self.worker?.send(.trackpad(0, 0, self.input.mouse.buttons))
                }
            }
        }
        active.scroll.valueChangedHandler = { [weak self, weak active] _, x, y in
            guard let self, let active, self.mouse === active, self.locked else { return }
            let (vertical, horizontal) = self.input.mouse.wheel(x, y)
            if vertical != 0 || horizontal != 0 { self.worker?.send(.scroll(vertical, horizontal)) }
        }
    }

    // The system may deny or revoke a request, especially in a windowed
    // scene. Never deliver a click from both UIKit and GameController.
    private func updateLock() {
        let changed = n98_input_lock(&input, mouse != nil, controller?.requestLock == true,
                                     windowScene?.pointerLockState?.isLocked == true)
        guard changed != N98LockUnchanged else { return }
        if changed == N98LockReleaseButtons { worker?.send(.trackpad(0, 0, 0)) }
        captureChanged?(capturing, locked)
    }
    #endif

    private static func hostKey(_ press: UIPress) -> N98HostKey {
        var packet = N98HostKey()
        switch press.phase {
        case .began: packet.phase = N98KeyDown
        case .ended, .cancelled: packet.phase = N98KeyUp
        case .stationary: packet.phase = N98KeyStationary
        default: packet.phase = N98KeyChanged
        }
        guard let key = press.key else { return packet }
        packet.usage = UInt32(clamping: key.keyCode.rawValue)
        let flags = key.modifierFlags
        if flags.contains(.shift) { packet.modifiers |= UInt32(N98ModShift) }
        if flags.contains(.control) { packet.modifiers |= UInt32(N98ModCtrl) }
        if flags.contains(.alternate) { packet.modifiers |= UInt32(N98ModAlt) }
        if flags.contains(.command) { packet.modifiers |= UInt32(N98ModSystem) }
        return packet
    }

    private func route(_ event: UIPressesEvent, to worker: WindowsWorker) -> Bool {
        let presses = event.allPresses
        #if targetEnvironment(simulator)
        // A remote Mac may reserve both the system key and Escape.
        let alternateStart = true
        #else
        let alternateStart = false
        #endif
        return withUnsafeTemporaryAllocation(of: N98HostKey.self, capacity: presses.count) { keys in
            for (i, press) in presses.enumerated() { keys[i] = Self.hostKey(press) }
            switch n98_input_keys(&input, keys.baseAddress, keys.count, alternateStart) {
            case N98KeysStart: openStartMenu?()
            case N98KeysConsumed:
                for key in keys where key.forward {
                    worker.send(.hardware(key.usage, key.phase == N98KeyDown))
                }
            default: return false
            }
            return true
        }
    }

    override func sendEvent(_ event: UIEvent) {
        guard isKeyWindow, let worker else { return super.sendEvent(event) }
        #if !targetEnvironment(simulator)
        if locked {
            if event.type == .scroll { return }
            if let touches = event.allTouches, !touches.isEmpty,
               touches.allSatisfy({ $0.type == .indirectPointer }) { return }
        }
        #endif
        if let presses = event as? UIPressesEvent, route(presses, to: worker) { return }
        super.sendEvent(event)
    }
}
