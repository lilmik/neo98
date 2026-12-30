// SPDX-License-Identifier: GPL-2.0-or-later
#include "activation_bridge.cpp"
#include "../src/win98_task_switch.h"
#include <cassert>
#include <initializer_list>

int main()
{
    constexpr unsigned visible = 0x10000000, disabled = 0x08000000;
    Globals globals{};
    globals.desktop = 1;
    Window windows[10]{};
    Task tasks[5]{};
    Queue queues[5]{};
    unsigned char alive[10]{};
    Bridge e(globals, windows, tasks, queues, alive, 9, 1, nullptr);
    for (unsigned h = 1; h < 10; ++h)
    {
        alive[h] = 1;
        windows[h].parent = h == 1 ? 0 : 1;
        windows[h].popup = h;
        windows[h].style = visible;
    }
    auto order = [&](std::initializer_list<unsigned> list) {
        unsigned *next = &windows[1].first;
        for (unsigned h : list)
        {
            *next = h;
            next = &windows[h].next;
        }
        *next = 0;
    };
    auto candidate = [&](unsigned current, bool backward = false) {
        return Win98TaskSwitch::Next(e, current, backward, [](unsigned h) { return h == 9; });
    };
    // 2,3,4 are applications; 5 is the last active modal of 3; 6 is
    // a tool window, 7 is hidden, 8 is minimized, 9 is the taskbar.
    windows[3].popup = 5;
    windows[3].style |= disabled;
    windows[5].owner = 3;
    windows[6].extended = 0x80;
    windows[7].style = 0;
    windows[8].style |= 0x20000000;
    order({2, 9, 6, 7, 5, 3, 4, 8});
    assert(candidate(2) == 5);
    assert(candidate(2, true) == 8);
    assert(candidate(0) == 2);
    assert(candidate(0, true) == 8);
    assert(candidate(5) == 4);
    assert(candidate(5, true) == 2);
    // Complete activation raises the selected window and its owner group.
    order({5, 3, 2, 9, 6, 7, 4, 8});
    assert(candidate(5) == 2);
    order({2, 5, 3, 9, 6, 7, 4, 8});
    assert(candidate(2) == 5);
    // The owner becomes selectable again once the modal has been hidden.
    windows[5].style = 0;
    windows[3].style = visible;
    assert(candidate(2) == 3);
    // A disabled popup may not activate the owner behind it.
    windows[5].style = visible | disabled;
    assert(candidate(2) == 4);
    // An owned popup of an excluded tool or shell cannot represent a task.
    windows[5].style = visible;
    windows[3].extended = 0x80;
    assert(candidate(2) == 4);
    windows[3].extended = 0;
    windows[5].extended = 0x80;
    assert(candidate(2) == 4);
    windows[5].extended = 0;
    windows[5].owner = 9;
    assert(candidate(2) == 4);
    windows[5].owner = 3;
    windows[3].style = disabled;
    windows[3].extended = 0x180;
    assert(candidate(2) == 5);
    assert(candidate(5) == 4);
    // No alternative among hidden, shell, and disabled windows.
    windows[3].style = windows[4].style = windows[5].style = windows[8].style = 0;
    assert(candidate(2) == 0);
    assert(candidate(2, true) == 0);
}
