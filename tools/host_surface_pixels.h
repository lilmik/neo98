// SPDX-License-Identifier: GPL-2.0-or-later
// Transfer between Metal BGRA pixels and the guest's unchanged pixel layout.
#pragma once
#include "../src/gpu_backend.h"
#include <cstddef>
#include <cstring>
namespace HostSurfacePixels
{
// The two standard little-endian DirectDraw 32-bit colour layouts. A
// colour key or a bump map still needs the full texture conversion.
inline bool Bgra32(const Gpu::Surface &s)
{
    return s.bits && s.width > 0 && s.height > 0 && s.pitch > 0 && s.width <= s.pitch / 4 &&
           s.bit_count == 32 && !s.indexed && !s.bump && !s.color_key && !s.depth && !s.fourcc &&
           s.r_mask == 0xff0000 && s.g_mask == 0xff00 && s.b_mask == 0xff &&
           (s.a_mask == 0 || s.a_mask == 0xff000000);
}

// Guest pitch and Metal alignment are independent. The default output
// is tightly packed. X8R8G8B8 has opaque alpha even if X contains zero.
inline void UploadBgra32(const Gpu::Surface &s, unsigned *out, size_t rowPixels = 0)
{
    if (!rowPixels) rowPixels = size_t(s.width);
    for (int y = 0; y < s.height; ++y)
    {
        const auto *src = s.bits + size_t(y) * size_t(s.pitch);
        auto *dst = out + size_t(y) * rowPixels;
        if (s.a_mask)
            std::memcpy(dst, src, size_t(s.width) * 4);
        else
            for (int x = 0; x < s.width; ++x)
            {
                unsigned pixel;
                std::memcpy(&pixel, src + size_t(x) * 4, 4);
                dst[x] = pixel | 0xff000000u;
            }
    }
}

inline void PackChannel(unsigned mask, unsigned (&out)[256])
{
    unsigned shift = 0, bits = 0;
    if (mask) {
        while (!(mask & 1)) { mask >>= 1; ++shift; }
        while (mask & 1) { mask >>= 1; ++bits; }
    }
    for (unsigned v8 = 0; v8 < 256; ++v8) {
        const unsigned value = !bits ? 0 : bits >= 8 ? v8 << (bits - 8) :
                               (v8 * ((1u << bits) - 1) + 127) / 255;
        out[v8] = value << shift;
    }
}
inline void FromBgra(const Gpu::Surface &s, const unsigned *in, size_t rowPixels = 0)
{
    if (!rowPixels) rowPixels = size_t(s.width);
    const unsigned bytes = s.bit_count / 8;
    if (bytes == 4 && s.r_mask == 0xff0000 && s.g_mask == 0xff00 && s.b_mask == 0xff) {
        for (int y = 0; y < s.height; ++y)
            std::memcpy(s.bits + size_t(y) * size_t(s.pitch), in + size_t(y) * rowPixels, size_t(s.width) * 4);
        return;
    }
    // Masks and quantization stay constant across the picture. Move their
    // shifts and rounding out of the per-pixel loop without dropping bits.
    unsigned red[256], green[256], blue[256], alpha[256];
    PackChannel(s.r_mask, red); PackChannel(s.g_mask, green);
    PackChannel(s.b_mask, blue); PackChannel(s.a_mask, alpha);
    for (int y = 0; y < s.height; ++y) {
        unsigned char *row = s.bits + size_t(y) * size_t(s.pitch);
        const unsigned *src = in + size_t(y) * rowPixels;
        for (int x = 0; x < s.width; ++x) {
            const unsigned p = src[x];
            const unsigned pixel = blue[p & 255] | green[(p >> 8) & 255] | red[(p >> 16) & 255] | alpha[p >> 24];
            switch (bytes) {
            case 1: row[x] = (unsigned char)pixel; break;
            case 2: row[x * 2] = pixel & 255; row[x * 2 + 1] = (pixel >> 8) & 255; break;
            case 3: row[x * 3] = pixel & 255; row[x * 3 + 1] = (pixel >> 8) & 255; row[x * 3 + 2] = (pixel >> 16) & 255; break;
            default: row[x * 4] = pixel & 255; row[x * 4 + 1] = (pixel >> 8) & 255; row[x * 4 + 2] = (pixel >> 16) & 255; row[x * 4 + 3] = pixel >> 24; break;
            }
        }
    }
}
} // namespace HostSurfacePixels
