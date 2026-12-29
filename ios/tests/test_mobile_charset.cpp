// SPDX-License-Identifier: GPL-2.0-or-later
// A mixed glyph map must not change the ANSI code page of an ordinary
// Chinese installation or take precedence over a genuine Big5 table.
#include "win98_ansi.h"
#include <cassert>
#include <cstdio>

int main()
{
    unsigned char bytes[1100]{};
    auto word = [&](unsigned offset, unsigned value) {
        bytes[offset] = value & 255;
        bytes[offset+1] = value >> 8;
    };
    word(16, 16);
    const unsigned base = 32;
    word(base + 0xa4 * 2, 256);
    auto map = [&](unsigned trail, unsigned value) { word(base + (256 + trail) * 2, value); };
    map(0xa4, 0x3044); // ordinary GBK
    Win98Ansi::dbcs = {bytes, sizeof bytes};
    Win98Ansi::chinesePage = 936;
    assert(Win98Ansi::CharsetPage(136) == 950 && !Win98Ansi::Page(950));
    map(0xa4, 0x4e2d);
    assert(Win98Ansi::CharsetPage(136) == 950);
    map(0xe5, 0x6587);
    assert(Win98Ansi::CharsetPage(136) == 936);
    assert(Win98Ansi::CharsetPage(128) == 932 && !Win98Ansi::Page(932));
    assert(Win98Ansi::CharsetPage(134) == 936 && !Win98Ansi::Page(950));
    Win98Ansi::big5 = {bytes, sizeof bytes};
    assert(Win98Ansi::CharsetPage(136) == 950 && Win98Ansi::Page(950) == &Win98Ansi::big5);
    Win98Ansi::chinesePage = 950;
    Win98Ansi::big5 = {};
    assert(Win98Ansi::CharsetPage(136) == 950 && Win98Ansi::Page(950) == &Win98Ansi::dbcs);
    assert(Win98Ansi::CharsetPage(134) == 936 && !Win98Ansi::Page(936));
    std::puts("Mobile charset selection OK");
}
