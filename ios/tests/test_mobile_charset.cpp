// SPDX-License-Identifier: GPL-2.0-or-later
// A mixed glyph map must not change the ANSI code page of an ordinary
// Chinese installation or take precedence over a genuine Big5 table.
#include "win98_ansi.h"
#include "win98_text_profile.h"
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
    using namespace Win98Text;
    const unsigned char big[] = {0xa4, 0xa4, 0xa4, 0xe5};
    const unsigned char kana[] = {0xbc, 0xde, 0xac, 0xdd, 0xcc, 0xdf, 0x97, 0xcd};
    assert(ForImage(nullptr) == Profile::System);
    assert(ForImage(R"(C:\other\ft.exe)") == Profile::System);
    assert(ForImage(R"(C:\Elemarts\FT.exe)") == Profile::Big5WithSjis);
    assert(RunPage(0, big, sizeof big) == 936);
    active = ForImage(R"(d:\ELEMARTS\FT.EXE)");
    assert(RunPage(0, big, sizeof big) == 950);
    assert(RunPage(0, big, 3) == 936);
    assert(RunPage(134, big, sizeof big) == 936);
    assert(RunPage(128, big, sizeof big) == 932);
    assert(RunPage(136, kana, sizeof kana) == 950); // CP932 unavailable
    assert(Glyph(950, Win98Ansi::big5, 0x8140) == 0x3000);
    assert(Glyph(950, Win98Ansi::big5, 0x8142) == 0x3002);
    assert(Glyph(950, Win98Ansi::big5, 0x8148) == 0xff1f);
    assert(Glyph(950, Win98Ansi::big5, 0x8149) == 0xff01);
    assert(Glyph(950, Win98Ansi::big5, 0x9242) == 0x9054);
    assert(Glyph(950, Win98Ansi::big5, 0xa4a4) == 0x4e2d);
    map(0xe5, 0xf7aa);
    assert(RunPage(0, big, sizeof big) == 936); // localized driver label
    assert(RunPage(136, big, sizeof big) == 950);
    word(base + 0x97 * 2, 256);
    map(0xcd, 0x529b);
    Win98Ansi::sjis = {bytes, sizeof bytes};
    assert(RunPage(136, kana, sizeof kana) == 932);
    active = ForImage(R"(C:\WINDOWS\EXPLORER.EXE)");
    assert(RunPage(136, kana, sizeof kana) == 950);
    assert(Glyph(950, Win98Ansi::big5, 0x8140) == Win98Ansi::big5.Wide(0x8140));
    assert(Win98Ansi::chinesePage == 936 && Win98Ansi::Page(936) == &Win98Ansi::dbcs);
    Win98Ansi::sjis = {};
    Win98Ansi::chinesePage = 950;
    Win98Ansi::big5 = {};
    assert(Win98Ansi::CharsetPage(136) == 950 && Win98Ansi::Page(950) == &Win98Ansi::dbcs);
    assert(Win98Ansi::CharsetPage(134) == 936 && !Win98Ansi::Page(936));
    std::puts("Mobile charset selection OK");
}
