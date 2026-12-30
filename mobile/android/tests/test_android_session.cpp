// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../../tools/host_vulkan.h"
#include "../../../tools/vulkan_depth.h"
#include "../../../src/gpu_backend.h"
#include <cassert>
#include <cstdio>
#include <sys/mman.h>

int main()
{
    // Exercise the mobile D24 transfer arithmetic even on D32-only drivers.
    using namespace HostVulkan::Depth;
    for (uint32_t n = 0; n <= 65535; ++n)
    {
        const auto packed = To24(n | 0xbef00000u, 65535);
        assert(packed <= Max24 && From24(packed | 0xac000000u, 65535) == n);
        const auto full = n * 0x10001u;
        const auto rounded = From24(To24(full, UINT32_MAX), UINT32_MAX);
        assert((rounded > full ? rounded - full : full - rounded) <= 128);
        const uint32_t depth = (n * 257u) & Max24;
        assert(From24(To24(depth | 0x72000000u, Max24) | 0x81000000u, Max24) == depth);
    }
    assert(To24(0, 0) == Max24 && From24(Max24, UINT32_MAX) == UINT32_MAX);
    std::puts("ANDROID D24 TRANSFER PASS");
    for (unsigned boot = 0; boot < 2; ++boot)
    {
        auto *gpu = HostVulkan::Install();
        if (!gpu) return 77;
        constexpr unsigned bytes = 64 * 64 * 4;
        auto *pixels = static_cast<unsigned *>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                                                    MAP_ANONYMOUS | MAP_PRIVATE, -1, 0));
        assert(pixels != MAP_FAILED);
        Gpu::Surface surface;
        surface.bits = reinterpret_cast<unsigned char *>(pixels);
        surface.width = surface.height = 64;
        surface.pitch = 256;
        surface.bit_count = 32;
        surface.r_mask = 0xff0000;
        surface.g_mask = 0xff00;
        surface.b_mask = 0xff;
        surface.session_scanout = true;
        Gpu::State state;
        state.viewport_width = state.viewport_height = 64;
        struct Vertex { float x, y, z, rhw; unsigned color; float u, v; };
        const Vertex triangle[] = {{4, 4, 0, 1, 0xffffffff, .5f, .5f},
                                   {60, 4, 0, 1, 0xffffffff, .5f, .5f},
                                   {4, 60, 0, 1, 0xffffffff, .5f, .5f}};
        Gpu::Draw draw;
        draw.primitive = Gpu::TriangleList;
        draw.fvf = 0x144;
        draw.stride = sizeof(Vertex);
        draw.vertices = reinterpret_cast<const unsigned char *>(triangle);
        draw.vertex_count = 3;
        draw.primitive_count = 1;
        unsigned texel = 0xff00ff00;
        Gpu::Surface texture = surface;
        texture.bits = reinterpret_cast<unsigned char *>(&texel);
        texture.width = texture.height = 1;
        texture.pitch = 4;
        texture.session_scanout = false;
        texture.a_mask = 0xff000000;
        state.stage[0][1] = 2;
        state.stage[0][2] = 2;
        assert(gpu->Begin(surface, nullptr));
        gpu->Clear(1, 0xffff0000, 1, 0, nullptr, 0, state);
        gpu->SetTexture(0, &texture);
        assert(gpu->HasPendingWork());
        gpu->Flush();  // active: preserve the texture binding
        gpu->Draw(draw, state);
        gpu->End();
        assert(gpu->HasPendingWork());
        gpu->Flush();  // inactive: settle recording
        assert(!gpu->HasPendingWork());
        if (HostVulkan::CanPresentAndroid()) assert(gpu->CanScanout(surface.bits));
        gpu->Sync(surface, false);
        assert(pixels[0] == 0xff0000 && pixels[16 * 64 + 16] == 0xff00);
        assert(gpu->Begin(surface, nullptr));
        gpu->Clear(1, 0xff0000ff, 1, 0, nullptr, 0, state);
        gpu->End();
        assert(munmap(pixels, bytes) == 0);
        // Even a pending render from a deleted guest arena must not access it.
        HostVulkan::EndSession();
        assert(!HostVulkan::CanPresentAndroid() && HostVulkan::Statistics().batches == 0);
        printf("SESSION PASS boot=%u active Flush bindings, pending Flush, EndSession after munmap\n", boot + 1);
    }
    return 0;
}
