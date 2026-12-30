// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Independent contacts, with left-side modifiers shared across chords. A key
// stays down until the last source releases it (hardware is tracked separately).
class DosTouchKeys {
    unsigned char contacts[256]{};
    unsigned refs[256]{};
    static constexpr unsigned modifiers[] = {0xa0, 0xa2, 0xa4, 0x5b};
public:
    bool held(unsigned vk) const { return vk < 256 && refs[vk]; }

    template<class Emit>
    void press(unsigned vk, unsigned flags, Emit emit) {
        if (!vk || vk >= 256 || contacts[vk]) return;
        contacts[vk] = 0x10 | (flags & 15);
        for (unsigned i = 0; i < 4; ++i)
            if ((flags & (1u << i)) && !refs[modifiers[i]]++) emit(modifiers[i], true);
        if (!refs[vk]++) emit(vk, true);
    }

    template<class Emit>
    void release(unsigned vk, Emit emit) {
        if (vk >= 256 || !contacts[vk]) return;
        const auto flags = contacts[vk];
        contacts[vk] = 0;
        if (!--refs[vk]) emit(vk, false);
        for (int i = 3; i >= 0; --i)
            if ((flags & (1u << i)) && !--refs[modifiers[i]]) emit(modifiers[i], false);
    }

    template<class Emit>
    void clear(Emit emit) {
        for (unsigned vk = 1; vk < 256; ++vk) release(vk, emit);
    }
};
