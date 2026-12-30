// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <utility>

namespace N98Android {
// The shared CPU presenter writes opaque BGRA directly into the window.
// Convert in place before posting an RGBA_8888 native buffer. Padding is
// owned by the window and must be left alone.
inline void BGRAtoRGBA(uint8_t *pixels, int pitch, int width, int height) {
    for (int y = 0; y < height; ++y) {
        auto *row = pixels + size_t(y) * pitch;
        for (int x = 0; x < width; ++x) {
            std::swap(row[0], row[2]);
            row += 4;
        }
    }
}
} // namespace N98Android
