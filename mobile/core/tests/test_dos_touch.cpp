// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../../ios/runtime/HardwareKeyboard.h"
#include "../../../tools/dos_key_batch.h"
#include <cassert>
#include <vector>

struct Event { unsigned key; bool down; };
static unsigned deletes;
int main() {
    HardwareKeyboard keys;
    std::vector<Event> events;
    auto emit = [&](UsbKeys::Key k, unsigned, bool down) { events.push_back({k.vk, down}); };
    auto touch = [&](unsigned vk, bool down) {
        keys.change(HardwareKeyboard::touchUsage(vk), down, 0x409, true, false, emit,
                    []{ ++deletes; }, true);
    };
    auto take = [&](std::initializer_list<int> expected) {
        assert(DosKeyBatch::count(events, 8, true) == expected.size());
        for (int e : expected) {
            const auto first = events.front();
            assert(first.down == (e > 0) && first.key == unsigned(e > 0 ? e : -e));
            events.erase(events.begin());
        }
    };
    // Compare every standard typing, function and navigation position.
    for (unsigned u = 4; u <= 0x52; ++u) {
        if (u == 0x32) continue; // alternate backslash
        auto us = UsbKeys::Map(u, 0x409, true);
        assert(us.vk && HardwareKeyboard::touchUsage(us.vk) == u);
        for (auto lang : {0x409, 0x407, 0x804}) {
            HardwareKeyboard reference; UsbKeys::Key expected{};
            unsigned ascii = 0, count = 0;
            for (bool down : {true, false}) {
                reference.change(u, down, lang, true, false, [&](UsbKeys::Key k, unsigned ch, bool d) {
                    expected = k; ascii = ch; assert(d == down); ++count;
                });
                keys.change(HardwareKeyboard::touchUsage(us.vk), down, lang, true, false,
                    [&](UsbKeys::Key k, unsigned ch, bool d) {
                        assert(k.vk == expected.vk && k.scan == expected.scan &&
                               k.extended == expected.extended && ch == ascii && d == down);
                        ++count;
                    }, nullptr, true);
            }
            assert(count == 4);
        }
    }
    struct Position { unsigned vk, scan; bool extended; };
    for (auto p : {Position{17,0x1d,false}, {0xa3,0x1d,true}, {16,0x2a,false},
                   {161,0x36,false}, {18,0x38,false}, {20,0x3a,false}, {91,0x5b,true},
                   {13,0x1c,false}, {32,0x39,false}, {27,1,false}, {33,0x49,true},
                   {34,0x51,true}, {35,0x4f,true}, {36,0x47,true}, {37,0x4b,true},
                   {38,0x48,true}, {39,0x4d,true}, {40,0x50,true}}) {
        auto key = HardwareKeyboard::physicalKey(p.vk);
        assert(key.scan == p.scan && key.extended == p.extended);
    }
    touch(17,true); touch(17,false); touch(13,true); touch(13,false);
    take({0xa2}); take({-0xa2, 13}); take({-13});
    for (int i=0; i<2; ++i) { touch(27,true); touch(27,false); }
    assert(DosKeyBatch::count(events, 8, false) == 4);
    take({27}); take({-27}); take({27}); take({-27});
    touch(18,true); touch(0x73,true); touch(0x73,false); touch(18,false);
    take({0xa4, 0x73}); take({-0x73, -0xa4});
    touch(16,true); touch(17,true); touch('A',true); touch('A',true);
    touch('B',true); touch('A',false); touch(16,false);
    take({0xa0, 0xa2, 'A', 'B'}); take({-'A', -0xa0});
    assert(keys.pressed('B') && keys.pressed(0xa2) && !keys.pressed('A'));
    keys.release(emit); keys.release(emit);
    take({-'B', -0xa2});
    touch(17,true);
    keys.change(0xe0,true,0x409,true,false,emit);
    touch(17,false);
    assert(keys.pressed(0xa2));
    keys.change(0xe0,false,0x409,true,false,emit);
    take({0xa2}); take({-0xa2});
    touch(17,true); touch(18,true); touch(46,true); touch(46,false);
    keys.release(emit);
    assert(deletes == 1);
    take({0xa2,0xa4}); take({-0xa2,-0xa4});
    assert(events.empty());
    for (unsigned i = 'A'; i <= 'Z'; ++i) touch(i,true);
    assert(DosKeyBatch::count(events, 8, true) == 8);
}
