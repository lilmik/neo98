// SPDX-License-Identifier: GPL-2.0-or-later
// Compare device readbacks with and without Android small-draw batching and binding reuse.
#include "../../../src/gpu_backend.h"
#include "../../../tools/host_vulkan.h"
#include "../../../tools/vulkan_batch.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>

#ifdef NDEBUG
#error This fixture requires assertions
#endif

namespace
{
constexpr int Size = 96;
constexpr unsigned Background = 0xff000000;
using Pixels = std::array<unsigned, Size * Size>;

struct Vertex
{
    float x, y, z, rhw;
    unsigned color;
    float u, v;
};

Vertex At(float x, float y, unsigned color)
{
    return {x, y, .5f, 1, color, .5f, .5f};
}

Gpu::Surface Bgra(unsigned *pixels, int w, int h, unsigned handle)
{
    Gpu::Surface s;
    s.bits = reinterpret_cast<unsigned char *>(pixels);
    s.width = w;
    s.height = h;
    s.pitch = w * 4;
    s.bit_count = 32;
    s.r_mask = 0xff0000;
    s.g_mask = 0xff00;
    s.b_mask = 0xff;
    s.a_mask = 0xff000000;
    s.owner = 1;
    s.handle = handle;
    s.generation = 1;
    return s;
}

struct Fixture
{
    Gpu::Backend &gpu;
    Pixels pixels{};
    Gpu::Surface target = Bgra(pixels.data(), Size, Size, 0);
    Gpu::State state;
    bool merge;
    bool rebind;

    Fixture(Gpu::Backend &gpu, bool merge, bool rebind) : gpu(gpu), merge(merge), rebind(rebind)
    {
        state.viewport_width = state.viewport_height = Size;
        state.render[22] = 1; // no culling
        state.stage[0][1] = state.stage[0][4] = 2;
        state.stage[0][2] = state.stage[0][5] = 0; // SELECTARG1 DIFFUSE
        state.stage[1][1] = 1;
    }

    void Draw(const Vertex *vertices, unsigned count, unsigned primitive, unsigned triangles,
              const unsigned short *indices = nullptr, unsigned index_count = 0, unsigned base = 0,
              unsigned fvf = 0x144)
    {
        Gpu::Draw draw;
        draw.primitive = primitive;
        draw.fvf = fvf;
        draw.stride = sizeof(Vertex);
        draw.vertices = reinterpret_cast<const unsigned char *>(vertices);
        draw.vertex_count = count;
        draw.primitive_count = triangles;
        draw.indices = indices;
        draw.index_count = index_count;
        draw.base_vertex = base;
        gpu.Draw(draw, state);
    }

    void Fan(float x, float y, float w, float h, unsigned color)
    {
        const Vertex v[] = {At(x, y, color), At(x+w, y, color),
                            At(x+w, y+h, color), At(x, y+h, color)};
        Draw(v, 4, Gpu::TriangleFan, 2);
    }

    void Strip(float x, float y, float w, float h, unsigned color)
    {
        const Vertex v[] = {At(x, y, color), At(x+w, y, color),
                            At(x, y+h, color), At(x+w, y+h, color)};
        Draw(v, 4, Gpu::TriangleStrip, 2);
    }

    void List(float x, float y, float w, float h, unsigned color)
    {
        const Vertex v[] = {At(x, y, color), At(x+w, y, color), At(x+w, y+h, color),
                            At(x, y, color), At(x+w, y+h, color), At(x, y+h, color)};
        Draw(v, 6, Gpu::TriangleList, 2);
    }

    void Check(int x, int y, unsigned expected)
    {
        const unsigned got = pixels[y * Size + x];
        if (got != expected)
            std::fprintf(stderr, "batch pixel (%d,%d): %08x expected %08x, merge=%d rebind=%d\n",
                         x, y, got, expected, merge, rebind);
        assert(got == expected);
    }

    void Opaque()
    {
        // Lists can merge even on drivers that retain native strip/fan topology.
        // Changing disabled blend factors must reuse the same pipeline.
        List(2, 2, 12, 12, 0xffff0000);
        auto before = HostVulkan::Statistics();
        state.render[19] = 5;
        state.render[20] = 6;
        state.render[171] = 2;
        state.render[206] = 1;
        state.render[207] = 2;
        state.render[208] = 1;
        state.render[209] = 3;
        List(18, 2, 12, 12, 0xff00ff00);
        auto after = HostVulkan::Statistics();
        assert(after.pipelines == before.pipelines && after.draws == before.draws + 1);
        assert(after.merged_draws == before.merged_draws + unsigned(merge));
    }

    void Alpha()
    {
        state.render[27] = 1;
        state.render[19] = 5; // SRCALPHA
        state.render[20] = 6; // INVSRCALPHA
        state.render[171] = 1;
        state.render[206] = 0;
        Fan(34, 2, 16, 16, 0x80ff0000);
        Strip(40, 6, 16, 16, 0x800000ff);
        state.render[27] = 0;
    }

    void Winding()
    {
        state.render[22] = 3; // back-face culling, clockwise front face
        Fan(2, 20, 12, 12, 0xffffff00);
        Strip(18, 20, 12, 12, 0xffff00ff);
        // Nonzero base and reused index vertices. The sentinel must not be read.
        constexpr unsigned color = 0xff00ffff;
        const Vertex indexed[] = {At(0, 0, 0xffffffff), At(34, 20, color), At(34, 32, color),
                                  At(46, 20, color), At(46, 32, color)};
        const unsigned short indices[] = {0, 2, 1, 2, 3, 1};
        Draw(indexed, 5, Gpu::TriangleList, 2, indices, 6, 1);
        const Vertex back[] = {At(50, 20, color), At(50, 32, color), At(62, 20, color)};
        Draw(back, 3, Gpu::TriangleList, 1);
        state.render[22] = 1;
    }

    void DynamicState()
    {
        state.render[174] = 1;
        const int left[] = {2, 36, 10, 52}, right[] = {14, 36, 22, 52};
        std::copy_n(left, 4, state.scissor);
        List(2, 36, 20, 16, 0xffff0000);
        std::copy_n(right, 4, state.scissor);
        List(2, 36, 20, 16, 0xff00ff00);
        state.render[174] = 0;

        // Identical clip-space positions map to different viewport origins.
        state.viewport_width = state.viewport_height = 16;
        state.viewport_x = 28;
        state.viewport_y = 36;
        const Vertex clip[] = {At(-.75f, .75f, 0xff6248a3), At(.75f, .75f, 0xff6248a3),
                               At(.75f, -.75f, 0xff6248a3), At(-.75f, -.75f, 0xff6248a3)};
        Draw(clip, 4, Gpu::TriangleFan, 2, nullptr, 0, 0, 0x4142);
        state.viewport_x = 48;
        Draw(clip, 4, Gpu::TriangleFan, 2, nullptr, 0, 0, 0x4142);
        state.viewport_x = state.viewport_y = 0;
        state.viewport_width = state.viewport_height = Size;
    }

    void ClearAndTexture()
    {
        List(2, 56, 18, 12, 0xffffffff);
        const int rect[] = {6, 56, 16, 68};
        gpu.Clear(1, 0xff428894, 1, 0, rect, 1, state);
        List(10, 58, 12, 8, 0xffc9c631);

        unsigned texel1 = 0xff1050f0, texel2 = 0xffd06015;
        auto first = Bgra(&texel1, 1, 1, 1);
        auto second = Bgra(&texel2, 1, 1, 2);
        state.stage[0][2] = state.stage[0][5] = 2; // SELECTARG1 TEXTURE
        state.stage[0][16] = state.stage[0][17] = 1;
        gpu.SetTexture(0, &first);
        List(28, 56, 12, 12, 0xffffffff);
        List(42, 56, 12, 12, 0xffffffff);
        gpu.SetTexture(0, &second); // fresh upload must flush pending first draws
        List(56, 56, 12, 12, 0xffffffff);
        gpu.SetTexture(0, &first); // cached view must still form a barrier
        List(70, 56, 12, 12, 0xffffffff);
        gpu.SetTexture(0, nullptr);
        state.stage[0][2] = state.stage[0][5] = 0;
    }

    void Rollover()
    {
        // 9 triangles per draw keep the disabled run inexpensive while
        // overflowing the batching capacity in one run of identical bindings.
        constexpr unsigned vertices = 27;
        constexpr unsigned per_batch = HostVulkan::TriangleBatch::Limit / vertices;
        constexpr unsigned draws = per_batch + 7;
        auto before = HostVulkan::Statistics();
        for (unsigned i = 0; i < draws; ++i)
        {
            Vertex triangle[vertices];
            const float x = i < per_batch ? 2.f : 44.f;
            const bool boundary = i == per_batch - 1 || i == per_batch;
            const float y = boundary ? 90.f : 74.f;
            const float h = boundary ? 5.f : 14.f;
            unsigned color = i < per_batch ? 0xff126896 : 0xffea7c39;
            if (boundary) color = i == per_batch - 1 ? 0xffb24617 : 0xff17a4bd;
            for (unsigned t = 0; t < vertices / 3; ++t)
            {
                triangle[3*t] = At(x + 4*t, y, color);
                triangle[3*t+1] = At(x + 4*t+3, y, color);
                triangle[3*t+2] = At(x + 4*t, y+h, color);
            }
            Draw(triangle, vertices, Gpu::TriangleList, vertices / 3);
        }
        auto after = HostVulkan::Statistics();
        assert(after.draws == before.draws + draws);
        // The first capacity-limited batch plus the seven remaining draws.
        assert(after.merged_draws == before.merged_draws + (merge ? draws - 2 : 0));
    }

    void PassBindings()
    {
        // Finish the earlier draws, then submit three individually emitted lists
        // with identical bindings on either side of a real render-pass boundary.
        gpu.Flush();
        auto before = HostVulkan::Statistics();
        List(70, 20, 10, 10, 0xff4e357a);
        const int rect[] = {94, 0, 96, 2};
        // Clear emits the pending triangle batch without ending the pass.
        gpu.Clear(1, Background, 1, 0, rect, 1, state);
        auto first = HostVulkan::Statistics();
        assert(first.binding_writes == before.binding_writes + 7);
        assert(first.binding_skips == before.binding_skips);

        List(84, 20, 10, 10, 0xff2869b2);
        gpu.Flush();
        auto second = HostVulkan::Statistics();
        const auto writes = second.binding_writes - first.binding_writes;
        const auto skips = second.binding_skips - first.binding_skips;
        assert(writes + skips == 7);
        assert(rebind ? skips == 0 : skips > 0);

        // All seven bindings must be established again in the new pass,
        // even if their values (including a recycled vertex buffer) match.
        List(70, 34, 10, 10, 0xff94c52e);
        gpu.Flush();
        auto third = HostVulkan::Statistics();
        assert(third.binding_writes == second.binding_writes + 7);
        assert(third.binding_skips == second.binding_skips);
    }

    void Run()
    {
        assert(gpu.Begin(target, nullptr));
        gpu.Clear(1, Background, 1, 0, nullptr, 0, state);
        Opaque();
        Alpha();
        Winding();
        DynamicState();
        ClearAndTexture();
        // A real end-of-run barrier before checking the exact rollover count.
        gpu.Flush();
        Rollover();
        PassBindings();
        gpu.End();
        gpu.Sync(target, false);

        Check(6, 6, 0xffff0000);
        Check(22, 6, 0xff00ff00);
        const unsigned overlap = pixels[10 * Size + 44];
        // SRCALPHA / INVSRCALPHA, red first and then blue over black.
        assert(((overlap >> 16) & 255) >= 63 && ((overlap >> 16) & 255) <= 65);
        assert((overlap & 255) >= 127 && (overlap & 255) <= 129);
        Check(5, 23, 0xffffff00);
        Check(11, 29, 0xffffff00);
        Check(21, 23, 0xffff00ff);
        Check(27, 29, 0xffff00ff);
        Check(37, 23, 0xff00ffff);
        Check(43, 29, 0xff00ffff);
        Check(53, 23, Background);
        Check(74, 24, 0xff4e357a);
        Check(88, 24, 0xff2869b2);
        Check(74, 38, 0xff94c52e);
        Check(6, 44, 0xffff0000);
        Check(12, 44, Background);
        Check(18, 44, 0xff00ff00);
        Check(36, 44, 0xff6248a3);
        Check(56, 44, 0xff6248a3);
        Check(46, 44, Background);
        Check(4, 60, 0xffffffff);
        Check(8, 60, 0xff428894);
        Check(14, 60, 0xffc9c631);
        Check(32, 60, 0xff1050f0);
        Check(46, 60, 0xff1050f0);
        Check(60, 60, 0xffd06015);
        Check(74, 60, 0xff1050f0);
        Check(3, 77, 0xff126896);
        Check(45, 77, 0xffea7c39);
        Check(3, 91, 0xffb24617);
        Check(45, 91, 0xff17a4bd);
        Check(42, 77, Background);
        Check(95, 95, Background);
    }
};
}

int main()
{
    Pixels reference{};
    unsigned long long reference_draws = 0;
    for (bool merge : {false, true})
    {
        if (merge) unsetenv("NEO98_VULKAN_NO_MERGE");
        else setenv("NEO98_VULKAN_NO_MERGE", "1", 1);
        HostVulkan::AndroidStats forced{};
        for (bool rebind : {true, false})
        {
            if (rebind) setenv("NEO98_VULKAN_REBIND", "1", 1);
            else unsetenv("NEO98_VULKAN_REBIND");
            auto *gpu = HostVulkan::Install();
            if (!gpu) return 77;
            Fixture fixture(*gpu, merge, rebind);
            fixture.Run();
            const auto stats = HostVulkan::Statistics();
            if (merge) assert(stats.merged_draws > 0);
            else assert(stats.merged_draws == 0);

            if (!merge && rebind)
            {
                reference_draws = stats.draws;
                reference = fixture.pixels;
            }
            else
            {
                assert(stats.draws == reference_draws);
                for (size_t i = 0; i < reference.size(); ++i)
                {
                    if (fixture.pixels[i] != reference[i])
                        std::fprintf(stderr, "batch mismatch (%zu,%zu): %08x vs %08x, merge=%d rebind=%d\n",
                                     i % Size, i / Size, fixture.pixels[i], reference[i], merge, rebind);
                    assert(fixture.pixels[i] == reference[i]);
                }
            }

            if (rebind)
            {
                forced = stats;
                const auto submitted_draws = stats.draws - stats.merged_draws;
                assert(stats.binding_skips == 0);
                assert(stats.binding_writes >= 7 * submitted_draws);
                assert(stats.binding_writes <= 8 * submitted_draws);
            }
            else
            {
                assert(stats.merged_draws == forced.merged_draws);
                assert(stats.binding_writes < forced.binding_writes);
                assert(stats.binding_skips == forced.binding_writes - stats.binding_writes);
                std::printf("ANDROID BATCH %s PASS draws=%llu merged=%llu pipelines=%llu\n",
                            merge ? "enabled" : "disabled", stats.draws, stats.merged_draws, stats.pipelines);
                std::printf("ANDROID BINDINGS %s PASS writes=%llu forced=%llu skips=%llu\n",
                            merge ? "merged" : "unmerged", stats.binding_writes,
                            forced.binding_writes, stats.binding_skips);
            }
            gpu->Release(fixture.target.bits, fixture.pixels.size() * sizeof(unsigned));
            HostVulkan::EndSession();
        }
    }
    std::puts("ANDROID BATCH PIXELS PASS: identical readback");
    std::puts("ANDROID BINDINGS PIXELS PASS: identical readback");
}
