// SPDX-License-Identifier: GPL-2.0-or-later
#include "../runtime/HardwareKeyboard.h"
#include <cassert>
#include <cstdio>
#include <vector>

int main() {
    struct Packet { UsbKeys::Key key; unsigned ascii; bool down; };
    std::vector<Packet> events;
    HardwareKeyboard keyboard;
    static unsigned dialogs = 0;
    auto send = [&](UsbKeys::Key key, unsigned ascii, bool down) {
        events.push_back({key, ascii, down});
    };
    auto change = [&](unsigned usage, bool down) {
        keyboard.change(usage, down, 0x409, true, false, send, [] { ++dialogs; });
    };
    change(0xe1, true);
    change(0x1a, true); // W
    change(0x50, true); // left arrow
    assert(keyboard.pressed('W') && keyboard.pressed(37) && keyboard.pressed(0xa0));
    for (int i = 0; i < 20; ++i) change(0x50, true);
    assert(events.size() == 3); // no OS auto-repeat duplicates
    assert(events[0].key.vk == 0xa0 && events[0].key.scan == 0x2a);
    assert(events[1].key.vk == 'W' && events[1].ascii == 'W' && events[1].key.scan == 0x11);
    assert(events[2].key.vk == 37 && events[2].key.scan == 0x4b && events[2].key.extended);
    change(0x1a, false);
    change(0x1a, false);
    keyboard.release(send);
    keyboard.release(send);
    assert(!keyboard.pressed('W') && !keyboard.pressed(37) && !keyboard.pressed(0xa0));
    assert(events.size() == 6);
    assert(!events[3].down && events[3].key.vk == 'W');
    assert(!events[4].down && events[4].key.vk == 37);
    assert(!events[5].down && events[5].key.vk == 0xa0);
    events.clear();
    for (unsigned i = 0; i < 32; ++i) {
        change(4, true);
        change(4, false);
        assert(events[i * 2].ascii == 'a' && !events[i * 2 + 1].down);
    }
    assert(events.size() == 64);
    events.clear();
    change(0xe4, true);
    change(6, true);
    change(0x59, true);
    keyboard.change(0x59, false, 0x409, false, false, send);
    change(0xe3, true); // Command is reserved for the host
    change(512, true);
    assert(events.size() == 4);
    assert(events[0].key.vk == 0xa3 && events[0].key.extended);
    assert(events[1].key.vk == 'C' && !events[1].ascii);
    assert(events[2].key.vk == 0x61 && events[3].key.vk == 0x61 && !events[3].down);
    keyboard.release(send);
    events.clear();
    change(0xe0, true);
    change(0xe6, true);
    change(0x4c, true);
    change(0x4c, true);
    change(0xe0, false);
    change(0xe6, false);
    change(0x4c, true);
    change(0x4c, false);
    assert(dialogs == 1 && events.size() == 4 && !keyboard.pressed(46));
    change(0x4c, true);
    change(0x4c, false);
    assert(events.size() == 6 && events[4].key.vk == 46 && !events[5].down);
    change(0xe4, true);
    change(0xe2, true);
    change(0x2a, true);  // Backspace
    change(0x2a, false);
    assert(dialogs == 1 && events[8].key.vk == 8);
    change(0x4c, true);
    keyboard.release(send);
    change(0x4c, true);
    assert(dialogs == 2 && keyboard.pressed(46));
    keyboard.release(send);
    std::puts("Physical keyboard chords, releases, duplicate suppression and repeated taps passed");
}
