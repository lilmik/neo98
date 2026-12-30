// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../src/gpu_backend.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace HostVulkan::Upload {
// Keep addresses and geometry, never the borrowed cube-face array. A write
// to one level or face must invalidate the whole sampled image, even when
// the runtime did not advance the generation of the parent surface.
struct Input {
    const unsigned char *bits;
    int width, height, pitch, slices;
    unsigned owner, handle, generation, fourcc;

    bool Same(const Input &b) const {
        return bits == b.bits && pitch == b.pitch && width == b.width && height == b.height &&
               slices == b.slices && fourcc == b.fourcc && generation == b.generation &&
               owner == b.owner && handle == b.handle;
    }
    bool Overlaps(const unsigned char *base, size_t length) const {
        if (!bits || !base || !length) return false;
        const auto a = uintptr_t(bits), b = uintptr_t(base);
        if (a >= b) return a - b < length;
        const auto rows = fourcc ? (size_t(height) + 3) / 4 : size_t(height);
        return b - a < size_t(pitch) * rows * std::max(slices, 1);
    }
};

template<class Visitor>
inline bool ForEachInput(const Gpu::Surface &s, Visitor visit) {
    if (s.level_count > Gpu::Surface::MaxLevels) return false;
    for (unsigned i = 0; i < (s.faces ? 6u : 1u); ++i) {
        const auto &face = s.faces ? s.faces[i] : s;
        if (face.level_count < s.level_count ||
            !visit(Input{face.bits, face.width, face.height, face.pitch, face.slices,
                         face.owner, face.handle, face.generation, face.fourcc})) return false;
        for (unsigned j = 0; j < s.level_count; ++j) {
            const auto &m = face.levels[j];
            if (!visit(Input{m.bits, m.width, m.height, m.pitch, m.slices, face.owner,
                             face.handle, face.generation, face.fourcc})) return false;
        }
    }
    return true;
}

inline bool SameInputs(const std::vector<Input> &stored, const Gpu::Surface &surface) {
    // Single-level 2D and volume sources are already checked by the cache key.
    if (!surface.faces && !surface.level_count) return true;
    size_t n = 0;
    return ForEachInput(surface, [&](const Input &input) {
        return n < stored.size() && stored[n++].Same(input);
    }) && n == stored.size();
}
} // namespace HostVulkan::Upload
