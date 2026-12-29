// SPDX-License-Identifier: GPL-2.0-or-later
#include "gdi.h"
#include <cassert>
#include <cstdio>
#include <cstring>

// Draw a shadow and foreground over a transparent fill. Check the indices
// before a DirectDraw client reads them back or uses the fill as a color key.
static void checkText(Gdi::HDC dc, unsigned char (&bits)[32], unsigned ink, unsigned shadow)
{
    const unsigned fill = ink == 255 ? 254 : 255;
    std::memset(bits, fill, sizeof bits);
    assert(Gdi::SetBkMode(dc, Gdi::TRANSPARENT));
    assert(Gdi::SetTextColor(dc, 0) != ~0u);
    assert(Gdi::TextOutA(dc, 1, 1, "A", 1));
    assert(Gdi::SetTextColor(dc, 0xffffff) != ~0u);
    assert(Gdi::TextOutA(dc, 0, 0, "A", 1));
    for (unsigned i = 0; i < sizeof bits; ++i)
        assert(bits[i] == (i == 0 ? ink : i == 9 ? shadow : fill));
}

int main()
{
    // Synthetic FNT 2.0 with a single one-pixel glyph.
    unsigned char font[123] = {};
    font[1] = 2;
    font[2] = sizeof font;
    font[0x4a] = font[0x56] = font[0x58] = 1;
    font[0x5f] = font[0x60] = 'A';
    font[118] = 1;
    font[120] = 122;
    font[122] = 0x80;
    Gdi::SetDefaultFont(font, sizeof font);
    Gdi::SetDisplayCaps(640, 400, 8);
    unsigned char first[32], second[32];
    const DibEng::Bitmap a{first, 8, 4, 8, 8}, b{second, 8, 4, 8, 8};
    unsigned colors[256] = {};
    colors[15] = 0xfcfcfc;
    colors[255] = 0x6c5864;
    constexpr auto local = Gdi::SurfacePalette::Local;
    const auto dc = Gdi::CreateSurfaceDC(a, colors, 256, false, local);
    assert(dc);
    checkText(dc, first, 15, 0);

    // The display can change independently while the offscreen DC is held.
    unsigned display[256] = {};
    display[255] = 0xffffff;
    Gdi::SetDisplayColors(display, 256);
    checkText(dc, first, 15, 0);

    // Index 255 is still valid ink when the local table actually puts white there.
    const unsigned white = 0xffffff;
    assert(Gdi::SetSurfaceColors(dc, 255, 1, &white));
    checkText(dc, first, 255, 0);
    assert(Gdi::SetSurfaceColors(dc, 255, 1, &colors[255]));
    checkText(dc, first, 15, 0);

    // A cached DC may next point to a different surface, then the screen.
    for (auto &color : colors) color = 0x808080;
    colors[42] = 0xffffff;
    colors[93] = 0;
    assert(Gdi::ResizeSurfaceDC(dc, b, colors, 256, local));
    checkText(dc, second, 42, 93);
    assert(first[0] == 15 && first[9] == 0);
    assert(Gdi::ResizeSurfaceDC(dc, a, colors, 256));
    checkText(dc, first, 255, 0);
    assert(Gdi::DeleteDC(dc));
    Gdi::SetDefaultFont(nullptr, 0);
    Gdi::EndSession();
    std::puts("Indexed surface text, shadow, display palette and DC reuse passed");
}
