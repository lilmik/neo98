// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../src/win98_display_modes.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace N98Display {
using Completion = void (*)(void *, int);
// A temporarily unavailable native queue must not be acquired by the CPU.
// Fallback, in contrast, authorizes Map on this target immediately.
enum Result { Retry = -2, Fallback = -1, Unchanged = 0, Ready = 1, Submitted = 2 };

struct Pointer {
    int x = 0, y = 0;
    unsigned width = 0, height = 0;
    const unsigned *mask = nullptr, *color = nullptr;

    // Two contiguous AND/XOR planes. Compare the mapped GPU buffer itself,
    // since a cursor may change its pixels in place without changing shape.
    size_t Bytes() const { return size_t(width) * height * sizeof(unsigned) * 2; }
    bool Matches(const void *planes, size_t length) const {
        const auto n = Bytes() / 2;
        return !n || (planes && length == n * 2 && !std::memcmp(planes, mask, n) &&
                      !std::memcmp(static_cast<const unsigned char *>(planes) + n, color, n));
    }
    void Write(void *planes) const {
        const auto n = Bytes() / 2;
        if (!n) return;
        std::memcpy(planes, mask, n);
        std::memcpy(static_cast<unsigned char *>(planes) + n, color, n);
    }
};

// Borrowed until Present returns. A resident surface may contain stale CPU
// bytes. If its GPU view is unavailable, request the synchronized fallback.
struct Frame {
    Win98DisplayModes::Surface surface{};
    Pointer pointer{};
    bool resident = false;  // A live DirectDraw scanout, BGRA32 or X1RGB555.
    bool screen = false;    // USER calls ReleaseScreen before freeing this allocation.
    struct { int left = 0, top = 0, right = 0, bottom = 0; } systemDialog;

    bool Valid() const {
        const auto &s = surface;
        const auto &p = pointer;
        return s.bits && s.width >= 1 && s.width <= 4096 && s.height >= 1 && s.height <= 4096 &&
               (s.depth == 8 || s.depth == 16 || s.depth == 24 || s.depth == 32) &&
               (!resident || s.depth == 32 || s.depth == 16) && s.stride >= s.width * (s.depth / 8) &&
               uint64_t(s.stride) * s.height <= UINT32_MAX &&
               p.width <= 128 && p.height <= 128 && (!p.width || !p.height || (p.mask && p.color));
    }

    // A missing cursor owner or unsupported pointer can last one frame.
    // Request USER's synchronized BGRA image without changing queue ownership.
    // The composed image already contains the pointer and system palette.
    template<class Compose>
    bool Resolve(bool complete, Compose compose) {
        if (complete && Valid()) return true;
        *this = {};
        int w = 0, h = 0;
        const auto *pixels = compose(w, h);
        if (!pixels || w < 1 || h < 1 || w > 4096 || h > 4096) return false;
        surface = {pixels, w, h, w * 4, 32};
        return true;
    }
};

// Shader data with tightly packed 32-bit scalars, including array elements.
// Use the same storage layout in any backend that uploads this block directly.
struct Layout {
    unsigned stride, depth;
    int left, top;
    unsigned width, height;
    unsigned palette[256];
    int x0, y0, x1, y1;
    unsigned system[20];

    explicit Layout(const Frame &f)
        : stride(f.surface.stride), depth(f.surface.depth), left(f.pointer.x), top(f.pointer.y),
          width(f.pointer.width), height(f.pointer.height), palette{},
          x0(f.systemDialog.left), y0(f.systemDialog.top), x1(f.systemDialog.right), y1(f.systemDialog.bottom),
          system{} {
        if (depth != 8) return;
        for (unsigned i = 0; i < 256; ++i)
            palette[i] = f.surface.colors ? f.surface.colors[i] : i * 0x010101;
        if (x1 > x0) {
            // GDI reserves the first and last ten slots for system dialogs.
            unsigned colors[256];
            Win98DisplayModes::DefaultPalette(colors);
            for (unsigned i = 0; i < 20; ++i) system[i] = colors[i < 10 ? i : i + 236];
        }
    }
};
static_assert(sizeof(int) == 4 && sizeof(Layout) == 286 * 4 &&
              offsetof(Layout, palette) == 24 && offsetof(Layout, system) == 1064);

// Revisions must be unique across all render targets in a session. Zero
// disables reuse, including for RAM that can change between submissions.
// Keep only geometry here. Never retain guest pointers or a second palette.
struct TextureKey {
    uint64_t revision = 0;
    int width = 0, height = 0, depth = 0;
    int x = 0, y = 0;
    unsigned cursorWidth = 0, cursorHeight = 0;

    TextureKey() = default;
    TextureKey(const Frame &f, uint64_t serial)
        : revision(f.resident ? serial : 0), width(f.surface.width), height(f.surface.height),
          depth(f.surface.depth), x(f.pointer.x), y(f.pointer.y), cursorWidth(f.pointer.width), cursorHeight(f.pointer.height) {}
    bool Reuses(const TextureKey &previous, bool sameCursor) const {
        return revision && revision == previous.revision && sameCursor &&
               width == previous.width && height == previous.height && depth == previous.depth &&
               x == previous.x && y == previous.y &&
               cursorWidth == previous.cursorWidth && cursorHeight == previous.cursorHeight;
    }
};
} // namespace N98Display
