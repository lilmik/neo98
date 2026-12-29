// SPDX-License-Identifier: GPL-2.0-or-later
// DXT uploads for Metal devices without native BC samplers.
#pragma once
#import <Metal/Metal.h>
#include "../src/gpu_backend.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace HostMetal {
class DxtDecoder {
    id<MTLComputePipelineState> pipeline = nil;

public:
    bool Open(id<MTLDevice> device) {
        static const char source[] = R"MSL(
#include <metal_stdlib>
using namespace metal;

uint3 rgb565(uint c) {
    uint3 v = uint3(c >> 11, (c >> 5) & 63, c & 31);
    return (v << uint3(3, 2, 3)) | (v >> uint3(2, 4, 2));
}

kernel void decode_dxt(device const uchar *data [[buffer(0)]],
                       constant uint2 &layout [[buffer(1)]],
                       texture2d<float, access::write> out [[texture(0)]],
                       uint2 p [[thread_position_in_grid]]) {
    if (p.x >= out.get_width() || p.y >= out.get_height()) return;
    const uint format = layout.x;
    const uint block = (p.y / 4) * ((out.get_width() + 3) / 4) + p.x / 4;
    device const uchar *b = data + layout.y + block * (format == 1 ? 8 : 16);
    device const uchar *c = b + (format == 1 ? 0 : 8);
    uint u = c[0] | (uint(c[1]) << 8), v = c[2] | (uint(c[3]) << 8);
    uint3 first = rgb565(u), second = rgb565(v);
    const uint index = (c[4 + (p.y & 3)] >> (2 * (p.x & 3))) & 3;
    uint3 rgb;
    uint alpha = 255;
    if (index < 2) rgb = index == 0 ? first : second;
    else if (format == 1 && u <= v) {
        rgb = index == 2 ? (first + second) / 2 : uint3(0);
        if (index == 3) alpha = 0;
    } else rgb = (first * (4 - index) + second * (index - 1) + 1) / 3;

    const uint pixel = (p.y & 3) * 4 + (p.x & 3);
    if (format == 2 || format == 3) {
        alpha = ((b[pixel / 2] >> (4 * (pixel & 1))) & 15) * 17;
    } else if (format == 4 || format == 5) {
        const uint i = 2 + (3 * pixel) / 8;
        const uint k = ((uint(b[i]) | (uint(b[i + 1]) << 8)) >> ((3 * pixel) & 7)) & 7;
        const uint a = b[0], z = b[1];
        if (k < 2) alpha = k == 0 ? a : z;
        else if (a > z) alpha = ((8 - k) * a + (k - 1) * z + 3) / 7;
        else if (k < 6) alpha = ((6 - k) * a + (k - 1) * z + 2) / 5;
        else alpha = k == 6 ? 0 : 255;
    }
    // DXT2/4 contain premultiplied colours. Sample those bytes unchanged.
    out.write(float4(float3(rgb), float(alpha)) / 255.0f, p);
}
)MSL";
        NSError *error = nil;
        auto library = [device newLibraryWithSource:[NSString stringWithUTF8String:source] options:nil error:&error];
        auto kernel = [library newFunctionWithName:@"decode_dxt"];
        if (kernel) pipeline = [device newComputePipelineStateWithFunction:kernel error:&error];
        if (!pipeline) std::fprintf(stderr, "Metal DXT decoder unavailable: %s\n",
                                    error.localizedDescription.UTF8String ?: "missing pipeline");
        return pipeline != nil;
    }

    // Called only on a cache miss. Preserve an immutable snapshot of the
    // compressed rows while the guest reuses its memory. The expanded pixels
    // stay private to Metal. Submit on the draw queue before the consuming pass.
    id<MTLTexture> Upload(id<MTLCommandQueue> queue, const Gpu::Surface &s, unsigned levels) const {
        const unsigned format = (s.fourcc >> 24) - '0';
        if (!pipeline || format < 1 || format > 5 || (s.fourcc & 0xffffff) != 0x545844 ||
            s.width < 1 || s.height < 1 || s.width > 16384 || s.height > 16384 || s.slices ||
            (s.faces && s.width != s.height) || !levels || levels > Gpu::Surface::MaxLevels + 1) return nil;
        const unsigned faces = s.faces ? 6 : 1;
        struct Image {
            Gpu::Surface::Level level;
            unsigned row, rows, offset;
        } images[6 * (Gpu::Surface::MaxLevels + 1)];
        size_t length = 0;
        for (unsigned f = 0; f < faces; ++f) {
            const auto &face = s.faces ? s.faces[f] : s;
            if (face.level_count < levels - 1) return nil;
            for (unsigned n = 0; n < levels; ++n) {
                const auto level = n ? face.levels[n - 1] :
                    Gpu::Surface::Level{face.bits, face.width, face.height, face.pitch, 0};
                if (!level.bits || level.width != std::max(1, s.width >> n) ||
                    level.height != std::max(1, s.height >> n)) return nil;
                const unsigned row = ((level.width + 3) / 4) * (format == 1 ? 8 : 16);
                const unsigned rows = (level.height + 3) / 4;
                if (level.pitch < int(row) || length + size_t(rows) * row > UINT32_MAX) return nil;
                images[f * levels + n] = {level, row, rows, unsigned(length)};
                length += size_t(rows) * row;
            }
        }
        auto device = queue.device;
        if (length > device.maxBufferLength) return nil;
        auto desc = s.faces
            ? [MTLTextureDescriptor textureCubeDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm size:s.width mipmapped:levels > 1]
            : [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:s.width height:s.height mipmapped:levels > 1];
        desc.mipmapLevelCount = levels;
        desc.storageMode = MTLStorageModePrivate;
        desc.usage = MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead;
        auto texture = [device newTextureWithDescriptor:desc];
        auto input = [device newBufferWithLength:length options:MTLResourceStorageModeShared];
        if (!texture || !input) return nil;
        auto command = [queue commandBuffer];
        auto encoder = [command computeCommandEncoder];
        if (!encoder) return nil;
        [encoder setComputePipelineState:pipeline];
        [encoder setBuffer:input offset:0 atIndex:0];
        for (unsigned i = 0; i < faces * levels; ++i) {
            const auto &image = images[i];
            const auto &level = image.level;
            auto *dst = static_cast<unsigned char *>(input.contents) + image.offset;
            if (level.pitch == int(image.row))
                std::memcpy(dst, level.bits, image.rows * image.row);
            else for (unsigned y = 0; y < image.rows; ++y)
                std::memcpy(dst + y * image.row, level.bits + size_t(y) * level.pitch, image.row);
            auto view = faces * levels == 1 ? texture :
                [texture newTextureViewWithPixelFormat:desc.pixelFormat textureType:MTLTextureType2D
                    levels:NSMakeRange(i % levels, 1) slices:NSMakeRange(i / levels, 1)];
            if (!view) { [encoder endEncoding]; return nil; }
            const unsigned layout[2] = {format, image.offset};
            [encoder setBytes:layout length:sizeof layout atIndex:1];
            [encoder setTexture:view atIndex:0];
            [encoder dispatchThreadgroups:MTLSizeMake((level.width + 7) / 8, (level.height + 7) / 8, 1)
                    threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
        }
        [encoder endEncoding];
        [command commit];
        return texture;
    }
};
} // namespace HostMetal
