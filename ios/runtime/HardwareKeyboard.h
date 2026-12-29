// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "usb_keys.h"
#include "win98_keyboard_layouts.h"

// USB keyboard page (0x07). Hold the original mapping through key-up even
// when Num Lock or the active layout changes in the middle of a chord.
class HardwareKeyboard {
    UsbKeys::Key held[256]{};
    unsigned char byVirtualKey[256]{};
    bool systemDelete = false;

    static UsbKeys::Key map(unsigned usage, unsigned language, bool numLock) {
        switch (usage) {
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
    bool pressed(unsigned vk) const {
        return vk < 256 && byVirtualKey[vk] != 0;
    }

    template<class Send>
    void change(unsigned usage, bool down, unsigned language, bool numLock, bool capsLock,
                Send send, void (*ctrlAltDelete)() = nullptr) {
        // A hardware forward Delete uses the same system action as the
        // shortcut strip. Consume repeats and the matching break even if
        // the modifiers are released first. Backspace remains Backspace.
        if (usage == 0x4c && systemDelete) {
            if (!down) systemDelete = false;
            return;
        }
        if (usage >= 256 || bool(held[usage].vk) == down) return;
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
