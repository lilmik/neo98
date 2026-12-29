// SPDX-License-Identifier: GPL-2.0-or-later
// DirectDraw source color keys compare the stored texel, including palette
// indices. Use fixed-width loads even on odd offsets and padded scan lines.
#pragma once
#include <stdint.h>
#include <string.h>

namespace DirectDrawRows {
template <typename Pixel>
inline void CopyKeyed(unsigned char *dst, const unsigned char *src, int width,
                      unsigned low, unsigned high)
{
    // Do not truncate a key outside the pixel format's range. Keep this a
    // simple select so the ARM64 compiler can process several pixels at once.
    for (int x = 0; x < width; ++x)
    {
        Pixel value, previous;
        memcpy(&value, src + x * sizeof(Pixel), sizeof(Pixel));
        memcpy(&previous, dst + x * sizeof(Pixel), sizeof(Pixel));
        const Pixel result = value >= low && value <= high ? previous : value;
        memcpy(dst + x * sizeof(Pixel), &result, sizeof(Pixel));
    }
}
}
