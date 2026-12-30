// SPDX-License-Identifier: GPL-2.0-or-later
#include "../HeldArrows.h"
#include <cassert>
#include <vector>

int main() {
    using namespace std::chrono_literals;
    using Events = std::vector<int>;
    HeldArrows keys;
    Events edges;
    const auto at = std::chrono::steady_clock::time_point{};
    auto send = [&](unsigned vk, bool down) { edges.push_back(down ? int(vk) : -int(vk)); };
    keys.change(38, true, true, at, send);
    keys.change(38, true, true, at + 10ms, send);
    for (auto t = 0ms; t < 3s; t += 5ms) {
        keys.poll(at + t, send);
        assert(keys.active(38) && !keys.waiting());
    }
    assert(edges == Events{38});
    keys.change(39, true, true, at + 3s, send);
    keys.change(38, false, true, at + 3010ms, send);
    assert(!keys.active(38) && keys.active(39));
    keys.change(39, false, true, at + 3020ms, send);
    assert(keys.waiting() && keys.active(39));
    keys.poll(at + 3100ms, send);
    assert(!keys.waiting() && (edges == Events{38, 39, -38, -39}));
    // A new direction drains outstanding taps, never real simultaneous holds.
    edges.clear();
    for (unsigned vk : {37u, 40u, 40u}) {
        keys.change(vk, true, true, at, send);
        keys.change(vk, false, true, at, send);
    }
    keys.release(send);
    keys.poll(at + 10s, send);
    assert((edges == Events{37, -37, 40, -40, 40, -40}));
    edges.clear();
    keys.change(40, true, false, at, send);
    keys.change(40, false, false, at, send);
    assert(!keys.waiting() && (edges == Events{40, -40}));
    keys.change(0, true, false, at, send);
    keys.change(41, true, true, at, send);
    keys.release(send);
    assert(edges.size() == 2);
}
