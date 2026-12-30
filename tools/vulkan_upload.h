// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "vulkan_texture.h"
#include <vulkan/vulkan.h>

namespace HostVulkan::Upload
{
// The stored DXT2 and DXT4 colours are already premultiplied, just as in
// the software decoder. BC1 RGBA preserves the transparent fourth entry.
inline VkFormat Format(const Gpu::Surface &s)
{
    if (s.depth || s.color_key || s.indexed || s.bump)
        return VK_FORMAT_UNDEFINED;
    if (Texture::PlainBGRA(s))
        return VK_FORMAT_B8G8R8A8_UNORM;
    switch (s.fourcc)
    {
    case 0x31545844: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK; // DXT1
    case 0x32545844:                                         // DXT2
    case 0x33545844: return VK_FORMAT_BC2_UNORM_BLOCK;      // DXT3
    case 0x34545844:                                         // DXT4
    case 0x35545844: return VK_FORMAT_BC3_UNORM_BLOCK;      // DXT5
    default: return VK_FORMAT_UNDEFINED;
    }
}

struct Region
{
    const unsigned char *bits = nullptr;
    size_t pitch = 0, row = 0, rows = 0, slices = 0;
    bool opaque = false;
    size_t Bytes() const { return row * rows * slices; }
};

inline bool MakeRegion(const Gpu::Surface &source, VkFormat format, Region &region)
{
    if (format == VK_FORMAT_UNDEFINED || Format(source) != format || !source.bits ||
        source.width <= 0 || source.width > 4096 || source.height <= 0 || source.height > 4096 ||
        source.pitch <= 0 || source.slices < 0 ||
        uint64_t(source.width) * source.height * std::max(source.slices, 1) > 64 * 1024 * 1024)
        return false;
    const bool bgra = format == VK_FORMAT_B8G8R8A8_UNORM;
    const unsigned block = format == VK_FORMAT_BC1_RGBA_UNORM_BLOCK ? 8 : 16;
    const size_t row = bgra ? size_t(source.width) * 4 : size_t((source.width + 3) / 4) * block;
    const size_t rows = bgra ? source.height : (source.height + 3) / 4;
    const size_t slices = std::max(source.slices, 1);
    if (size_t(source.pitch) < row || uint64_t(source.pitch) * rows * slices > SIZE_MAX)
        return false;
    region = {source.bits, size_t(source.pitch), row, rows, slices, bgra && !source.a_mask};
    return true;
}

// Select one storage format for the entire texture. Every face and mip must
// match that format, with independently validated dimensions and pitch.
inline bool MakePlan(const Gpu::Surface &given, VkFormat format, unsigned layers, unsigned levels,
                     std::vector<Region> &regions)
{
    regions.resize(layers * levels);
    for (unsigned layer = 0; layer < layers; ++layer)
        for (unsigned level = 0; level < levels; ++level)
        {
            Gpu::Surface source = given.faces ? given.faces[layer] : given;
            if (source.level_count < level || level > Gpu::Surface::MaxLevels)
                return false;
            if (level)
            {
                const auto &mip = source.levels[level - 1];
                source.bits = mip.bits;
                source.width = mip.width;
                source.height = mip.height;
                source.pitch = mip.pitch;
                source.slices = mip.slices;
            }
            if (source.width != std::max(given.width >> level, 1) ||
                source.height != std::max(given.height >> level, 1) ||
                source.slices != (given.slices > 0 ? std::max(given.slices >> level, 1) : 0) ||
                !MakeRegion(source, format, regions[layer * levels + level]))
                return false;
        }
    return true;
}

// Pack only visible rows in coherent staging. In particular the last row
// of a guest allocation need not contain accessible padding. BGRX becomes
// opaque BGRA in this same copy, including on transparent-border samplers.
inline void Copy(const Region &source, void *mapped)
{
    auto *out = static_cast<unsigned char *>(mapped);
    if (!source.opaque && source.pitch == source.row)
    {
        memcpy(out, source.bits, source.Bytes());
        return;
    }
    for (size_t y = 0; y < source.rows * source.slices; ++y)
    {
        const auto *in = source.bits + y * source.pitch;
        if (!source.opaque)
            memcpy(out, in, source.row);
        else
        {
            size_t x = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
            const auto alpha = vreinterpretq_u8_u32(vdupq_n_u32(0xff000000u));
            for (; x + 16 <= source.row; x += 16)
                vst1q_u8(out + x, vorrq_u8(vld1q_u8(in + x), alpha));
#endif
            for (; x < source.row; x += 4)
            {
                uint32_t value;
                memcpy(&value, in + x, sizeof value);
                value |= 0xff000000u;
                memcpy(out + x, &value, sizeof value);
            }
        }
        out += source.row;
    }
}
}
