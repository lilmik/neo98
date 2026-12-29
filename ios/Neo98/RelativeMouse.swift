// SPDX-License-Identifier: GPL-2.0-or-later

// GameController deltas use a positive upward Y axis. Windows uses downward
// screen coordinates. Preserve fractional motion at low trackpad speeds.
struct RelativeMouse {
    private(set) var buttons: UInt32 = 0
    private var x: Float = 0, y: Float = 0
    private var scrollX: Float = 0, scrollY: Float = 0

    static func canLock(_ dx: Float, _ dy: Float, dragging: Bool) -> Bool {
        !dragging && dx.isFinite && dy.isFinite && (dx != 0 || dy != 0)
    }

    mutating func change(_ bit: Int, down: Bool) -> Bool {
        let mask = UInt32(1) << bit
        let previous = buttons
        buttons = down ? buttons | mask : buttons & ~mask
        return buttons != previous
    }

    private static func consume(_ offset: inout Float, _ delta: Float) -> Int32 {
        guard delta.isFinite else { return 0 }
        offset += min(32767, max(-32767, delta))
        let whole = Int32(offset)
        offset -= Float(whole)
        return whole
    }

    mutating func move(_ dx: Float, _ dy: Float) -> (Int32, Int32) {
        (Self.consume(&x, dx), Self.consume(&y, -dy))
    }

    mutating func wheel(_ dx: Float, _ dy: Float) -> (Int32, Int32) {
        (Self.consume(&scrollY, dy * 120), Self.consume(&scrollX, dx * 120))
    }
}
