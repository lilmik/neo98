// SPDX-License-Identifier: GPL-2.0-or-later
// Run the non-BC sampler path even on Macs with native block compression.
#import <Foundation/Foundation.h>
#include "host_metal_dxt.h"
#include <array>
#include <cassert>
#include <vector>

namespace {
constexpr unsigned pitch = 256;
void block(unsigned char *bytes, unsigned format, bool reverse) {
    auto *c = bytes + (format == 1 ? 0 : 8);
    // Red, blue, then both interpolated indices in each row.
    c[0] = reverse ? 31 : 0;
    c[1] = reverse ? 0 : 248;
    c[2] = reverse ? 0 : 31;
    c[3] = reverse ? 248 : 0;
    std::memset(c + 4, 0xe4, 4);
    if (format == 2 || format == 3) {
        for (unsigned i = 0; i < 8; ++i) bytes[i] = 0x10 + 0x22 * i;
    } else if (format == 4 || format == 5) {
        bytes[0] = reverse ? 10 : 224;
        bytes[1] = reverse ? 210 : 14;
        // Alpha indices 0 through 7 twice, including byte boundaries.
        for (unsigned i = 2; i < 8; i += 3) {
            bytes[i] = 0x88;
            bytes[i + 1] = 0xc6;
            bytes[i + 2] = 0xfa;
        }
    }
}

void check(const unsigned char *p, unsigned format, bool reverse, unsigned i) {
    const unsigned k = i & 3;
    static const unsigned red[] = {255, 0, 170, 85};
    static const unsigned alphaHigh[] = {224, 14, 194, 164, 134, 104, 74, 44};
    static const unsigned alphaLow[] = {10, 210, 50, 90, 130, 170, 0, 255};
    unsigned r = reverse ? 255 - red[k] : red[k], b = 255 - r, a = 255;
    if (format == 1 && reverse && k >= 2) {
        r = b = k == 2 ? 127 : 0;
        if (k == 3) a = 0;
    }
    if (format == 2 || format == 3) a = 17 * i;
    if (format >= 4) a = (reverse ? alphaLow : alphaHigh)[i & 7];
    assert(p[0] == r && !p[1] && p[2] == b && p[3] == a);
}
} // namespace

int main() {
    @autoreleasepool {
        auto device = MTLCreateSystemDefaultDevice();
        auto queue = [device newCommandQueue];
        HostMetal::DxtDecoder decoder;
        assert(queue && decoder.Open(device));
        unsigned checked = 0;
        for (unsigned format = 1; format <= 5; ++format) {
            Gpu::Surface s;
            s.fourcc = 0x30545844u + (format << 24);
            s.width = 9;
            s.height = 7;
            s.level_count = 3;
            std::array<std::vector<unsigned char>, 4> input;
            const unsigned bytes = format == 1 ? 8 : 16;
            for (unsigned n = 0; n < input.size(); ++n) {
                const int w = s.width >> n, h = std::max(1, s.height >> n);
                const int row = ((w + 3) / 4) * bytes + 12;
                input[n].resize(row * ((h + 3) / 4), 0xcd);
                auto *start = input[n].data();
                for (int y = 0; y < (h + 3) / 4; ++y)
                    for (int x = 0; x < (w + 3) / 4; ++x)
                        block(start + y * row + x * bytes, format, (x + y + n) & 1);
                if (n) s.levels[n - 1] = {start, w, h, row, 0};
                else { s.bits = start; s.pitch = row; }
            }
            auto texture = decoder.Upload(queue, s, 4);
            assert(texture && texture.mipmapLevelCount == 4);
            // The guest can immediately lock and rewrite all source levels.
            for (auto &level : input) std::fill(level.begin(), level.end(), 0xdf);
            auto out = [device newBufferWithLength:pitch * s.height * 4 options:MTLResourceStorageModeShared];
            auto command = [queue commandBuffer];
            auto blit = [command blitCommandEncoder];
            for (unsigned n = 0; n < 4; ++n) {
                const int w = s.width >> n, h = std::max(1, s.height >> n);
                [blit copyFromTexture:texture sourceSlice:0 sourceLevel:n sourceOrigin:MTLOriginMake(0, 0, 0)
                    sourceSize:MTLSizeMake(w, h, 1) toBuffer:out destinationOffset:pitch * s.height * n
                    destinationBytesPerRow:pitch destinationBytesPerImage:pitch * h];
            }
            [blit endEncoding];
            [command commit];
            [command waitUntilCompleted];
            assert(command.status == MTLCommandBufferStatusCompleted);
            for (unsigned n = 0; n < 4; ++n)
                for (int y = 0; y < std::max(1, s.height >> n); ++y)
                    for (int x = 0; x < (s.width >> n); ++x) {
                        auto *p = static_cast<unsigned char *>(out.contents) + (n * s.height + y) * pitch + x * 4;
                        check(p, format, (x / 4 + y / 4 + n) & 1, (y & 3) * 4 + (x & 3));
                        ++checked;
                    }
            assert(!decoder.Upload(queue, s, 5));
            s.pitch = 1;
            assert(!decoder.Upload(queue, s, 4));
        }
        std::printf("Metal DXT1–5 passed %u pixels with alpha, clipped blocks, padded rows and mip levels\n", checked);
    }
}
