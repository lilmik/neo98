// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// One monochrome full-width glyph. The provider owns its font file and cache.
// Ink is copied into this small value so the DIB code never retains a host pointer.
namespace DibDbcs {
constexpr unsigned Limit = 128;
struct Glyph {
    unsigned char bits[Limit][Limit / 8];
    bool Ink(unsigned x, unsigned y) const { return bits[y][x / 8] & (0x80 >> (x & 7)); }
    void Set(unsigned x, unsigned y) { bits[y][x / 8] |= 0x80 >> (x & 7); }
};
using Rasterize = bool (*)(unsigned unicode, unsigned pixels, Glyph &out);
inline Rasterize rasterize = nullptr;
}
