// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise the DOS text overlay without a Windows installation or host fonts.
#include "dos_vm_dbcs.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

namespace {
constexpr unsigned untouched = 0x12345678;
unsigned calls, lastSize, lastCode;

bool raster(unsigned unicode, unsigned size, DibDbcs::Glyph &out)
{
    assert(size && size <= DibDbcs::Limit);
    ++calls;
    lastSize = size;
    lastCode = unicode;
    if (unicode == 0x2603) return false;
    out = {};
    for (unsigned i = 0; i < size; ++i)
        out.Set(unicode == 0x6587 ? size - 1 - i : i, i);
    return true;
}

// Synthetic Win98 NLS table 4. Each lead byte points to a row in words.
void installTable()
{
    static unsigned char bytes[32 + 8 * 512]{};
    const auto word = [](unsigned at, unsigned value) {
        bytes[at] = value & 255;
        bytes[at + 1] = value >> 8;
    };
    word(16, 16);
    const auto map = [&](unsigned row, unsigned code, unsigned wide) {
        word(32 + 2 * (code >> 8), row * 256);
        word(32 + row * 512 + 2 * (code & 255), wide);
    };
    map(1, 0xd6d0, 0x4e2d); // 中
    map(2, 0xcec4, 0x6587); // 文
    map(3, 0xc4c4, 0x54ea);
    map(4, 0xcdcd, 0x5c6f);
    map(5, 0xdbdb, 0x5000);
    map(6, 0x8140, '?');
    map(6, 0x8141, 0xfffd);
    map(6, 0x8142, 0xffff);
    map(6, 0x8143, 0x2603); // missing glyph
    map(6, 0x817f, 0x4e2d); // invalid trail even with a table entry
    map(7, 0xa4a4, 0x4e2d); // Big5 中
    Win98Ansi::dbcs = {bytes, sizeof bytes};
    Win98Ansi::chinesePage = 936;
}
}

int main()
{
    using DosVmDbcs::Draw;
    const unsigned short text[] = {0x0741, 0x9ed6, 0x9ed0, 0x42ce, 0x42c4, 0x075a};
    std::vector<unsigned> pixels(12 * 4, untouched);
    DibDbcs::rasterize = raster;
    Draw(text, 6, 1, pixels.data(), 12, 4);
    assert(!calls && std::count(pixels.begin(), pixels.end(), untouched) == 48);
    installTable();
    DibDbcs::rasterize = nullptr;
    Draw(text, 6, 1, pixels.data(), 12, 4);
    assert(!calls && std::count(pixels.begin(), pixels.end(), untouched) == 48);
    DibDbcs::rasterize = raster;
    Draw(text, 6, 1, pixels.data(), 12, 4);
    assert(calls == 2 && lastCode == 0x6587 && lastSize == 4);
    for (unsigned y = 0; y < 4; ++y)
        for (unsigned x = 0; x < 12; ++x) {
            unsigned expected = untouched;
            if (x >= 2 && x < 6) expected = x - 2 == y ? 0xffff55 : 0x0000aa;
            if (x >= 6 && x < 10) expected = 9 - x == y ? 0x00aa00 : 0xaa0000;
            assert(pixels[y * 12 + x] == expected);
        }

    // The two halves wrap from a 3x5 cell to a 4x4 cell. The 4x4 glyph
    // starts one pixel into the pair, with its final two rows on the next line.
    const unsigned short wrapped[] = {0, 0, 0, 0x07d6, 0x07d0, 0, 0, 0};
    pixels.assign(13 * 9 + 2, untouched);
    Draw(wrapped, 4, 2, pixels.data() + 1, 13, 9);
    assert(calls == 3 && lastCode == 0x4e2d && lastSize == 4);
    assert(pixels.front() == untouched && pixels.back() == untouched);
    for (unsigned y = 0; y < 9; ++y)
        for (unsigned x = 0; x < 13; ++x) {
            unsigned expected = untouched;
            if (y < 5 && x >= 10) expected = x == 11 + y ? 0xaaaaaa : 0;
            if (y >= 5 && x < 4) expected = y == 7 + x ? 0xaaaaaa : 0;
            assert(pixels[1 + y * 13 + x] == expected);
        }

    // Keep CP437 rules and blocks, unmatched attributes, invalid trails,
    // undefined mappings, missing glyphs and a final lone lead unchanged.
    const unsigned short keep[] = {
        0x07c4, 0x07c4, 0x07c4, 0x07c4, 0x07cd, 0x07cd, 0x07cd, 0x07db, 0x07db, 0x07db,
        0x07d6, 0x08d0, 0x0781, 0x077f, 0x0781, 0x0740, 0x0781, 0x0741, 0x0781, 0x0742,
        0x0781, 0x0743, 0x0781, 0x0744, 0x07d6};
    pixels.assign(50 * 4, untouched);
    Draw(keep, 25, 1, pixels.data(), 50, 4);
    assert(calls == 4 && lastCode == 0x2603);
    assert(std::count(pixels.begin(), pixels.end(), untouched) == 200);

    // Prefer the DOS face at both window and full-screen sizes. A glyph
    // missing from that face alone still uses the ordinary GDI provider.
    DosVmDbcs::rasterize = [](unsigned code, unsigned, DibDbcs::Glyph &g) {
        if (code != 0x4e2d) return false;
        g = {};
        g.Set(0, 1);
        return true;
    };
    for (unsigned size : {12u, 30u}) {
        const unsigned before = calls;
        pixels.assign(2 * size * size, untouched);
        Draw(text + 1, 4, 1, pixels.data(), 2 * size, size);
        assert(calls == before + 1 && lastCode == 0x6587 && lastSize == size);
        assert(pixels[0] == 0x0000aa && pixels[2 * size] == 0xffff55);
        assert(pixels[2 * size - 1] == 0x00aa00 && pixels[size] == 0xaa0000);
        assert(DibDbcs::rasterize == raster);
    }
    // Project the same em into fractional cells. The last ASCII cell
    // and the VGA cursor painted over the first character must survive.
    DosVmDbcs::rasterize = [](unsigned code, unsigned size, DibDbcs::Glyph &g) {
        assert(size == 20);
        assert(code == 'W' || code == '1' || code == 0x4e2d);
        g = {};
        g.Set(0, 16);
        return true;
    };
    const unsigned short grid[] = {0x0757, 0x07d6, 0x07d0, 0x07d6, 0x07d0, 0x0720, 0x07b3, 0x0731};
    pixels.assign(82 * 24, untouched);
    std::fill_n(pixels.begin() + 22 * 82, 11, 0xaaaaaa);
    Draw(grid, 8, 1, pixels.data(), 82, 24, 0);
    for (unsigned x : {0u, 11u, 31u, 72u})
        assert(pixels[18 * 82 + x] == 0xaaaaaa);
    assert(pixels[22 * 82 + 5] == 0xaaaaaa);
    assert(pixels[22 * 82 + 40] == 0);
    assert(pixels[18 * 82 + 52] == untouched && pixels[18 * 82 + 62] == untouched);
    DosVmDbcs::rasterize = nullptr;

    Win98Ansi::chinesePage = 950;
    const unsigned short big5[] = {0x07a4, 0x07a4};
    pixels.assign(132 * 132, untouched);
    Draw(big5, 2, 1, pixels.data(), 132, 132);
    assert(calls == 7 && lastCode == 0x4e2d && lastSize == DibDbcs::Limit);
    assert(pixels.front() == 0 && pixels.back() == 0);
    assert(pixels[2 * 132 + 2] == 0xaaaaaa && pixels[129 * 132 + 129] == 0xaaaaaa);
    Draw(big5, 2, 0, pixels.data(), 132, 132);
    Draw(big5, 2, 1, pixels.data(), 1, 1);
    Draw(big5, 80, 61, pixels.data(), 132, 132);
    assert(calls == 7);
    std::puts("DOS Chinese cells, wrapped glyphs, attributes, borders and fallback passed");
}
