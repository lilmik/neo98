// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "sound.h"
#include <algorithm>

// Keep the balance set by Win98's Volume Control, including through zero.
// The low and high words are independent 16-bit left and right levels.
class VolumeKeys {
    unsigned balance = 0xffffffffu;
    unsigned last = 0;
    static unsigned peak(unsigned pair) {
        return std::max(pair & 0xffffu, pair >> 16);
    }

public:
    static int percent(unsigned pair) {
        return int((peak(pair) * 100 + 32767) / 65535);
    }

    bool press(Sound::Mixer &mixer, unsigned key) {
        if (key == 0xad) {
            mixer.SetMasterMute(!mixer.MasterMute());
            return true;
        }
        if (key != 0xae && key != 0xaf) return false;
        const unsigned pair = mixer.MasterVolume();
        if (pair && pair != last) balance = pair;
        const int level = std::clamp(percent(pair) + (key == 0xaf ? 5 : -5), 0, 100);
        const unsigned target = (level * 65535u + 50) / 100;
        const unsigned base = peak(balance);
        auto scale = [=](unsigned channel) {
            return (channel * target + base / 2) / base;
        };
        last = scale(balance & 0xffffu) | (scale(balance >> 16) << 16);
        if (last == pair) return false;
        mixer.SetMasterVolume(last);
        return true;
    }
};
