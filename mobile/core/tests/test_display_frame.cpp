// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef NEO98_RUNTIME_CONTENT
#define NEO98_RUNTIME_CONTENT 1
#endif
#include "../DisplayFrame.h"
#include <cassert>
#include <climits>
#include <cstdio>
#include <initializer_list>

using namespace N98Display;

int main() {
    unsigned char pixels[4096]{};
    Frame frame;
    assert(!frame.Valid());
    for (const auto depth : {8, 16, 24, 32}) {
        frame.surface = {pixels, 13, 9, 13 * depth / 8 + 5, depth};
        assert(frame.Valid());
        const Layout layout(frame);
        assert(layout.depth == unsigned(depth) && layout.stride == unsigned(frame.surface.stride));
        frame.surface.stride -= 6;
        assert(!frame.Valid());
    }
    frame.surface = {pixels, 4096, 4096, 4096 * 4, 32};
    assert(frame.Valid());
    frame.surface.width = 4097;
    assert(!frame.Valid());
    frame.surface.width = 4096;
    frame.surface.depth = INT_MAX;
    assert(!frame.Valid());
    frame.surface.depth = 32;
    frame.surface.stride = INT_MAX;
    assert(!frame.Valid());

    frame.surface = {pixels, 64, 64, 64, 8};
    frame.resident = true;
    assert(!frame.Valid());
    frame.resident = false;
    const Layout grayscale(frame);
    unsigned colors[256];
    for (unsigned i = 0; i < 256; ++i) {
        assert(grayscale.palette[i] == i * 0x010101);
        colors[i] = i * 0xf123;
    }
    for (unsigned i = 0; i < 20; ++i) {
        assert(!grayscale.system[i]);
        Win98GdiPalette::DefaultColors[i] = 0xab8100 + i;
    }
    frame.surface.colors = colors;
    frame.systemDialog = {4, 3, 48, 58};
    const Layout indexed(frame);
    assert(indexed.x0 == 4 && indexed.y0 == 3 && indexed.x1 == 48 && indexed.y1 == 58);
    for (unsigned i = 0; i < 256; ++i) assert(indexed.palette[i] == colors[i]);
    for (unsigned i = 0; i < 20; ++i) assert(indexed.system[i] == (i << 16 | 0x81ab));
    colors[17] = 0x654321;
    assert(Layout(frame).palette[17] != indexed.palette[17]);

    frame.surface = {pixels, 32, 32, 128, 32};
    assert(!TextureKey(frame, 7).Reuses(TextureKey(frame, 7), true));
    frame.resident = true;
    assert(!TextureKey(frame, 0).Reuses(TextureKey(frame, 0), true));
    const TextureKey fullColor(frame, 7);
    frame.surface.depth = 16;
    assert(frame.Valid() && !TextureKey(frame, 7).Reuses(fullColor, true));
    frame.surface.depth = 24;
    assert(!frame.Valid());
    frame.surface.depth = 32;
    assert(frame.pointer.Matches(nullptr, 0));
    unsigned mask[] = {0, 0xffffff, 0xffffff, 0, 0xffffff, 0};
    unsigned color[] = {0x123456, 0, 0xffffff, 0xabcd, 0, 0xef};
    frame.pointer = {-1, 31, 3, 2, mask, nullptr};
    assert(!frame.Valid());
    frame.pointer.color = color;
    frame.pointer.width = 129;
    assert(!frame.Valid());
    frame.pointer.width = 3;
    assert(frame.Valid());
    const Layout cursor(frame);
    assert(cursor.left == -1 && cursor.top == 31 && cursor.width == 3 && cursor.height == 2);
    unsigned planes[12]{};
    const auto &p = frame.pointer;
    assert(p.Bytes() == sizeof planes);
    p.Write(planes);
    assert(!p.Matches(nullptr, sizeof planes) && !p.Matches(planes, sizeof planes - 1));
    assert(p.Matches(planes, sizeof planes));
    const TextureKey last(frame, 7);
    const auto reuse = [&] { return TextureKey(frame, 7).Reuses(last, p.Matches(planes, sizeof planes)); };
    assert(reuse());
    assert(!TextureKey(frame, 8).Reuses(last, true));
    assert(!last.Reuses({}, true));
    mask[5] ^= 1;
    assert(!reuse());
    mask[5] ^= 1;
    color[1] ^= 1;
    assert(!reuse());
    color[1] ^= 1;
    frame.pointer.x++;
    assert(!reuse());
    frame.pointer.x--;
    frame.surface.width--;
    assert(!reuse());
    frame.surface.width++;
    assert(reuse());
    frame.pointer = {-1, 31, 2, 3, mask, color};
    assert(!reuse());
    frame.pointer = {};
    assert(!reuse());
    // A failed cursor lookup can leave an otherwise valid resident frame.
    // Resolve just that frame from USER and keep the next fast path intact.
    Frame direct;
    direct.surface = {pixels, 8, 8, 16, 16, colors};
    direct.screen = direct.resident = true;
    direct.systemDialog = {1, 1, 4, 4};
    direct.pointer = {0, 0, 2, 3, mask, color};
    int calls = 0;
    const auto compose = [&](int &w, int &h) {
        ++calls;
        w = 8; h = 8;
        return pixels + 128;
    };
    frame = direct;
    assert(frame.Valid() && frame.Resolve(false, compose));
    assert(calls == 1 && frame.Valid() && frame.surface.bits == pixels + 128);
    assert(frame.surface.depth == 32 && frame.surface.stride == 32 && !frame.surface.colors);
    assert(!frame.resident && !frame.screen && !frame.pointer.mask && !frame.systemDialog.right);
    frame = direct;
    frame.pointer.width = 129;
    assert(frame.Resolve(true, compose) && calls == 2 && frame.Valid() && !frame.pointer.width);
    frame = direct;
    assert(frame.Resolve(true, compose) && calls == 2 && frame.resident && frame.pointer.mask == mask);
    assert(!frame.Resolve(false, [&](int &w, int &h) { w = INT_MAX; h = 1; return pixels; }));
    assert(!frame.Valid());
    assert(!frame.Resolve(false, [](int &w, int &h) -> const uint8_t * { w = h = 1; return nullptr; }));
    std::puts("Display frame validation, indexed dialogs, cursor planes and texture reuse passed");
}
