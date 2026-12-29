// SPDX-License-Identifier: GPL-2.0-or-later
import Flutter
import GameController
import UIKit

final class GuestViewController: FlutterViewController {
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
    private(set) var capturing = false
    private var held = Set<Int>()
    var openStartMenu: (() -> Void)?
    private var startKey: UIKeyboardHIDUsage?
    #if targetEnvironment(simulator)
    static let supportsPointerLock = false
    var locked: Bool { false }
    #else
    static let supportsPointerLock = true
    private(set) var locked = false
    private var mouse: GCMouseInput?
    private var relative = RelativeMouse()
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
        startKey = nil
        if capturing { capture(false) } else { worker?.releaseInput() }
    }

    func capture(_ enable: Bool) {
        let next = enable && isKeyWindow && worker != nil
        guard next != capturing else { return }
        held.removeAll()
        worker?.releaseInput()
        capturing = next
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
            let (x, y) = self.relative.move(dx, dy)
            if x != 0 || y != 0 { self.worker?.send(.trackpad(x, y, self.relative.buttons)) }
        }
        for (index, button) in [active.leftButton, active.rightButton, active.middleButton].enumerated() {
            button?.pressedChangedHandler = { [weak self, weak active] _, _, down in
                guard let self, let active, self.mouse === active, self.locked else { return }
                if self.relative.change(index, down: down) {
                    self.worker?.send(.trackpad(0, 0, self.relative.buttons))
                }
            }
        }
        active.scroll.valueChangedHandler = { [weak self, weak active] _, x, y in
            guard let self, let active, self.mouse === active, self.locked else { return }
            let (vertical, horizontal) = self.relative.wheel(x, y)
            if vertical != 0 || horizontal != 0 { self.worker?.send(.scroll(vertical, horizontal)) }
        }
    }

    // The system may deny or revoke a request, especially in a windowed
    // scene. Never deliver a click from both UIKit and GameController.
    private func updateLock() {
        let next = capturing && mouse != nil && controller?.requestLock == true &&
            windowScene?.pointerLockState?.isLocked == true
        guard next != locked else { return }
        if relative.buttons != 0 { worker?.send(.trackpad(0, 0, 0)) }
        relative = RelativeMouse()
        locked = next
        captureChanged?(capturing, locked)
    }
    #endif

    // allPresses includes stationary modifiers. Forward the actual modifier
    // transitions to their owner, consuming just the trigger and its release.
    private func startShortcut(_ presses: UIPressesEvent) -> Bool {
        var trigger: UIPress?
        for press in presses.allPresses where press.phase != .stationary {
            guard trigger == nil else {
                // Never swallow a simultaneous unrelated key or strand a
                // release if UIKit cancels multiple keys in one event.
                if let startKey, presses.allPresses.contains(where: {
                    $0.key?.keyCode == startKey && ($0.phase == .ended || $0.phase == .cancelled)
                }) { self.startKey = nil }
                return false
            }
            trigger = press
        }
        guard let press = trigger, let key = press.key else { return false }
        if key.keyCode == startKey {
            if press.phase == .ended || press.phase == .cancelled { startKey = nil }
            return true
        }
        guard press.phase == .began, startKey == nil else { return false }
        let flags = key.modifierFlags.intersection([.control, .alternate, .shift, .command])
        var start = key.keyCode == .keyboardEscape && flags == .control
        #if targetEnvironment(simulator)
        // Remote desktops can consume both Win and Esc before Device Hub.
        start = start || (key.keyCode == .keyboardW && flags == [.control, .alternate])
        #endif
        guard start else { return false }
        startKey = key.keyCode
        openStartMenu?()
        return true
    }

    override func sendEvent(_ event: UIEvent) {
        if isKeyWindow, worker != nil, let presses = event as? UIPressesEvent, startShortcut(presses) { return }
        guard capturing, isKeyWindow, let worker else { return super.sendEvent(event) }
        #if !targetEnvironment(simulator)
        if locked {
            if event.type == .scroll { return }
            if let touches = event.allTouches, !touches.isEmpty,
               touches.allSatisfy({ $0.type == .indirectPointer }) { return }
        }
        #endif
        guard let presses = event as? UIPressesEvent else { return super.sendEvent(event) }
        var consumed = false
        for press in presses.allPresses {
            guard let key = press.key else { continue }
            let usage = key.keyCode.rawValue
            let down = press.phase == .began
            let up = press.phase == .ended || press.phase == .cancelled
            if down && key.keyCode == .keyboardG && key.modifierFlags.contains([.control, .alternate]) {
                capture(false)
                return
            }
            // Command combinations stay with iPadOS. Still release keys
            // that Windows already owns if Command was pressed afterwards.
            if usage == 0xe3 || usage == 0xe7 || (key.modifierFlags.contains(.command) && !held.contains(usage)) {
                continue
            }
            guard (4...0x65).contains(usage) || (0xe0...0xe6).contains(usage) else { continue }
            consumed = true
            if (down && held.insert(usage).inserted) || (up && held.remove(usage) != nil) {
                worker.send(.hardware(UInt32(usage), down))
            }
        }
        if !consumed { super.sendEvent(event) }
    }
}
