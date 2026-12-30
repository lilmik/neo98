// SPDX-License-Identifier: GPL-2.0-or-later
#include "../DosTouchKeys.h"
#include "../../../tools/dos_key_batch.h"
#include <cassert>
#include <vector>

struct Event { unsigned key; bool down; };
int main() {
    DosTouchKeys keys;
    std::vector<Event> events;
    auto emit = [&](unsigned vk, bool down) { events.push_back({vk, down}); };
    auto take = [&](std::initializer_list<int> expected) {
        assert(DosKeyBatch::count(events, 8, true) == expected.size());
        for (int e : expected) {
            const auto first = events.front();
            assert(first.down == (e > 0) && first.key == unsigned(e > 0 ? e : -e));
            events.erase(events.begin());
        }
    };
    keys.press(27, 0, emit);
    keys.release(27, emit);
    keys.press(27, 0, emit);
    keys.release(27, emit);
    assert(DosKeyBatch::count(events, 8, false) == 4); // prompt typing
    take({27}); take({-27}); take({27}); take({-27});
    keys.press(0x73, 4, emit);
    keys.release(0x73, emit);
    take({0xa4, 0x73}); take({-0x73, -0xa4});
    keys.press('A', 3, emit);
    keys.press('A', 3, emit);
    keys.press('B', 2, emit);
    keys.release('A', emit);
    take({0xa0, 0xa2, 'A', 'B'}); take({-'A', -0xa0});
    assert(keys.held('B') && keys.held(0xa2) && !keys.held('A'));
    keys.clear(emit); keys.clear(emit);
    take({-'B', -0xa2});
    for (unsigned i = 'A'; i <= 'Z'; ++i) keys.press(i, 0, emit);
    assert(DosKeyBatch::count(events, 8, true) == 8);
}
