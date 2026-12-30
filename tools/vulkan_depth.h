// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace HostVulkan::Depth
{
// A Vulkan copy of the depth aspect of D24S8 uses X8_D24_UNORM_PACK32.
// The upper byte is unspecified. Stencil is transferred separately.
constexpr uint32_t Max24 = 0xffffff;

constexpr uint32_t To24(uint32_t value, uint64_t mask)
{
    if (!mask) return Max24;
    if (mask == Max24) return value & Max24;
    return uint32_t(((value & mask) * Max24 + mask / 2) / mask);
}

constexpr uint32_t From24(uint32_t word, uint64_t mask)
{
    const uint32_t value = word & Max24;
    if (mask == Max24) return value;
    return uint32_t((value * mask + Max24 / 2) / Max24);
}
} // namespace HostVulkan::Depth
