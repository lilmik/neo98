// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <chrono>

// One independent contact per arrow. A polling game can miss a very quick
// tap between frames. Preserve only that initial pulse, never cycle a held
// key, and break the pulse before a new tap or a direction change.
class HeldArrows {
    using Time = std::chrono::steady_clock::time_point;
    struct Key {
        bool active = false, finger = false;
        Time earliestUp{};
    } keys[4]{};
    bool pending = false;

public:
    bool active(unsigned vk) const { return vk >= 37 && vk <= 40 && keys[vk - 37].active; }
    bool waiting() const { return pending; }

    template<class Emit>
    void poll(Time now, Emit emit) {
        if (!pending) return;
        pending = false;
        for (unsigned i = 0; i != 4; ++i) {
            auto &key = keys[i];
            if (!key.active || key.finger) continue;
            if (now < key.earliestUp) {
                pending = true;
            } else {
                key = {};
                emit(i + 37, false);
            }
        }
    }

    template<class Emit>
    void change(unsigned vk, bool down, bool polling, Time now, Emit emit) {
        if (vk < 37 || vk > 40) return;
        auto &key = keys[vk - 37];
        if (down == key.finger) return;
        if (down) {
            poll(Time::max(), emit);
            key = {true, true, polling ? now + std::chrono::milliseconds(100) : now};
            emit(vk, true);
        } else {
            key.finger = false;
            pending = true;
            poll(now, emit);
        }
    }

    template<class Emit>
    void release(Emit emit) {
        for (unsigned i = 0; i != 4; ++i) {
            if (keys[i].active) emit(i + 37, false);
            keys[i] = {};
        }
        pending = false;
    }
};
