// SPDX-License-Identifier: GPL-2.0-or-later
#import <Metal/Metal.h>
#include "host_metal_shared.h"
#include "MetalDisplay.h"
#include "host_metal.h"
#include <atomic>
#include <cstring>
#ifdef NEO98_DEVICE_TESTING
#include "MobileProfile.h"
#endif

namespace MetalDisplay {
namespace {
// One pass from the live render target or shared guest pages into the
// IOSurface consumed by Flutter. The X byte is not Windows alpha. Preserve
// the original AND/XOR planes (including inverted mouse cursors).
constexpr const char *program = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Layout {
    uint stride, depth;
    int left, top;
    uint width, height;
    uint palette[256];
    int x0, y0, x1, y1;
    uint system[20];
};
inline float4 output_pixel(uint rgb, uint2 pos, constant Layout &s, device const uint *cursor)
{
    uint2 p = uint2(int2(pos) - int2(s.left, s.top));
    if (p.x < s.width && p.y < s.height) {
        const uint i = p.y * s.width + p.x;
        rgb = (rgb & cursor[i]) ^ cursor[i + s.width * s.height];
    }
    return float4(float3((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255) / 255.0f, 1.0f);
}
kernel void windows_surface(texture2d<float, access::write> out [[texture(0)]],
                            constant Layout &s [[buffer(0)]],
                            device const uint *cursor [[buffer(1)]],
                            device const uchar *bits [[buffer(2)]],
                            uint2 pos [[thread_position_in_grid]])
{
    if (pos.x >= out.get_width() || pos.y >= out.get_height()) return;
    device const uchar *p = bits + pos.y * s.stride + pos.x * (s.depth >> 3);
    uint rgb;
    if (s.depth == 8) {
        const uint index = p[0];
        rgb = s.palette[index];
        if (s.x1 > 0 && (index < 10 || index >= 246) &&
            int(pos.x) >= s.x0 && int(pos.x) < s.x1 && int(pos.y) >= s.y0 && int(pos.y) < s.y1)
            rgb = s.system[index < 10 ? index : index - (256 - 20)];
    }
    else if (s.depth == 16) {
        const uint v = uint(p[0]) | (uint(p[1]) << 8);
        const uint3 c = ((uint3(v >> 10, v >> 5, v) & 31u) * 255u + 15u) / 31u;
        rgb = (c.r << 16) | (c.g << 8) | c.b;
    } else rgb = uint(p[0]) | (uint(p[1]) << 8) | (uint(p[2]) << 16);
    out.write(output_pixel(rgb, pos, s, cursor), pos);
}
kernel void windows_texture(texture2d<float, access::write> out [[texture(0)]],
                            texture2d<float, access::read> frame [[texture(1)]],
                            constant Layout &s [[buffer(0)]],
                            device const uint *cursor [[buffer(1)]],
                            uint2 pos [[thread_position_in_grid]])
{
    if (pos.x >= out.get_width() || pos.y >= out.get_height()) return;
    const float3 c = frame.read(pos).rgb;
    if (pos.x - uint(s.left) >= s.width || pos.y - uint(s.top) >= s.height) {
        out.write(float4(c, 1.0f), pos);
        return;
    }
    uint3 v = uint3(c * 255.0f + 0.5f);
    out.write(output_pixel((v.r << 16) | (v.g << 8) | v.b, pos, s, cursor), pos);
}
)MSL";

struct Layout {
    unsigned stride, depth;
    int left, top;
    unsigned width, height;
    unsigned palette[256];
    int x0, y0, x1, y1;
    unsigned system[20];
};
id<MTLComputePipelineState> ramPipeline, texturePipeline;
bool sharedPages = false;
std::atomic<bool> failed{};
unsigned long long lastRevision;
Layout lastLayout{};
id<MTLBuffer> lastCursor;
// Only USER's active screen has a guaranteed release notification. Never
// cache a flip-chain pointer, CPU snapshot, overlay or arbitrary guest page.
struct ScreenView {
    const unsigned char *bits;
    NSUInteger bytes, offset;
    id<MTLBuffer> pages;
};
ScreenView screen{};

} // namespace

void ReleaseScreen(const unsigned char *bits)
{
    // Shared RAM presentations are synchronous on the Windows thread.
    if (bits == screen.bits) screen = {};
}

bool Prepare()
{
    if (failed.load()) return false;
    if (ramPipeline && texturePipeline) return true;
    id<MTLDevice> device = HostMetal::DisplayQueue().device;
    if (!device) return false;
    // The simulator can expose a separate GPU address space. A completed
    // Metal render target can still be sampled directly into the IOSurface.
    // Only guest RAM needs a device that can borrow the CPU's pages.
    sharedPages = device.hasUnifiedMemory;
    NSError *error = nil;
    auto library = [device newLibraryWithSource:[NSString stringWithUTF8String:program] options:nil error:&error];
    if (library) {
        ramPipeline = [device newComputePipelineStateWithFunction:[library newFunctionWithName:@"windows_surface"] error:&error];
        if (ramPipeline)
            texturePipeline = [device newComputePipelineStateWithFunction:[library newFunctionWithName:@"windows_texture"] error:&error];
    }
    if (ramPipeline && texturePipeline) return true;
    fprintf(stderr, "Metal display: %s\n", error.localizedDescription.UTF8String ?: "pipeline unavailable");
    failed = true;
    return false;
}

Result Present(const Frame &f, CVPixelBufferRef pixel, void *context, Completion complete)
{
    const auto &s = f.surface;
    const auto &p = f.pointer;
    if (!ramPipeline || failed.load() || !pixel || !s.bits || s.width < 1 || s.width > 4096 ||
        s.height < 1 || s.height > 4096 || s.stride < s.width * (s.depth / 8) ||
        (s.depth != 8 && s.depth != 16 && s.depth != 24 && s.depth != 32) ||
        CVPixelBufferGetWidth(pixel) != size_t(s.width) || CVPixelBufferGetHeight(pixel) != size_t(s.height) ||
        CVPixelBufferGetPixelFormatType(pixel) != kCVPixelFormatType_32BGRA ||
        p.width > 128 || p.height > 128 || (p.width && p.height && (!p.mask || !p.color)))
        return Fallback;
    auto surface = CVPixelBufferGetIOSurface(pixel);
    if (!surface) return Fallback;
    const auto queue = HostMetal::DisplayQueue();
    const auto device = queue.device;
    unsigned long long revision = 0;
    id<MTLTexture> source = f.resident && s.depth == 32 ?
        HostMetal::DisplayTexture(s.bits, s.width, s.height, revision) : nil;
    const auto &box = f.systemDialog;
    Layout layout{unsigned(s.stride), unsigned(s.depth), p.x, p.y, p.width, p.height, {},
                  box.left, box.top, box.right, box.bottom, {}};
    const size_t n = size_t(p.width) * p.height;
    const bool sameCursor = !n || (lastCursor.length == 8 * n &&
        !std::memcmp(lastCursor.contents, p.mask, n * 4) &&
        !std::memcmp(static_cast<const unsigned *>(lastCursor.contents) + n, p.color, n * 4));
    if (revision && revision == lastRevision && p.x == lastLayout.left && p.y == lastLayout.top &&
        p.width == lastLayout.width && p.height == lastLayout.height && sameCursor) {
#ifdef NEO98_DEVICE_TESTING
        ++MobileProfile::unchanged;
#endif
        return Unchanged;
    }
    // Invalidate the cache before any possible fallback or CPU publication.
    lastRevision = 0;
    NSUInteger offset = 0;
    id<MTLBuffer> input = nil;
    if (!source) {
        if (!sharedPages) return Fallback;
        const NSUInteger length = NSUInteger(s.stride) * s.height;
        if (f.screen && s.bits == screen.bits && length == screen.bytes) {
            input = screen.pages;
            offset = screen.offset;
        } else {
            input = HostMetal::SharedPages(device, s.bits, length, offset, false);
            if (!input) return Fallback;
            if (f.screen) screen = {s.bits, length, offset, input};
        }
        if (s.depth == 8) {
            for (unsigned i = 0; i < 256; ++i) layout.palette[i] = s.colors ? s.colors[i] : i * 0x010101;
            if (box.right > box.left) {
                unsigned colors[256];
                Win98DisplayModes::DefaultPalette(colors);
                // GDI reserves the first ten and the last ten palette slots.
                for (unsigned i = 0; i < 20; ++i) layout.system[i] = colors[i < 10 ? i : i + (256 - 20)];
            }
        }
    }
    auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:s.width height:s.height mipmapped:NO];
    desc.storageMode = MTLStorageModeShared;
    desc.usage = MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead;
    auto target = [device newTextureWithDescriptor:desc iosurface:surface plane:0];
    if (!target) return Fallback;
    if (!sameCursor) {
        // Never overwrite a buffer an earlier GPU frame may still reference.
        auto next = [device newBufferWithLength:8 * n options:MTLResourceStorageModeShared];
        if (!next) return Fallback;
        std::memcpy(next.contents, p.mask, n * 4);
        std::memcpy(static_cast<unsigned *>(next.contents) + n, p.color, n * 4);
        lastCursor = next;
    }
    auto command = [queue commandBuffer];
    auto encoder = [command computeCommandEncoder];
    if (!encoder) return Fallback;
    command.label = source ? @"Neo98 GPU display" : @"Neo98 shared screen";
    [encoder setComputePipelineState:source ? texturePipeline : ramPipeline];
    [encoder setTexture:target atIndex:0];
    [encoder setBytes:&layout length:sizeof layout atIndex:0];
    const unsigned zero = 0;
    if (n) [encoder setBuffer:lastCursor offset:0 atIndex:1];
    else [encoder setBytes:&zero length:sizeof zero atIndex:1];
    if (source) [encoder setTexture:source atIndex:1];
    else [encoder setBuffer:input offset:offset atIndex:2];
    [encoder dispatchThreadgroups:MTLSizeMake((s.width + 15) / 16, (s.height + 7) / 8, 1)
            threadsPerThreadgroup:MTLSizeMake(16, 8, 1)];
    [encoder endEncoding];
    if (source && complete) {
        [command addCompletedHandler:^(id<MTLCommandBuffer> done) {
            const bool ok = done.status == MTLCommandBufferStatusCompleted;
            if (!ok) failed = true;
            complete(context, ok);
        }];
    }
    HostMetal::SubmitDisplay(command);
#ifdef NEO98_DEVICE_TESTING
    if (source) ++MobileProfile::resident;
    else ++MobileProfile::shared;
#endif
    lastRevision = revision;
    lastLayout = layout;
    if (source && complete) return Submitted;
    // Windows may now overwrite or release these CPU pages. Do not resume
    // the guest until the pass is finished. No CPU pixel copy is involved.
    {
#ifdef NEO98_DEVICE_TESTING
        MobileProfile::Scope wait(MobileProfile::displayWait);
#endif
        [command waitUntilCompleted];
    }
    if (command.status == MTLCommandBufferStatusCompleted) return Ready;
    failed = true;
    return Fallback;
}
} // namespace MetalDisplay
