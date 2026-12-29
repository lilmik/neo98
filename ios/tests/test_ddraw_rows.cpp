// SPDX-License-Identifier: GPL-2.0-or-later
#include "ddraw_keyed_row.h"
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>

// Independent byte-at-a-time oracle, including guards, odd starting offsets,
// ranges that extend past the texel and vector tails.
template <typename Pixel>
static unsigned exercise(std::mt19937 &random) {
    constexpr unsigned bytes = sizeof(Pixel);
    constexpr unsigned last = Pixel(-1);
    const unsigned ranges[][2] = {
        {0, 0}, {1, 7}, {last, last}, {0, last}, {last / 2, ~0u}, {last - 1, last},
        {last == ~0u ? 42u : last + 1u, ~0u}, {0x80000000u, 0x80000001u},
    };
    unsigned cases = 0;
    for (unsigned width = 0; width <= 259; ++width) {
        for (const auto &range : ranges) {
            const unsigned left = 1 + random() % 17, start = 1 + random() % 17;
            std::vector<unsigned char> target(width * bytes + 35), source(target.size());
            for (auto &v : target) v = random();
            for (auto &v : source) v = random();
            auto expected = target;
            for (unsigned x = 0; x < width; ++x) {
                auto *s = source.data() + start + x * bytes;
                if (x % 5 < 2)
                    for (unsigned i = 0; i < bytes; ++i)
                        s[i] = range[x % 5] >> (8 * i);
                unsigned color = 0;
                for (unsigned i = 0; i < bytes; ++i) color |= unsigned(s[i]) << (8 * i);
                if (color < range[0] || color > range[1])
                    for (unsigned i = 0; i < bytes; ++i) expected[left + x * bytes + i] = s[i];
            }
            DirectDrawRows::CopyKeyed<Pixel>(target.data() + left, source.data() + start,
                                             int(width), range[0], range[1]);
            assert(target == expected);
            ++cases;
        }
    }
    return cases;
}

int main() {
    std::mt19937 random(98);
    unsigned cases = exercise<uint8_t>(random);
    cases += exercise<uint16_t>(random);
    cases += exercise<uint32_t>(random);
    std::printf("DirectDraw keyed rows matched %u cases including unaligned pixels and guard bytes\n", cases);
}
