// SPDX-License-Identifier: GPL-2.0-or-later
// Verify the mobile display path with the real Metal driver, a padded
// IOSurface and the guest's reference pixel conversions.
#import <Foundation/Foundation.h>
#import <CoreVideo/CoreVideo.h>
#include "MetalDisplay.h"
#include "host_metal.h"
#include "gpu_backend.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <unistd.h>

using namespace MetalDisplay;
static CVPixelBufferRef output(int width, int height)
{
    CVPixelBufferRef pixel = nullptr;
    NSDictionary *attributes = @{
        (id)kCVPixelBufferMetalCompatibilityKey: @YES,
        (id)kCVPixelBufferIOSurfacePropertiesKey: @{},
        (id)kCVPixelBufferBytesPerRowAlignmentKey: @256
    };
    assert(CVPixelBufferCreate(nullptr, width, height, kCVPixelFormatType_32BGRA,
        (__bridge CFDictionaryRef)attributes, &pixel) == kCVReturnSuccess);
    assert(CVPixelBufferGetBytesPerRow(pixel) > size_t(width) * 4);
    return pixel;
}
static void verify(CVPixelBufferRef buffer, const Frame &f, unsigned solid = 0)
{
    assert(CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly) == kCVReturnSuccess);
    const auto *pixels = static_cast<unsigned *>(CVPixelBufferGetBaseAddress(buffer));
    const size_t stride = CVPixelBufferGetBytesPerRow(buffer) / 4;
    const auto &p = f.pointer;
    const auto &rect = f.systemDialog;
    unsigned system[256];
    Win98DisplayModes::DefaultPalette(system);
    for (int y = 0; y < f.surface.height; ++y) for (int x = 0; x < f.surface.width; ++x) {
        unsigned color = solid ? solid : Win98DisplayModes::Pixel(f.surface, x, y);
        if (f.surface.depth == 8 && x >= rect.left && x < rect.right && y >= rect.top && y < rect.bottom) {
            const unsigned index = f.surface.bits[y * f.surface.stride + x];
            if (index < 10 || index >= 246) color = system[index];
        }
        const unsigned px = x - p.x, py = y - p.y;
        if (px < p.width && py < p.height) {
            const unsigned i = py * p.width + px;
            color = (color & p.mask[i]) ^ p.color[i];
        }
        assert(pixels[y * stride + x] == (color | 0xff000000));
    }
    CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
}

int main() { @autoreleasepool {
    assert(Prepare());
    constexpr int w = 117, h = 41, stride = w * 4 + 5;
    auto a = output(w,h), b = output(w,h), wrong = output(w-1,h);
    const size_t page = size_t(getpagesize());
    const size_t length = ((stride * h + page + 15) / page) * page;
    void *allocation = nullptr;
    assert(!posix_memalign(&allocation, page, length));
    auto *bytes = static_cast<unsigned char *>(allocation) + 16;
    for (size_t i=0; i<stride*h; ++i) bytes[i] = (i*71u) ^ (i>>8);
    unsigned palette[256];
    for (unsigned i=0; i<256; ++i) palette[i] = (i * 0x4321u) & 0xffffff;
    const unsigned mask[] = {0,0xffffff,0xffffff,0,0xffffff,0};
    const unsigned color[] = {0x2288ff,0,0xffffff,0xabc,0x80001,0x80};
    Frame f;
    for (int depth : {8,16,24,32}) {
        f.surface = {bytes, w, h, stride, depth, palette};
        f.pointer = {-1, h-2, 3, 2, mask, color};
        assert(Present(f, wrong, nullptr, nullptr) == Fallback);
        assert(Present(f, a, nullptr, nullptr) == Ready);
        verify(a,f);
        bytes[0] ^= 0xff;
        assert(Present(f, b, nullptr, nullptr) == Ready);
        verify(b,f);
        bytes[0] ^= 0xff;
        verify(a,f);
    }
    // The USER screen is stable until its release notification. A cache hit
    // must still see CPU writes and palette edits at the original offset.
    f.screen = true;
    f.surface = {bytes,w,h,stride,8,palette};
    f.pointer = {};
    f.systemDialog = {10, 4, w - 3, h - 4};
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x)
        bytes[y * stride + x] = (x + 17 * y) & 255;
    assert(Present(f,a,nullptr,nullptr) == Ready);
    verify(a,f);
    f.systemDialog = {};
    for (unsigned i = 0; i < 12; ++i) {
        bytes[i] = i;
        palette[i] ^= 0x831472;
        assert(Present(f,b,nullptr,nullptr) == Ready);
        verify(b,f);
        if (i == 5) ReleaseScreen(bytes);
    }
    ReleaseScreen(bytes);
    f.screen = false;
    f.pointer = {};
    f.surface = {bytes,w,h,w*4,32,nullptr};
    f.resident = true;
    auto *gpu = HostMetal::Install();
    Gpu::Surface s;
    s.width=w; s.height=h; s.pitch=w*4; s.bits=bytes; s.owner=1; s.handle=1;
    s.bit_count=32; s.r_mask=0xff0000; s.g_mask=0xff00; s.b_mask=0xff;
    Gpu::State state;
    state.viewport_width=w; state.viewport_height=h;
    auto fill = [&](unsigned c) {
        assert(gpu->Begin(s,nullptr));
        gpu->Clear(1,c,1,0,nullptr,0,state);
        gpu->End();
    };
    const unsigned char before=bytes[0];
    fill(0x2345ab);
    auto signal=dispatch_semaphore_create(0);
    assert(Present(f, a, (__bridge void *)signal, [](void *p, int ok) {
        assert(ok);
        dispatch_semaphore_signal((__bridge dispatch_semaphore_t)p);
    }) == Submitted);
    assert(dispatch_semaphore_wait(signal, dispatch_time(DISPATCH_TIME_NOW, 5*NSEC_PER_SEC)) == 0);
    assert(bytes[0] == before);
    verify(a, f, 0x2345ab);
    assert(Present(f, b, nullptr, nullptr) == Unchanged);
    f.pointer={w-2,1,3,2,mask,color};
    assert(Present(f, b, nullptr, nullptr) == Ready);
    verify(b,f,0x2345ab);
    f.pointer.x = 2;
    assert(Present(f, b, nullptr, nullptr) == Ready);
    verify(b,f,0x2345ab);
    assert(Present(f, b, nullptr, nullptr) == Unchanged);
    unsigned newColor[6] = {};
    f.pointer.color = newColor;
    assert(Present(f, b, nullptr, nullptr) == Ready);
    verify(b,f,0x2345ab);
    newColor[3] ^= 0xf82018;
    assert(Present(f, b, nullptr, nullptr) == Ready);
    verify(b,f,0x2345ab);
    fill(0x99661122);
    assert(Present(f, b, nullptr, nullptr) == Ready);
    verify(b,f,0x661122);
    f.pointer={};
    verify(a,f,0x2345ab);
    assert(bytes[0] == before);
    gpu->Sync(s,true);
    assert(bytes[0] == 0x22);
    bytes[0]=0x7f;
    // A failed texture lookup must request synchronized scanout, never
    // silently substitute unsynchronized guest pages for the GPU view.
    assert(Present(f, b, nullptr, nullptr) == Fallback);
    f.resident = gpu->CanScanout(bytes);
    assert(!f.resident);
    assert(Present(f, b, nullptr, nullptr) == Ready);
    verify(b,f);
    gpu->Release(bytes,w*h*4);
    // A real session lease can back a render directly. Use a page-aligned
    // slice with pitch padding and check that Sync does not require another
    // buffer. A recycled lease must not change an already published frame.
    s.bits = static_cast<unsigned char *>(allocation);
    s.pitch = 512;
    s.session_scanout = true;
    f.surface = {s.bits,w,h,s.pitch,32,nullptr};
    f.resident = true;
    assert(size_t(h)*s.pitch <= length);
    fill(0x003311aa);
    assert(Present(f,a,nullptr,nullptr)==Ready);
    verify(a,f,0x3311aa);
    int pitch=0;
    const auto *view=HostMetal::ScanoutRows(s.bits,w,h,pitch,nullptr,0);
    assert(view==s.bits && pitch==s.pitch);
    gpu->Sync(s,true);
    assert(s.bits[0]==0xaa);
    s.bits[0]=0x5e;
    int corner[]={w-1,h-1,w,h};
    assert(gpu->Begin(s,nullptr));
    gpu->Clear(1,0x776622,1,0,corner,1,state);
    gpu->End();
    gpu->Sync(s,false);
    assert(s.bits[0]==0x5e && s.bits[(h-1)*s.pitch+(w-1)*4]==0x22);
    gpu->Release(s.bits,h*s.pitch);
    std::memset(allocation, 0, length);
    verify(a,f,0x3311aa);
    CVPixelBufferRelease(a); CVPixelBufferRelease(b); CVPixelBufferRelease(wrong);
    free(allocation);
    std::puts("Metal display OK: shared 8/16/24/32-bit, padded rows, pointer masks, asynchronous GPU frames, reuse, CPU lock");
    return 0;
}}
