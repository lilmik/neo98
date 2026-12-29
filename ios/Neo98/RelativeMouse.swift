// SPDX-License-Identifier: GPL-2.0-or-later

// Adapt GameController's axis order to GuestInput and the shared C ABI.
typealias RelativeMouse = N98RelativeMouse

extension N98RelativeMouse {
    static func canLock(_ dx: Float, _ dy: Float, dragging: Bool) -> Bool {
        n98_mouse_can_lock(dx, dy, dragging)
    }

    mutating func change(_ bit: Int, down: Bool) -> Bool {
        n98_mouse_button(&self, UInt32(exactly: bit) ?? .max, down)
    }

    mutating func move(_ dx: Float, _ dy: Float) -> (Int32, Int32) {
        let delta = n98_mouse_move(&self, dx, dy)
        return (delta.x, delta.y)
    }

    mutating func wheel(_ dx: Float, _ dy: Float) -> (Int32, Int32) {
        let delta = n98_mouse_wheel(&self, dx, dy)
        return (delta.y, delta.x)
    }
}
