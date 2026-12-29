// SPDX-License-Identifier: GPL-2.0-or-later
#include "DisplayBackend.h"

namespace N98Display {
int Backend::Deliver(const Frame *frame, void *target, void *context, Completion completion, Copy copy) {
    if (!target) return N98DisplayRetry;
    if (frame) {
        switch (Present(*frame, target, context, completion)) {
            case Submitted: return N98DisplaySubmitted;
            case Unchanged: return N98DisplayUnchanged;
            case Ready: return N98DisplayReady;
            case Fallback: break;
        }
    }
    Invalidate();
    Mapping map;
    if (!Map(target, map)) return N98DisplayRetry;
    const bool copied = copy(map.bytes, map.pitch, map.width, map.height) == 1;
    const bool released = Unmap(target);
    return copied && released ? N98DisplayCopied : N98DisplayRetry;
}

int CopyOpaque(const uint8_t *source, int sourcePitch, uint8_t *output, int outputPitch,
               int width, int height) {
    if (!source || !output || width < 1 || width > 4096 || height < 1 || height > 4096 ||
        sourcePitch < width * 4 || outputPitch < width * 4 || (sourcePitch & 3) || (outputPitch & 3))
        return 0;
    for (int y = 0; y < height; ++y) {
        const auto *src = source + size_t(y) * sourcePitch;
        auto *dst = output + size_t(y) * outputPitch;
        for (int x = 0; x < width; ++x) {
            uint32_t pixel;
            std::memcpy(&pixel, src + x * 4, 4);
            pixel |= 0xff000000u;
            std::memcpy(dst + x * 4, &pixel, 4);
        }
    }
    return 1;
}
} // namespace N98Display
