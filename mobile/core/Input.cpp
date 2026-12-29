// SPDX-License-Identifier: GPL-2.0-or-later
#include "Input.h"
#include <algorithm>
#include <cmath>
#include <cstring>

bool n98_mouse_can_lock(float dx, float dy, bool dragging) {
    return !dragging && std::isfinite(dx) && std::isfinite(dy) && (dx != 0 || dy != 0);
}

bool n98_mouse_button(N98RelativeMouse *mouse, unsigned bit, bool down) {
    if (bit >= 32) return false;
    const uint32_t mask = uint32_t(1) << bit;
    const auto previous = mouse->buttons;
    mouse->buttons = down ? previous | mask : previous & ~mask;
    return mouse->buttons != previous;
}

static int32_t consume(float &offset, float delta) {
    if (!std::isfinite(delta)) return 0;
    offset += std::clamp(delta, -32767.f, 32767.f);
    const auto whole = static_cast<int32_t>(offset);
    offset -= float(whole);
    return whole;
}

N98Delta n98_mouse_move(N98RelativeMouse *mouse, float dx, float dy) {
    return {consume(mouse->x, dx), consume(mouse->y, -dy)};
}

N98Delta n98_mouse_wheel(N98RelativeMouse *mouse, float dx, float dy) {
    return {consume(mouse->scrollX, dx * 120), consume(mouse->scrollY, dy * 120)};
}

bool n98_input_capture(N98HostInput *input, bool enable, bool foreground, bool running) {
    const bool next = enable && foreground && running;
    if (input->capturing == next) return false;
    std::memset(input->held, 0, sizeof(input->held));
    input->capturing = next;
    return true;
}

void n98_input_lose_focus(N98HostInput *input) {
    input->startKey = 0;
    n98_input_capture(input, false, false, false);
}

N98LockChange n98_input_lock(N98HostInput *input, bool available, bool requested, bool granted) {
    const bool next = input->capturing && available && requested && granted;
    if (next == input->locked) return N98LockUnchanged;
    const bool release = input->mouse.buttons != 0;
    input->mouse = {};
    input->locked = next;
    return release ? N98LockReleaseButtons : N98LockChanged;
}

N98KeyRoute n98_input_keys(N98HostInput *input, N98HostKey *keys, size_t count, bool alternateStart) {
    constexpr uint32_t escape = 0x29, w = 0x1a, g = 0x0a;
    constexpr uint32_t ctrlAlt = N98ModCtrl | N98ModAlt;
    N98HostKey *trigger = nullptr;
    size_t changes = 0;
    bool releasedStart = false;
    for (size_t i = 0; i < count; ++i) {
        auto &key = keys[i];
        key.forward = false;
        if (key.phase == N98KeyStationary) continue;
        ++changes;
        trigger = &key;
        if (key.usage == input->startKey && key.phase == N98KeyUp) releasedStart = true;
    }
    // Only intercept an unambiguous trigger, even outside keyboard capture.
    // A multi-key cancellation must still clear the pending shortcut.
    if (changes == 1 && trigger->usage) {
        if (trigger->usage == input->startKey) {
            if (releasedStart) input->startKey = 0;
            return N98KeysConsumed;
        }
        if (!input->startKey && trigger->phase == N98KeyDown &&
            ((trigger->usage == escape && trigger->modifiers == N98ModCtrl) ||
             (alternateStart && trigger->usage == w && trigger->modifiers == ctrlAlt))) {
            input->startKey = trigger->usage;
            return N98KeysStart;
        }
    } else if (releasedStart) {
        input->startKey = 0;
    }
    if (!input->capturing) return N98KeysHost;

    auto route = N98KeysHost;
    for (size_t i = 0; i < count; ++i) {
        auto &key = keys[i];
        const auto usage = key.usage;
        if (key.phase == N98KeyDown && usage == g && (key.modifiers & ctrlAlt) == ctrlAlt)
            return N98KeysReleaseCapture;
        if (!((usage >= 4 && usage <= 0x65) || (usage >= 0xe0 && usage <= 0xe6)) ||
            usage == 0xe3) continue;
        auto &byte = input->held[usage / 8];
        const uint8_t mask = 1u << (usage % 8);
        const bool held = (byte & mask) != 0;
        // Reserve system shortcuts for the host. Always release a key the
        // guest already owns, even if a system modifier appeared later.
        if ((key.modifiers & N98ModSystem) && !held) continue;
        route = N98KeysConsumed;
        if ((key.phase == N98KeyDown && !held) || (key.phase == N98KeyUp && held)) {
            byte ^= mask;
            key.forward = true;
        }
    }
    return route;
}
