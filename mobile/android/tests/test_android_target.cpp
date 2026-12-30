// SPDX-License-Identifier: GPL-2.0-or-later
// Compare resident render-to-texture sampling with the CPU readback fallback.
#include "../../../src/gpu_backend.h"
#include "../../../tools/host_vulkan.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>

#ifdef NDEBUG
#error This fixture requires assertions
#endif

namespace
{
constexpr int Size = 512;
constexpr int Half = Size / 2;
constexpr unsigned Background = 0x9a2617c3;
using Pixels = std::vector<unsigned>;

Gpu::Surface Bgra(Pixels &pixels, unsigned handle)
{
    Gpu::Surface s;
    s.bits = reinterpret_cast<unsigned char *>(pixels.data());
    s.width = s.height = Size;
    s.pitch = Size * 4;
    s.bit_count = 32;
    s.r_mask = 0xff0000; s.g_mask = 0xff00; s.b_mask = 0xff; s.a_mask = 0xff000000;
    s.owner = 1; s.handle = handle; s.generation = 1;
    return s;
}

struct Vertex { float x, y, z, rhw; unsigned color; float u, v; };

struct Fixture
{
    Gpu::Backend &gpu;
    Pixels a_pixels = Pixels(Size * Size), b_pixels = Pixels(Size * Size);
    Gpu::Surface a = Bgra(a_pixels, 1), b = Bgra(b_pixels, 2);
    Gpu::State state;

    explicit Fixture(Gpu::Backend &gpu) : gpu(gpu)
    {
        state.viewport_width = state.viewport_height = Size;
        state.render[22] = 1;
        state.stage[0][1] = state.stage[0][4] = 2;
        state.stage[0][16] = state.stage[0][17] = 1;
        state.stage[1][1] = 1;
    }

    void Quad(float x, float y, unsigned color, bool sample, float u = .5f, float v = .5f)
    {
        state.stage[0][2] = state.stage[0][5] = sample ? 2 : 0;
        const Vertex vertices[] = {{x, y, .5f, 1, color, u, v},
                                   {x + Half, y, .5f, 1, color, u, v},
                                   {x, y + Half, .5f, 1, color, u, v},
                                   {x + Half, y + Half, .5f, 1, color, u, v}};
        Gpu::Draw draw;
        draw.primitive = Gpu::TriangleStrip;
        draw.fvf = 0x144;
        draw.stride = sizeof(Vertex);
        draw.vertices = reinterpret_cast<const unsigned char *>(vertices);
        draw.vertex_count = 4;
        draw.primitive_count = 2;
        gpu.Draw(draw, state);
    }

    void Paint(unsigned clear, unsigned patch)
    {
        assert(gpu.Begin(a, nullptr));
        gpu.Clear(1, clear, 1, 0, nullptr, 0, state);
        Quad(0, 0, patch, false);
        gpu.End();
    }

    void Sample()
    {
        assert(gpu.Begin(b, nullptr));
        gpu.Clear(1, Background, 1, 0, nullptr, 0, state);
        gpu.SetTexture(0, &a);
        Quad(0, 0, 0xffffffff, true, .25f, .25f);
        Quad(Half, 0, 0xffffffff, true, .75f, .25f);
        gpu.SetTexture(0, nullptr);
        gpu.SetTexture(0, &a);
        Quad(0, Half, 0xffffffff, true, .25f, .75f);
        Quad(Half, Half, 0xffffffff, true, .75f, .75f);
        gpu.End();
    }

    void Check(const Pixels &pixels, int x, int y, unsigned expected)
    {
        const unsigned got = pixels[y * Size + x];
        if (got != expected)
            std::fprintf(stderr, "target pixel (%d,%d): %08x expected %08x\n", x, y, got, expected);
        assert(got == expected);
    }

    void CheckB(unsigned clear, unsigned patch)
    {
        gpu.Sync(b, false); // Validation readback is outside measured interval.
        Check(b_pixels, Half / 2, Half / 2, patch);
        Check(b_pixels, Half + Half / 2, Half / 2, clear);
        Check(b_pixels, Half / 2, Half + Half / 2, clear);
        Check(b_pixels, Half + Half / 2, Half + Half / 2, clear);
    }

    void InteriorCpuAccess()
    {
        constexpr unsigned clear = 0x7abb123c, patch = 0x53e85319, modified = 0x681bd9f2;
        Paint(clear, patch);
        // Switch to B, leaving A resident but inactive. A GDI access can
        // address a pixel inside a row rather than the surface base.
        assert(gpu.Begin(b, nullptr));
        gpu.Clear(1, Background, 1, 0, nullptr, 0, state);
        gpu.End();
        const auto before = HostVulkan::Statistics();
        const size_t offset = Half / 2 * Size + Half / 2;
        gpu.CpuAccess(a.bits + offset * sizeof(unsigned), true);
        const auto after = HostVulkan::Statistics();
        assert(after.readbacks == before.readbacks + 1);
        Check(a_pixels, Half / 2, Half / 2, patch);
        Check(a_pixels, Half + Half / 2, Half / 2, clear);
        a_pixels[offset] = modified;
        Sample();
        CheckB(clear, modified);
    }

    void ActiveTarget(bool enabled)
    {
        constexpr unsigned clear = 0x835b9dc2, patch = 0x2fef4567;
        assert(gpu.Begin(a, nullptr));
        gpu.Clear(1, clear, 1, 0, nullptr, 0, state);
        Quad(0, 0, patch, false);
        // The active target must be sampled without reading an image which is
        // simultaneously attached for writing. Sample only its existing patch.
        const auto before = HostVulkan::Statistics();
        gpu.SetTexture(0, &a);
        Quad(Half, Half, 0xffffffff, true, .25f, .25f);
        gpu.End();
        const auto after = HostVulkan::Statistics();
        if (enabled) assert(after.readbacks == before.readbacks);
        gpu.Sync(a, false);
        Check(a_pixels, Half / 2, Half / 2, patch);
        Check(a_pixels, Half + Half / 2, Half / 2, clear);
        Check(a_pixels, Half / 2, Half + Half / 2, clear);
        Check(a_pixels, Half + Half / 2, Half + Half / 2, patch);
    }

    void Release()
    {
        gpu.Release(a.bits, a_pixels.size() * sizeof(unsigned));
        gpu.Release(b.bits, b_pixels.size() * sizeof(unsigned));
    }
};

double Seconds(clockid_t clock)
{
    timespec ts{};
    assert(clock_gettime(clock, &ts) == 0);
    return double(ts.tv_sec) + double(ts.tv_nsec) * 1e-9;
}
}

int main()
{
    Pixels reference;
    constexpr int Iterations = 16;
    for (bool enabled : {false, true})
    {
        if (enabled) unsetenv("NEO98_VULKAN_NO_TARGET_SAMPLE");
        else setenv("NEO98_VULKAN_NO_TARGET_SAMPLE", "1", 1);
        auto *gpu = HostVulkan::Install();
        if (!gpu) return 77;
        Fixture f(*gpu);
        // Warm both targets, pipeline and descriptors before measuring.
        f.Paint(0x783d19a7, 0x4eac56b8);
        f.Sample();
        f.CheckB(0x783d19a7, 0x4eac56b8);
        f.Paint(0xf1783be2, 0x1d34bfe7);
        f.Sample();
        f.CheckB(0xf1783be2, 0x1d34bfe7);

        // CPU writes invalidate the previous rendered contents and any sampled
        // view or upload, even without a change to the guest generation.
        gpu->Sync(f.a, true);
        std::fill(f.a_pixels.begin(), f.a_pixels.end(), 0x5217d4a6);
        f.Sample();
        f.CheckB(0x5217d4a6, 0x5217d4a6);
        f.Paint(0x81ba5c12, 0xc1235498);
        f.Sample();
        f.CheckB(0x81ba5c12, 0xc1235498);
        f.InteriorCpuAccess();
        f.ActiveTarget(enabled);

        // Repeated target switches, GPU writes and texture binds. No test
        // validation touches guest pixels until after we capture the counts.
        unsigned clear = 0, patch = 0;
        const auto before = HostVulkan::Statistics();
        const double wall = Seconds(CLOCK_MONOTONIC), cpu = Seconds(CLOCK_PROCESS_CPUTIME_ID);
        for (int i = 0; i < Iterations; ++i)
        {
            clear = 0x726f1943 + unsigned(i) * 0x010201;
            patch = 0x9e31e401 + unsigned(i) * 0x020103;
            f.Paint(clear, patch);
            f.Sample();
        }
        gpu->Flush();
        const double elapsed_wall = Seconds(CLOCK_MONOTONIC) - wall;
        const double elapsed_cpu = Seconds(CLOCK_PROCESS_CPUTIME_ID) - cpu;
        const auto after = HostVulkan::Statistics();
        const auto readbacks = after.readbacks - before.readbacks;
        std::printf("ANDROID TARGET %s iterations=%d size=%d wall=%.6f cpu=%.6f readbacks=%llu\n",
                    enabled ? "enabled" : "disabled", Iterations, Size, elapsed_wall, elapsed_cpu, readbacks);
        assert(enabled ? readbacks == 0 : readbacks >= Iterations);
        f.CheckB(clear, patch);
        if (!enabled) reference = f.b_pixels;
        else
        {
            assert(reference.size() == f.b_pixels.size());
            for (size_t i = 0; i < reference.size(); ++i)
            {
                if (f.b_pixels[i] != reference[i])
                    std::fprintf(stderr, "target mismatch (%zu,%zu): %08x vs %08x\n",
                                 i % Size, i / Size, f.b_pixels[i], reference[i]);
                assert(f.b_pixels[i] == reference[i]);
            }
        }
        f.Release();
        HostVulkan::EndSession();
        std::printf("ANDROID TARGET %s PASS\n", enabled ? "enabled" : "disabled");
    }
    std::puts("ANDROID TARGET PIXELS PASS: identical readback");
}
