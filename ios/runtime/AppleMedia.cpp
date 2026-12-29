// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../mobile/runtime/Outputs.h"
#include "AppleAudio.h"
#include "MetalDisplay.h"
#include "host_metal.h"
#include <TargetConditionals.h>
#include <climits>

namespace {
class AppleDisplay final : public N98Display::Backend {
public:
    Gpu::Backend *Install() override { return HostMetal::Install(); }
    bool Prepare() override { return MetalDisplay::Prepare(); }
    N98Display::Result Present(const N98Display::Frame &frame, void *target,
                               void *context, N98Display::Completion completion) override {
        return MetalDisplay::Present(frame, static_cast<CVPixelBufferRef>(target), context, completion);
    }
    void Invalidate() override { MetalDisplay::Invalidate(); }
    void ReleaseScreen(const unsigned char *bits) override { MetalDisplay::ReleaseScreen(bits); }
    const unsigned char *ScanoutRows(const unsigned char *bits, int w, int h, int &stride,
                                     unsigned char *output, int pitch) override {
        return HostMetal::ScanoutRows(bits, w, h, stride, output, pitch);
    }
    bool Map(void *target, N98Display::Mapping &map) override {
        auto pixel = static_cast<CVPixelBufferRef>(target);
        if (CVPixelBufferGetPixelFormatType(pixel) != kCVPixelFormatType_32BGRA ||
            CVPixelBufferGetWidth(pixel) > 4096 || CVPixelBufferGetHeight(pixel) > 4096 ||
            CVPixelBufferGetBytesPerRow(pixel) > INT_MAX ||
            CVPixelBufferLockBaseAddress(pixel, 0) != kCVReturnSuccess) return false;
        map = {static_cast<uint8_t *>(CVPixelBufferGetBaseAddress(pixel)),
               int(CVPixelBufferGetBytesPerRow(pixel)), int(CVPixelBufferGetWidth(pixel)),
               int(CVPixelBufferGetHeight(pixel))};
        return true;
    }
    bool Unmap(void *target) override {
        return CVPixelBufferUnlockBaseAddress(static_cast<CVPixelBufferRef>(target), 0) == kCVReturnSuccess;
    }
    void EndSession() override {
        HostMetal::EndSession();
        MetalDisplay::EndSession();
    }
    unsigned long long RenderPasses() const override { return HostMetal::RenderPasses(); }
    void LogStatistics() const override { HostMetal::LogStatistics(); }
} display;
} // namespace

N98Media::Outputs N98Media::PlatformOutputs() {
#if TARGET_OS_IOS
    return {display, n98_apple_audio()};
#else
    return {display, {}}; // Silent clock in the macOS mobile test runner.
#endif
}
