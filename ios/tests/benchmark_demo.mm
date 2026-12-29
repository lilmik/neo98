// SPDX-License-Identifier: GPL-2.0-or-later
// Run the iPad Direct3D workload on the mobile interpreter on Apple silicon.
#import <CoreImage/CoreImage.h>
#import <Foundation/Foundation.h>
#include "Mobile.h"
#import <CoreVideo/CoreVideo.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace {
using Clock = std::chrono::steady_clock;

struct Frame {
    CVPixelBufferRef buffer = nullptr;
    ~Frame() { if (buffer) CVPixelBufferRelease(buffer); }

    bool present() {
        int width, height;
        neo98_extent(&width, &height);
        if (!buffer || CVPixelBufferGetWidth(buffer) != size_t(width) ||
            CVPixelBufferGetHeight(buffer) != size_t(height)) {
            if (buffer) CVPixelBufferRelease(buffer);
            buffer = nullptr;
            NSDictionary *spec = @{ (id)kCVPixelBufferMetalCompatibilityKey: @YES,
                                    (id)kCVPixelBufferIOSurfacePropertiesKey: @{} };
            if (CVPixelBufferCreate(nullptr, width, height, kCVPixelFormatType_32BGRA,
                                    (__bridge CFDictionaryRef)spec, &buffer) != kCVReturnSuccess)
                return false;
        }
        // No Flutter consumer here. Wait for the GPU before reusing this surface.
        const int result = neo98_present(buffer, nullptr, nullptr);
        return result == N98DisplayUnchanged || result == N98DisplayReady;
    }

    bool save() {
        if (!buffer || CVPixelBufferGetWidth(buffer) != 1024 || CVPixelBufferGetHeight(buffer) != 768)
            return false;
        CIImage *image = [CIImage imageWithCVPixelBuffer:buffer];
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        NSError *error = nil;
        BOOL ok = [[CIContext context] writePNGRepresentationOfImage:image
            toURL:[NSURL fileURLWithPath:@"demo.png"] format:kCIFormatRGBA8
            colorSpace:space options:@{} error:&error];
        CGColorSpaceRelease(space);
        return ok;
    }
};

bool run() {
    if (!neo98_enable_display()) return false;
    Frame frame;
    unsigned last = ~0u, paced = 0;
    double next = 0;
    const auto start = Clock::now();
    for (;;) @autoreleasepool {
        if (neo98_pump() != 1) return false;
        const double t = std::chrono::duration<double>(Clock::now() - start).count();
        const unsigned flip = neo98_paced_serial();
        if (flip != paced || t >= next) {
            const unsigned serial = neo98_frame_serial();
            if (flip != paced || serial != last) {
                if (!frame.present()) return false;
                last = serial;
                paced = flip;
            }
            next = t + 1.0 / 60;
        }
        if (t >= 15) return frame.save();
        if (neo98_idle()) usleep(1000);
    }
}
}

int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 3 || std::strcmp(argv[1], "--disposable-copy")) return 2;
    neo98_profile_begin("profile.csv");
    const bool ok = neo98_start(argv[2], "C:\\N98TEST\\DEMO3D.EXE", 820, 615) && run();
    if (!ok) std::fprintf(stderr, "Direct3D demo failed: %s\n", neo98_error());
    neo98_finish();
    return ok ? 0 : 1;
}}
