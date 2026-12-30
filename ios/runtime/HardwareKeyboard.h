// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "usb_keys.h"
#include "win98_keyboard_layouts.h"

// USB keyboard page (0x07). Hold the original mapping through key-up even
// when Num Lock or the active layout changes in the middle of a chord.
class HardwareKeyboard {
    UsbKeys::Key held[256]{};
    unsigned char byVirtualKey[256]{};
    unsigned char sources[256]{}; // hardware and touch may hold the same key
    bool systemDelete = false;

    static UsbKeys::Key map(unsigned usage, unsigned language, bool numLock) {
        switch (usage) {
        case 0xe3: return {0x5b, 0x5b, true};
        case 0xe7: return {0x5c, 0x5c, true};
        case 0xe0: return {0xa2, 0x1d, false}; // left Ctrl
        case 0xe1: return {0xa0, 0x2a, false};
        case 0xe2: return {0xa4, 0x38, false};
        case 0xe4: return {0xa3, 0x1d, true};  // right Ctrl
        case 0xe5: return {0xa1, 0x36, false};
        case 0xe6: return {0xa5, 0x38, true};
        default: return UsbKeys::Map(usage, language, numLock);
        }
    }

    // RawKey also feeds console programs that consume the ASCII byte. Do
    // not advance the guest's shared dead-key state before TranslateMessage.
    unsigned character(UsbKeys::Key key, unsigned language, bool capsLock) const {
        using namespace Win98KeyboardTranslate;
        const auto *layout = FindLayout(language);
        if (!layout || held[0xe0].vk || held[0xe4].vk || key.vk == 27) return 0;
        unsigned char state[256]{}, result[2]{};
        if (held[0xe1].vk || held[0xe5].vk) state[0x10] = 0x80;
        state[0x14] = capsLock;
        Pending pending{};
        return ToAscii(*layout, pending, key.vk, key.scan, state, 0, result) == 1 ? result[0] : 0;
    }

public:
    // Flutter labels refer to US key positions. Resolve once to a USB
    // position, then apply the guest layout just like a physical keyboard.
    static unsigned touchUsage(unsigned vk) {
        switch (vk) {
        case 0x10: case 0xa0: return 0xe1;
        case 0x11: case 0xa2: return 0xe0;
        case 0x12: case 0xa4: return 0xe2;
        case 0xa1: return 0xe5;
        case 0xa3: return 0xe4;
        case 0xa5: return 0xe6;
        case 0x5b: return 0xe3;
        case 0x5c: return 0xe7;
        }
        if (vk && vk < 256)
            for (unsigned usage = 4; usage < 128; ++usage)
                if (UsbKeys::Map(usage, 0x0409, true).vk == vk) return usage;
        return 0;
    }
    static UsbKeys::Key physicalKey(unsigned vk) {
        return map(touchUsage(vk), 0x0409, true);
    }

    bool pressed(unsigned vk) const {
        return vk < 256 && byVirtualKey[vk] != 0;
    }

    template<class Send>
    void change(unsigned usage, bool down, unsigned language, bool numLock, bool capsLock,
                Send send, void (*ctrlAltDelete)() = nullptr, bool touch = false) {
        // Leave physical Command to the host. The on-screen Win key is explicit.
        if (!usage || usage >= 256 || (!touch && (usage == 0xe3 || usage == 0xe7))) return;
        auto &owners = sources[usage];
        const unsigned char source = touch ? 2 : 1;
        if (down) {
            if (owners & source) return;
            if (!owners && !map(usage, language, numLock).vk) return;
            owners |= source;
            if (owners != source) return;
        } else {
            if (!(owners & source)) return;
            owners &= ~source;
            if (owners) return;
        }
        // A hardware forward Delete uses the same system action as the
        // shortcut strip. Consume repeats and the matching break even if
        // the modifiers are released first. Backspace remains Backspace.
        if (usage == 0x4c && systemDelete) {
            if (!down) systemDelete = false;
            return;
        }
        if (usage == 0x4c && down && ctrlAltDelete &&
            (pressed(0xa2) || pressed(0xa3)) && (pressed(0xa4) || pressed(0xa5))) {
            systemDelete = true;
            ctrlAltDelete();
            return;
        }
        const auto key = down ? map(usage, language, numLock) : held[usage];
        if (!key.vk) return;
        held[usage] = down ? key : UsbKeys::Key{};
        if (down) ++byVirtualKey[key.vk];
        else --byVirtualKey[key.vk];
        send(key, down ? character(key, language, capsLock) : 0, down);
    }

    template<class Send>
    void release(Send send) {
        systemDelete = false;
        for (auto &owner : sources) owner = 0;
        // Release regular keys before modifiers.
        for (auto &key : held) {
            if (key.vk) {
                byVirtualKey[key.vk] = 0;
                send(key, 0, false);
            }
            key = {};
        }
    }
};
