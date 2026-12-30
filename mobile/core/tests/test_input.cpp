// SPDX-License-Identifier: GPL-2.0-or-later
#include "../Input.h"
#include <cassert>
#include <cmath>
#include <cstdio>

static void shortcuts() {
    N98HostInput input{};
    constexpr auto ctrlAlt = N98ModCtrl | N98ModAlt;
    N98HostKey start[] = {{0xe0, N98ModCtrl, N98KeyStationary, false},
                          {0x29, N98ModCtrl, N98KeyDown, false}};
    assert(n98_input_keys(&input, start, 2, false) == N98KeysStart);
    assert(!start[0].forward && !start[1].forward);
    assert(n98_input_keys(&input, start, 2, false) == N98KeysConsumed);
    start[1].phase = N98KeyUp;
    assert(n98_input_keys(&input, start, 2, false) == N98KeysConsumed);
    assert(!input.startKey);
    start[1] = {0x1a, ctrlAlt, N98KeyDown, false}; // Remote Ctrl+Alt+W
    assert(n98_input_keys(&input, start, 2, false) == N98KeysHost);
    assert(n98_input_keys(&input, start, 2, true) == N98KeysStart);
    start[0].phase = start[1].phase = N98KeyUp;
    assert(n98_input_keys(&input, start, 2, true) == N98KeysHost);
    assert(!input.startKey);
    start[1].phase = N98KeyDown;
    assert(n98_input_keys(&input, start, 2, true) == N98KeysHost);
    assert(n98_input_keys(&input, start + 1, 1, true) == N98KeysStart);
    n98_input_lose_focus(&input);
    assert(!input.startKey);
    assert(n98_input_capture(&input, true, true, true));
    start[1].modifiers |= N98ModShift;
    assert(n98_input_keys(&input, start + 1, 1, true) == N98KeysConsumed && start[1].forward);
    N98HostKey release{0x0a, ctrlAlt, N98KeyDown, false};
    assert(n98_input_keys(&input, &release, 1, false) == N98KeysConsumed && release.forward);
    release.phase = N98KeyUp;
    assert(n98_input_keys(&input, &release, 1, false) == N98KeysConsumed && release.forward);
    assert(n98_input_capture(&input, false, true, true));
    assert(n98_input_keys(&input, &release, 1, false) == N98KeysHost);
}

static void hardware() {
    N98HostInput input{};
    assert(!n98_input_capture(&input, true, false, true));
    assert(!n98_input_capture(&input, true, true, false));
    assert(n98_input_capture(&input, true, true, true));
    assert(!n98_input_capture(&input, true, true, true));
    for (unsigned usage = 0; usage <= 256; ++usage) {
        const bool valid = (usage >= 4 && usage <= 0x65) ||
                           (usage >= 0xe0 && usage <= 0xe6 && usage != 0xe3);
        N98HostKey key{usage, 0, N98KeyDown, false};
        auto send = [&](N98KeyRoute route) {
            assert(n98_input_keys(&input, &key, 1, false) == route);
            return key.forward;
        };
        if (!valid) { assert(!send(N98KeysHost)); continue; }
        assert(send(N98KeysConsumed));
        assert(!send(N98KeysConsumed));
        key.phase = N98KeyChanged;
        assert(!send(N98KeysConsumed));
        key.phase = N98KeyUp;
        key.modifiers = N98ModSystem;
        assert(send(N98KeysConsumed));
        key.phase = N98KeyDown;
        assert(!send(N98KeysHost));
    }
    N98HostKey chord[] = {{0xe0, N98ModCtrl, N98KeyDown, false},
                          {0x50, N98ModCtrl, N98KeyDown, false}};
    assert(n98_input_keys(&input, chord, 2, true) == N98KeysConsumed);
    assert(chord[0].forward && chord[1].forward);
    n98_input_lose_focus(&input);
    assert(!input.capturing);
    assert(n98_input_capture(&input, true, true, true));
    assert(n98_input_keys(&input, chord, 2, true) == N98KeysConsumed);
    assert(chord[0].forward && chord[1].forward);
}

static void pointer() {
    N98HostInput input{};
    assert(!n98_mouse_can_lock(0, 0, false));
    assert(!n98_mouse_can_lock(1, 1, true));
    assert(!n98_mouse_can_lock(NAN, 1, false));
    assert(n98_mouse_can_lock(-1, 0, false));
    assert(n98_input_lock(&input, true, true, true) == N98LockUnchanged);
    assert(n98_input_capture(&input, true, true, true));
    assert(n98_input_lock(&input, false, true, true) == N98LockUnchanged);
    assert(n98_input_lock(&input, true, false, true) == N98LockUnchanged);
    assert(n98_input_lock(&input, true, true, false) == N98LockUnchanged);
    assert(n98_input_lock(&input, true, true, true) == N98LockChanged);
    assert(input.locked && n98_mouse_button(&input.mouse, 1, true));
    assert(!n98_mouse_button(&input.mouse, 1, true));
    assert(!n98_mouse_button(&input.mouse, 32, true));
    assert(input.mouse.buttons == 2);
    int x = 0, y = 0;
    for (int i = 0; i < 16; ++i) {
        auto delta = n98_mouse_wheel(&input.mouse, 1.f/16, -1.f/16);
        x += delta.x;
        y += delta.y;
    }
    assert(x == 120 && y == -120);
    assert(n98_mouse_move(&input.mouse, .5f, .5f).x == 0);
    assert(n98_input_lock(&input, true, true, false) == N98LockReleaseButtons);
    assert(!input.locked && !input.mouse.buttons && input.mouse.x == 0 && input.mouse.y == 0);
    assert(n98_input_lock(&input, true, true, false) == N98LockUnchanged);
}

int main() {
    shortcuts();
    hardware();
    pointer();
    std::puts("Host input routing, key ownership, capture, pointer and wheel passed");
}
