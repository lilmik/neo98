// SPDX-License-Identifier: GPL-2.0-or-later
// Compare Android fixed-function vertex execution with the CPU converter.
#include "../../../src/gpu_backend.h"
#include "../../../tools/host_vulkan.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef NDEBUG
#error This fixture requires assertions
#endif

namespace
{
constexpr unsigned Size = 128;
constexpr unsigned Tiles = 12;
constexpr unsigned Background = 0xff000000;
using Pixels = std::array<unsigned, Size * Size>;
using Images = std::array<Pixels, 4>;

struct Screen
{
    float x, y, z, rhw;
    unsigned diffuse, specular;
    float u, v;
};

struct Model
{
    float x, y, z, nx, ny, nz;
    unsigned diffuse, specular;
    float u, v;
};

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

void Identity(float *matrix)
{
    for (unsigned i = 0; i < 16; ++i)
        matrix[i] = i % 5 == 0 ? 1.f : 0.f;
}

unsigned Bits(float value)
{
    unsigned bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

// In D3D the pixel centres are at integer coordinates. None of these triangle
// edges passes through a centre, even after adding the half-pixel correction.
Screen TileVertex(unsigned tile, unsigned corner)
{
    constexpr unsigned colors[] = {0xffff6040, 0xff40e080, 0xff6080ff};
    const float x = 4.25f + 10 * (tile % Tiles) + (corner == 1 ? 5.f : 0.f);
    const float y = 4.125f + 10 * (tile / Tiles) + (corner == 2 ? 6.f : 0.f);
    const float u = (tile % 2) ? .75f : .25f;
    const float v = (tile / Tiles % 2) ? .75f : .25f;
    return {x, y, .5f, 1.f, colors[corner], 0xff203060, u, v};
}

struct Fixture
{
    Gpu::Backend &gpu;
    bool direct;
    Images images{};
    Pixels depths{};
    Gpu::State state;

    Fixture(Gpu::Backend &gpu, bool direct) : gpu(gpu), direct(direct) {}

    void Reset()
    {
        state = {};
        state.viewport_width = state.viewport_height = Size;
        state.render[22] = 1; // no culling
        state.render[9] = 2; // Gouraud
        state.stage[0][1] = state.stage[0][4] = 2;
        state.stage[0][2] = state.stage[0][5] = 0; // SELECTARG1 DIFFUSE
        state.stage[1][1] = 1;
        Identity(state.world[0]);
        Identity(state.view);
        Identity(state.projection);
        Identity(state.texture[0]);
    }

    template<class Vertex>
    void Draw(const std::vector<Vertex> &vertices, unsigned fvf, unsigned first,
              const std::vector<unsigned short> *indices = nullptr)
    {
        Gpu::Draw draw;
        draw.primitive = Gpu::TriangleList;
        draw.fvf = fvf;
        draw.stride = sizeof(Vertex);
        draw.vertex_count = unsigned(vertices.size());
        draw.vertices = reinterpret_cast<const unsigned char *>(vertices.data());
        if (indices)
        {
            draw.indices = indices->data();
            draw.index_count = unsigned(indices->size());
            draw.primitive_count = draw.index_count / 3;
            draw.base_vertex = first;
        }
        else
        {
            draw.first_vertex = first;
            draw.primitive_count = (draw.vertex_count - first) / 3;
        }
        assert(Gpu::VertexLayout::Of(fvf).stride == sizeof(Vertex));
        assert(draw.primitive_count * 3 > 384);
        const auto before = HostVulkan::Statistics();
        gpu.Draw(draw, state);
        const auto after = HostVulkan::Statistics();
        const bool screen = Gpu::VertexLayout::Of(fvf).transformed;
        assert(after.direct_tnl == before.direct_tnl + unsigned(direct && !screen));
        assert(after.direct_screen == before.direct_screen + unsigned(direct && screen));
    }

    void BindTexture(Gpu::Surface &texture)
    {
        state.stage[0][1] = 4; // MODULATE TEXTURE * DIFFUSE
        state.stage[0][2] = 2;
        state.stage[0][3] = 0;
        state.stage[0][13] = state.stage[0][14] = 1;
        state.stage[0][16] = state.stage[0][17] = 1; // point sample
        gpu.SetTexture(0, &texture);
    }

    void Finish(Gpu::Surface &target)
    {
        gpu.SetTexture(0, nullptr);
        gpu.End();
        gpu.Sync(target, false);
        gpu.Release(target.bits, Size * Size * 4);
    }

    void ScreenTexture()
    {
        Reset();
        auto target = Bgra(images[0].data(), Size, Size, 1);
        assert(gpu.Begin(target, nullptr));
        gpu.Clear(1, Background, 1, 0, nullptr, 0, state);
        unsigned texels[] = {0xffffffff, 0xff20f080, 0xfff02040, 0xff2060f0};
        auto texture = Bgra(texels, 2, 2, 2);
        BindTexture(texture);
        // A nonzero first vertex discards the sentinel triangle. The real
        // triangles carry both Gouraud colours and different reciprocal W.
        std::vector<Screen> vertices = {{0, 0, .5f, 1, 0xffff00ff, 0, 0, 0},
                                        {127, 0, .5f, 1, 0xffff00ff, 0, 0, 0},
                                        {0, 127, .5f, 1, 0xffff00ff, 0, 0, 0}};
        for (unsigned tile = 0; tile < Tiles * Tiles; ++tile)
            for (unsigned corner = 0; corner < 3; ++corner)
            {
                auto v = TileVertex(tile, corner);
                v.rhw = corner == 0 ? 1 : corner == 1 ? .5f : .25f;
                vertices.push_back(v);
            }
        Draw(vertices, 0x1c4, 3);
        Finish(target);
        gpu.Release(texture.bits, sizeof texels);
        assert(images[0][5 * Size + 5] != images[0][5 * Size + 15]);
        assert(images[0][5 * Size + 5] != images[0][7 * Size + 5]);
    }

    static Model ToModel(const Screen &v, unsigned corner)
    {
        // World-view scales X and Y differently and translates their origin;
        // projection uses eye Z as clip W. Undo those transforms to place the
        // same tile geometry at the requested position with varying depth.
        const float z = .5f + .125f * corner;
        const float x = ((v.x * 2 / Size - 1) * z - .125f) * 2;
        const float y = ((1 - v.y * 2 / Size) * z + .125f) * .5f;
        return {x, y, z, corner == 0 ? .375f : -.125f, .25f, -1,
                v.diffuse, v.specular, v.u, v.v};
    }

    void LitModel()
    {
        Reset();
        auto target = Bgra(images[1].data(), Size, Size, 1);
        assert(gpu.Begin(target, nullptr));
        gpu.Clear(1, Background, 1, 0, nullptr, 0, state);
        unsigned texels[] = {0xffd070e0, 0xff50f080, 0xfff0d040, 0xff70a0f0};
        auto texture = Bgra(texels, 2, 2, 2);
        BindTexture(texture);
        state.world[0][0] = .5f;
        state.world[0][5] = 2;
        state.world[0][12] = .125f;
        state.view[13] = -.125f;
        state.projection[10] = .5f;
        state.projection[11] = 1;
        state.projection[15] = 0;
        state.texture[0][8] = .5f; // shift U by half a texture via the D3D matrix
        state.stage[0][24] = 2;
        state.render[137] = 1; // lighting
        state.render[143] = 1; // normalize normals
        state.render[141] = 1; // COLORVERTEX: diffuse from vertex, emissive from specular
        state.render[145] = 1;
        state.render[148] = 2;
        state.render[139] = 0xff404040; // global ambient
        state.material.ambient[0] = state.material.ambient[1] = state.material.ambient[2] = .25f;
        state.lights[0].enabled = true;
        state.lights[0].type = 1;
        state.lights[0].position[0] = .25f;
        state.lights[0].position[1] = -.125f;
        state.lights[0].position[2] = -.5f;
        state.lights[0].range = 4;
        state.lights[0].attenuation[0] = 1;
        state.lights[0].attenuation[1] = .25f;
        state.lights[0].diffuse[0] = 1;
        state.lights[0].diffuse[1] = .75f;
        state.lights[0].diffuse[2] = .5f;
        state.lights[1].enabled = true;
        state.lights[1].type = 3;
        state.lights[1].diffuse[0] = .125f;
        state.lights[1].diffuse[1] = .25f;
        state.lights[1].diffuse[2] = .25f;
        state.render[28] = 1;
        state.render[140] = 3; // linear vertex fog (range-based)
        state.render[48] = 1;
        state.render[34] = 0xff183048;
        state.render[36] = Bits(.25f);
        state.render[37] = Bits(1.75f);

        // Indices start at 2 on top of a nonzero base vertex. Both offsets
        // must be applied when uploading only the occupied range.
        std::vector<Model> vertices(5, ToModel(TileVertex(0, 0), 0));
        std::vector<unsigned short> indices;
        // Reverse the order of tiles in the index stream and reuse a triangle
        // so the submitted indices differ from the underlying vertex order.
        for (unsigned tile = 0; tile < Tiles * Tiles; ++tile)
            for (unsigned corner = 0; corner < 3; ++corner)
                vertices.push_back(ToModel(TileVertex(tile, corner), corner));
        for (unsigned tile = Tiles * Tiles; tile > 0; --tile)
            for (unsigned corner = 0; corner < 3; ++corner)
                indices.push_back(static_cast<unsigned short>(2 + (tile - 1) * 3 + (corner + 1) % 3));
        indices.insert(indices.end(), {2, 3, 4});
        Draw(vertices, 0x1d2, 3, &indices);
        Finish(target);
        gpu.Release(texture.bits, sizeof texels);
        assert(images[1][5 * Size + 5] != images[1][5 * Size + 15]);
        assert(images[1][5 * Size + 5] != images[1][7 * Size + 5]);
    }

    void WDepth()
    {
        Reset();
        auto target = Bgra(images[2].data(), Size, Size, 1);
        Gpu::Surface depth = Bgra(depths.data(), Size, Size, 3);
        depth.depth = true;
        depth.z_bits = 24;
        depth.stencil_bits = 8;
        assert(gpu.Begin(target, &depth));
        gpu.Clear(7, Background, 1, 0, nullptr, 0, state);
        state.render[7] = 2; // W buffer
        state.render[14] = 1;
        state.render[23] = 2; // LESS
        state.w_near = 1;
        state.w_far = 5;
        state.render[28] = 1;
        state.render[35] = 3; // linear table fog
        state.render[34] = 0xff0000ff;
        state.render[36] = Bits(1.f);
        state.render[37] = Bits(5.f);
        std::vector<Screen> near, far;
        for (unsigned tile = 0; tile < Tiles * Tiles; ++tile)
            for (unsigned corner = 0; corner < 3; ++corner)
            {
                Screen a = TileVertex(tile, corner), b = a;
                // Nearer W with farther Z: the green triangle must fail its
                // depth test even though its Z is numerically smaller.
                a.z = .8f;
                a.rhw = .5f;
                a.diffuse = 0xffff0000;
                b.z = .1f;
                b.rhw = .25f;
                b.diffuse = 0xff00ff00;
                near.push_back(a);
                far.push_back(b);
            }
        Draw(near, 0x1c4, 0);
        Draw(far, 0x1c4, 0);
        Finish(target);
        gpu.SyncDepth(depth);
        gpu.Release(depth.bits, Size * Size * 4);
        const unsigned color = images[2][5 * Size + 5];
        assert(std::abs(int((color >> 16) & 255) - 191) <= 2);
        assert(((color >> 8) & 255) == 0);
        assert(std::abs(int(color & 255) - 64) <= 2);
        assert(std::abs(int(depths[5 * Size + 5] & 0xffffff) - 0x400000) <= 2);
    }

    void ClipPlanes()
    {
        Reset();
        auto target = Bgra(images[3].data(), Size, Size, 1);
        assert(gpu.Begin(target, nullptr));
        gpu.Clear(1, Background, 1, 0, nullptr, 0, state);
        state.world[0][0] = .5f;
        state.world[0][5] = 2;
        state.world[0][12] = .125f;
        state.projection[10] = .5f;
        state.projection[11] = 1;
        state.projection[15] = 0;
        state.render[136] = 1; // CLIPPING
        state.render[152] = 63; // CLIPPLANEENABLE: all six planes

        // Clip a projected rectangle to a hexagon. Each plane contributes a
        // distinct edge, expressed in world coordinates with clip W = world Z.
        // Boundaries at quarter/half pixels avoid sample-centre ambiguities.
        constexpr float lo = 32.25f, hi = 95.75f;
        constexpr float sum_lo = 79.5f, sum_hi = 175.5f;
        constexpr float scale = 2.f / Size;
        const float planes[6][4] = {
            {1, 0, 1 - lo * scale, 0},
            {-1, 0, hi * scale - 1, 0},
            {0, -1, 1 - lo * scale, 0},
            {0, 1, hi * scale - 1, 0},
            {1, -1, 2 - sum_lo * scale, 0},
            {-1, 1, sum_hi * scale - 2, 0},
        };
        std::memcpy(state.clip_plane, planes, sizeof planes);
        constexpr unsigned color = 0xff70b0e0;
        Model corners[4];
        for (unsigned i = 0; i < 4; ++i)
        {
            const float x = i & 1 ? 119.25f : 8.25f;
            const float y = i & 2 ? 119.5f : 8.5f;
            const float z = .5f + .125f * i;
            // Undo the world transform and projection; different clip W at
            // each corner exercises perspective interpolation of distances.
            corners[i] = {((x * scale - 1) * z - .125f) * 2,
                          (1 - y * scale) * z * .5f, z,
                          0, 0, -1, color, 0, 0, 0};
        }
        std::vector<Model> vertices = {corners[0], corners[1], corners[2],
                                       corners[2], corners[1], corners[3]};
        // Pad above the Android direct-vertex threshold without overdraw.
        vertices.resize(129 * 3, corners[0]);
        Draw(vertices, 0x1d2, 0);
        Finish(target);

        for (unsigned y = 0; y < Size; ++y)
            for (unsigned x = 0; x < Size; ++x)
            {
                const bool retained = x >= lo && x <= hi && y >= lo && y <= hi &&
                                      x + y >= sum_lo && x + y <= sum_hi;
                const unsigned expected = retained ? color : Background;
                const unsigned actual = images[3][y * Size + x];
                if (actual != expected)
                    std::fprintf(stderr, "clip plane pixel mismatch (%u,%u): expected %08x got %08x\n",
                                 x, y, expected, actual);
                assert(actual == expected);
            }
    }

    void Run()
    {
        ScreenTexture();
        LitModel();
        WDepth();
        ClipPlanes();
        for (unsigned scene = 0; scene < 3; ++scene)
        {
            const auto &pixels = images[scene];
            const auto painted = std::count_if(pixels.begin(), pixels.end(),
                                               [](unsigned p) { return p != Background; });
            assert(painted > 1000 && painted < 4000);
            assert(pixels[0] == Background && pixels.back() == Background);
            assert(pixels[5 * Size + 11] == Background);
            assert(pixels[5 * Size + 5] != Background);
        }
    }
};
}

int main()
{
    Images reference{};
    for (unsigned mode = 0; mode < 4; ++mode)
    {
        const bool request_direct = mode & 1;
        const bool fragment_clip = mode & 2;
        if (request_direct) unsetenv("NEO98_VULKAN_CONVERT_VERTICES");
        else setenv("NEO98_VULKAN_CONVERT_VERTICES", "1", 1);
        if (fragment_clip) setenv("NEO98_VULKAN_FRAGMENT_CLIP", "1", 1);
        else unsetenv("NEO98_VULKAN_FRAGMENT_CLIP");
        auto *gpu = HostVulkan::Install();
        if (!gpu) return 77;
        // Every draw here is a list. Lavapipe must convert even the large
        // draws to clip on the CPU. Keep all pixel and counter assertions.
        const bool cpu_lists = std::getenv("NEO98_VULKAN_CPU_CLIP_LISTS") ||
                               std::strstr(HostVulkan::DeviceName(), "llvmpipe");
        const bool direct = request_direct && !cpu_lists;
        Fixture fixture(*gpu, direct);
        fixture.Run();
        const auto stats = HostVulkan::Statistics();
        assert(stats.direct_screen == (direct ? 3u : 0u));
        assert(stats.direct_tnl == (direct ? 2u : 0u));
        if (mode == 0)
            reference = fixture.images;
        else
        {
            for (unsigned scene = 0; scene < reference.size(); ++scene)
            {
                unsigned maximum = 0;
                for (unsigned i = 0; i < reference[scene].size(); ++i)
                {
                    const unsigned cpu = reference[scene][i];
                    const unsigned gpu_pixel = fixture.images[scene][i];
                    for (unsigned shift = 0; shift < 32; shift += 8)
                    {
                        const unsigned delta = unsigned(std::abs(int((cpu >> shift) & 255) -
                                                                  int((gpu_pixel >> shift) & 255)));
                        maximum = std::max(maximum, delta);
                        if (delta > 2)
                            std::fprintf(stderr, "vertex mode %u scene %u mismatch (%u,%u): reference %08x got %08x\n",
                                         mode, scene, i % Size, i / Size, cpu, gpu_pixel);
                        assert(delta <= 2);
                    }
                }
                std::printf("ANDROID VERTEX scene=%u maximum channel delta=%u fragment_clip=%u\n",
                            scene, maximum, unsigned(fragment_clip || cpu_lists));
            }
        }
        std::printf("ANDROID VERTEX %s PASS direct_tnl=%llu direct_screen=%llu\n",
                    direct ? "direct" : request_direct ? "CPU lists" : "converted",
                    stats.direct_tnl, stats.direct_screen);
        HostVulkan::EndSession();
    }
    unsetenv("NEO98_VULKAN_FRAGMENT_CLIP");
    std::puts("ANDROID CLIP PIXELS PASS");
    std::puts("ANDROID VERTEX PIXELS PASS");
}
