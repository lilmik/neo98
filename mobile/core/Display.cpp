// SPDX-License-Identifier: GPL-2.0-or-later
#include "DisplayBackend.h"

namespace N98Display {
int Backend::Deliver(const Frame *frame, void *target, void *context, Completion completion, Copy copy) {
    if (!target) return N98DisplayRetry;
    if (frame) {
        switch (Present(*frame, target, context, completion)) {
            case Retry: return N98DisplayRetry;
            case Submitted: return N98DisplaySubmitted;
            case Unchanged: return N98DisplayUnchanged;
            case Ready: return N98DisplayReady;
            case Fallback: break;
        }
    }
    Invalidate();
    Mapping map;
    if (!Map(target, map)) return N98DisplayRetry;
    const bool copied = copy(map.bytes, map.pitch, map.width, map.height, map.order) == 1;
    const bool released = Unmap(target);
    return copied && released ? N98DisplayCopied : N98DisplayRetry;
}

namespace {
template<PixelOrder order>
void CopyRows(const uint8_t *source, int sourcePitch, uint8_t *output, int outputPitch,
              int width, int height) {
    for (int y = 0; y < height; ++y) {
        const auto *src = source + size_t(y) * sourcePitch;
        auto *dst = output + size_t(y) * outputPitch;
        for (int x = 0; x < width; ++x) {
            uint32_t pixel;
            std::memcpy(&pixel, src + x * 4, 4);
            if constexpr (order == PixelOrder::RGBA)
                pixel = __builtin_bswap32(pixel) >> 8;
            pixel |= 0xff000000u;
            std::memcpy(dst + x * 4, &pixel, 4);
        }
    }
}
} // namespace

int CopyOpaque(const uint8_t *source, int sourcePitch, uint8_t *output, int outputPitch,
               int width, int height, PixelOrder order) {
    if (!source || !output || width < 1 || width > 4096 || height < 1 || height > 4096 ||
        sourcePitch < width * 4 || outputPitch < width * 4 || (sourcePitch & 3) || (outputPitch & 3))
        return 0;
    if (order == PixelOrder::RGBA)
        CopyRows<PixelOrder::RGBA>(source, sourcePitch, output, outputPitch, width, height);
    else
        CopyRows<PixelOrder::BGRA>(source, sourcePitch, output, outputPitch, width, height);
    return 1;
}
} // namespace N98Display
