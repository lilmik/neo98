// SPDX-License-Identifier: GPL-2.0-or-later
@main
enum MouseChecks {
    static func main() {
        precondition(!RelativeMouse.canLock(0, -0.0, dragging: false))
        precondition(!RelativeMouse.canLock(3, 0, dragging: true))
        precondition(!RelativeMouse.canLock(.nan, 1, dragging: false))
        precondition(RelativeMouse.canLock(0, -1, dragging: false))
        var mouse = RelativeMouse()
        precondition(mouse.change(0, down: true) && mouse.buttons == 1)
        precondition(!mouse.change(0, down: true))
        precondition(mouse.move(50, -25) == (50, 25))
        precondition(mouse.change(1, down: true) && mouse.buttons == 3)
        precondition(mouse.move(-49, 24) == (-49, -24))
        precondition(mouse.change(0, down: false) && mouse.buttons == 2)
        precondition(mouse.change(2, down: true) && mouse.buttons == 6)
        precondition(mouse.wheel(-0.5, 1) == (120, -60))
        for _ in 0..<3 { precondition(mouse.move(0.25, 0.25) == (0, 0)) }
        precondition(mouse.move(0.25, 0.25) == (1, -1))
        precondition(mouse.move(.infinity, .nan) == (0, 0))
        precondition(mouse.move(100000, -100000) == (32767, 32767))
        mouse = RelativeMouse()
        precondition(mouse.buttons == 0)
        print("Relative pointer motion, drag masks, wheel and lock eligibility passed")
    }
}
