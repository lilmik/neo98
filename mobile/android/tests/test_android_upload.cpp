// SPDX-License-Identifier: GPL-2.0-or-later
// Device-side Vulkan texture sampling. Run after linking the Android backend.
#include "../../../src/gpu_backend.h"
#include "../../../tools/host_vulkan.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

#ifdef NDEBUG
#error This fixture requires assertions
#endif

namespace
{
constexpr unsigned Background = 0x9a2617c3;

class GuardedRows
{
    const size_t page = size_t(sysconf(_SC_PAGESIZE));
    void *mapping = nullptr;
public:
    unsigned char *bits = nullptr;
    explicit GuardedRows(size_t bytes)
    {
        assert(bytes && bytes < page);
        mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        assert(mapping != MAP_FAILED);
        auto *end = static_cast<unsigned char *>(mapping) + page;
        assert(mprotect(end, page, PROT_NONE) == 0);
        bits = end - bytes;
        memset(bits, 0xa5, bytes);
    }
    ~GuardedRows() { assert(munmap(mapping, page * 2) == 0); }
};

Gpu::Surface Bgra(unsigned char *bits, int w, int h, int pitch, unsigned handle)
{
    Gpu::Surface s;
    s.bits = bits;
    s.width = w; s.height = h; s.pitch = pitch;
    s.bit_count = 32;
    s.r_mask = 0xff0000; s.g_mask = 0xff00; s.b_mask = 0xff; s.a_mask = 0xff000000;
    s.owner = 1; s.handle = handle; s.generation = 1;
    return s;
}

void Fill(Gpu::Surface &s, unsigned color, int slice = 0)
{
    for (int y = 0; y < s.height; ++y)
        for (int x = 0; x < s.width; ++x)
            memcpy(s.bits + size_t(slice * s.height + y) * s.pitch + x * 4, &color, 4);
}

enum class Path { Bgra, BC, Decode };
struct Fixture
{
    Gpu::Backend &gpu;
    bool native, require_bc;
    std::array<unsigned, 32 * 32> pixels{};
    Gpu::Surface target = Bgra(reinterpret_cast<unsigned char *>(pixels.data()), 32, 32, 128, 0);

    unsigned Sample(const Gpu::Surface *texture, float u = .5f, float v = .5f, float w = .5f,
                    unsigned lod = 0, bool key = false)
    {
        Gpu::State state;
        state.viewport_width = state.viewport_height = 32;
        state.render[22] = 1;
        state.render[41] = key;
        state.render[168] = 15;
        state.stage[0][1] = state.stage[0][4] = 2;
        state.stage[0][2] = state.stage[0][5] = 2; // select sampled RGB and alpha
        state.stage[0][16] = state.stage[0][17] = 1; // nearest
        state.stage[0][18] = lod ? 2 : 0;
        state.stage[0][20] = lod;
        state.stage[1][1] = 1;
        struct Vertex { float x, y, z, rhw; unsigned color; float u, v, w; };
        const Vertex triangle[] = {{2, 2, .5f, 1, 0xffffffff, u, v, w},
                                   {30, 2, .5f, 1, 0xffffffff, u, v, w},
                                   {2, 30, .5f, 1, 0xffffffff, u, v, w}};
        Gpu::Draw draw;
        draw.primitive = Gpu::TriangleList;
        draw.fvf = 0x10144; // XYZRHW, diffuse, one three-component texture coordinate
        draw.stride = sizeof(Vertex);
        draw.vertices = reinterpret_cast<const unsigned char *>(triangle);
        draw.vertex_count = 3;
        draw.primitive_count = 1;
        assert(gpu.Begin(target, nullptr));
        gpu.Clear(1, Background, 1, 0, nullptr, 0, state);
        gpu.SetTexture(0, texture);
        gpu.Draw(draw, state);
        gpu.End();
        gpu.Sync(target, false);
        return pixels[10 * 32 + 10];
    }
    void Check(const Gpu::Surface *texture, unsigned expected, float u = .5f, float v = .5f,
               float w = .5f, unsigned lod = 0, bool key = false)
    {
        unsigned got = Sample(texture, u, v, w, lod, key);
        if (got != expected)
            std::fprintf(stderr, "sample %u (%f,%f,%f), mip %u: %08x expected %08x\n",
                         texture ? texture->handle : 0, u, v, w, lod, got, expected);
        assert(got == expected);
    }
    void Uploaded(HostVulkan::AndroidStats before, Path path, bool optional_bc = false)
    {
        const auto after = HostVulkan::Statistics();
        assert(after.uploads == before.uploads + 1);
        const auto bgra = after.native_bgra_uploads - before.native_bgra_uploads;
        const auto bc = after.native_bc_uploads - before.native_bc_uploads;
        const auto decoded = after.decoded_uploads - before.decoded_uploads;
        assert(bgra + bc + decoded == 1);
        if (!native || path == Path::Decode) assert(decoded == 1);
        else if (path == Path::Bgra) assert(bgra == 1);
        else if (require_bc && !optional_bc) assert(bc == 1);
        else assert(bc + decoded == 1);
    }
    void Reused(HostVulkan::AndroidStats before)
    {
        auto after = HostVulkan::Statistics();
        assert(after.uploads == before.uploads && after.texture_hits > before.texture_hits);
    }
};

void TestBgra(Fixture &f)
{
    // An odd, unaligned pitch and an inaccessible final row tail.
    GuardedRows rows(2 * 23 + 20);
    auto s = Bgra(rows.bits, 5, 3, 23, 10);
    Fill(s, 0x405c1d83);
    unsigned last = 0x8ac73d19;
    memcpy(s.bits + 2 * s.pitch + 16, &last, 4);
    auto before = HostVulkan::Statistics();
    f.Check(&s, last, .9f, 5.f / 6.f);
    f.Uploaded(before, Path::Bgra);
    before = HostVulkan::Statistics();
    Fill(s, 0x12345678);
    // Guest texture lifetime is governed by generation; staging is its own copy.
    f.Check(&s, last, .9f, 5.f / 6.f);
    f.Reused(before);
    ++s.generation;
    before = HostVulkan::Statistics();
    f.Check(&s, 0x12345678);
    f.Uploaded(before, Path::Bgra);
    f.gpu.Sync(s, true);
    Fill(s, 0x807266a1);
    before = HostVulkan::Statistics();
    f.Check(&s, 0x807266a1);
    f.Uploaded(before, Path::Bgra);

    // Same dimensions and generation, a different alpha mask still changes
    // the sampling semantics. A colour key selects the decoded path.
    s.a_mask = 0;
    before = HostVulkan::Statistics();
    f.Check(&s, 0xff7266a1);
    f.Uploaded(before, Path::Bgra);
    s.color_key = true;
    s.key_low = s.key_high = 0x807266a1;
    before = HostVulkan::Statistics();
    f.Check(&s, Background, .5f, .5f, .5f, 0, true);
    f.Uploaded(before, Path::Decode);
    before = HostVulkan::Statistics();
    f.Check(&s, 0xff7266a1); // key disabled in render state
    f.Uploaded(before, Path::Bgra);
    f.gpu.Forget(s.owner, s.handle);
    before = HostVulkan::Statistics();
    f.Check(&s, 0xff7266a1);
    f.Uploaded(before, Path::Bgra);
    f.gpu.Release(s.bits, 2 * s.pitch + 20);
    std::puts("ANDROID UPLOAD BGRA/XRGB, pitch, generation, key, sync, forget PASS");
}

void TestCubeVolume(Fixture &f)
{
    std::array<std::array<unsigned char, 19>, 6> faces{};
    std::array<unsigned, 6> mips{};
    std::array<Gpu::Surface, 6> views{};
    const float directions[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (unsigned i = 0; i < 6; ++i)
    {
        views[i] = Bgra(faces[i].data(), 2, 2, 11, 20 + i);
        Fill(views[i], 0xc0451240 + i);
        mips[i] = 0x208b6120 + i;
        views[i].levels[0] = {reinterpret_cast<unsigned char *>(&mips[i]), 1, 1, 4, 0};
        views[i].level_count = 1;
    }
    auto cube = views[0];
    cube.faces = views.data();
    auto before = HostVulkan::Statistics();
    f.Check(&cube, 0xc0451240, 1, 0, 0);
    f.Uploaded(before, Path::Bgra);
    before = HostVulkan::Statistics();
    for (unsigned i = 0; i < 6; ++i)
    {
        f.Check(&cube, 0xc0451240 + i, directions[i][0], directions[i][1], directions[i][2]);
        f.Check(&cube, mips[i], directions[i][0], directions[i][1], directions[i][2], 1);
    }
    f.Reused(before);
    ++cube.generation;
    mips[5] = 0xfedcba98;
    before = HostVulkan::Statistics();
    f.Check(&cube, mips[5], 0, 0, -1, 1);
    f.Uploaded(before, Path::Bgra);
    // A write through a child surface or standalone mip does not need to
    // advance the copied parent generation to invalidate the combined upload.
    f.gpu.Sync(views[2], true);
    Fill(views[2], 0x9a12bc57);
    before = HostVulkan::Statistics();
    f.Check(&cube, 0x9a12bc57, 0, 1, 0);
    f.Uploaded(before, Path::Bgra);
    auto mip_surface = Bgra(reinterpret_cast<unsigned char *>(&mips[3]), 1, 1, 4, 40);
    f.gpu.Sync(mip_surface, true);
    mips[3] = 0xe143a82b;
    before = HostVulkan::Statistics();
    f.Check(&cube, mips[3], 0, -1, 0, 1);
    f.Uploaded(before, Path::Bgra);
    unsigned replacement = 0x19e539a8;
    views[3].levels[0].bits = reinterpret_cast<unsigned char *>(&replacement);
    before = HostVulkan::Statistics();
    f.Check(&cube, replacement, 0, -1, 0, 1);
    f.Uploaded(before, Path::Bgra);
    before = HostVulkan::Statistics();
    f.Check(&cube, replacement, 0, -1, 0, 1);
    f.Reused(before);
    f.gpu.Forget(cube.owner, cube.handle);

    GuardedRows data(8 * 15 + 12);
    auto volume = Bgra(data.bits, 3, 3, 15, 30);
    volume.slices = 3;
    for (int z = 0; z < 3; ++z) Fill(volume, 0x573a1210 + z, z);
    unsigned mip = 0x964812fa;
    volume.levels[0] = {reinterpret_cast<unsigned char *>(&mip), 1, 1, 4, 1};
    volume.level_count = 1;
    before = HostVulkan::Statistics();
    f.Check(&volume, 0x573a1212, .5f, .5f, 5.f / 6.f);
    f.Uploaded(before, Path::Bgra);
    before = HostVulkan::Statistics();
    f.Check(&volume, 0x573a1210, .5f, .5f, 1.f / 6.f);
    f.Check(&volume, mip, .5f, .5f, .5f, 1);
    f.Reused(before);
    f.gpu.Forget(volume.owner, volume.handle);
    std::puts("ANDROID UPLOAD cube faces, volume slices and mip levels PASS");
}

void Block(unsigned char *block, int version, uint16_t color, bool transparent = false)
{
    if (version != 1)
    {
        if (version <= 3) memset(block, 0x55, 8); // explicit alpha 85
        else { memset(block, 0, 8); block[0] = 91; block[1] = 3; } // alpha endpoint 91
        block += 8;
    }
    memset(block, 0, 8);
    if (transparent)
    {
        block[2] = color; block[3] = color >> 8;
        memset(block + 4, 0xff, 4); // BC1 c0 <= c1, selector 3: transparent black
    }
    else { block[0] = color; block[1] = color >> 8; }
}

void TestCompressed(Fixture &f)
{
    for (int version = 1; version <= 5; ++version)
    {
        const int bytes = version == 1 ? 8 : 16;
        const int pitch = bytes * 2 + 3;
        GuardedRows blocks(pitch + bytes * 2), mip(bytes);
        auto s = Bgra(blocks.bits, 5, 5, pitch, 40 + version);
        s.bit_count = 0; s.fourcc = 0x30545844 + (unsigned(version) << 24);
        s.level_count = 1; s.levels[0] = {mip.bits, 2, 2, bytes + 1, 0};
        Block(blocks.bits, version, 0xf800, version == 1);
        Block(blocks.bits + bytes, version, 0xf800);
        Block(blocks.bits + pitch, version, 0xf800);
        Block(blocks.bits + pitch + bytes, version, 0x07e0);
        Block(mip.bits, version, 0x001f);
        const unsigned alpha = (version == 1 ? 255u : version <= 3 ? 85u : 91u) << 24;
        auto before = HostVulkan::Statistics();
        f.Check(&s, alpha | 0x00ff00, .9f, .9f);
        f.Uploaded(before, Path::BC);
        before = HostVulkan::Statistics();
        f.Check(&s, version == 1 ? 0 : alpha | 0xff0000, .1f, .1f);
        f.Check(&s, alpha | 0x0000ff, .5f, .5f, .5f, 1);
        f.Reused(before);
        if (version == 1)
        {
            s.color_key = true;
            before = HostVulkan::Statistics();
            f.Check(&s, 0xff00ff00, .9f, .9f, .5f, 0, true);
            f.Uploaded(before, Path::Decode);
        }
        f.gpu.Forget(s.owner, s.handle);
    }
    std::array<std::array<unsigned char, 8>, 6> faces{};
    std::array<Gpu::Surface, 6> views{};
    const uint16_t colors[] = {0xf800, 0x07e0, 0x001f, 0xffe0, 0xf81f, 0x07ff};
    const unsigned rgb[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffff00, 0xffff00ff, 0xff00ffff};
    const float directions[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (unsigned i = 0; i < 6; ++i)
    {
        views[i] = Bgra(faces[i].data(), 4, 4, 8, 60 + i);
        views[i].bit_count = 0; views[i].fourcc = 0x31545844;
        Block(faces[i].data(), 1, colors[i]);
    }
    auto cube = views[0];
    cube.faces = views.data();
    auto before = HostVulkan::Statistics();
    f.Check(&cube, rgb[0], 1, 0, 0);
    f.Uploaded(before, Path::BC);
    before = HostVulkan::Statistics();
    for (unsigned i = 0; i < 6; ++i)
        f.Check(&cube, rgb[i], directions[i][0], directions[i][1], directions[i][2]);
    f.Reused(before);
    f.gpu.Forget(cube.owner, cube.handle);

    // Support of 3D BC images is optional even on drivers supporting the
    // corresponding 2D format. Either upload path must give the same pixels.
    GuardedRows slices(11 + 8);
    auto volume = Bgra(slices.bits, 4, 4, 11, 70);
    volume.slices = 2; volume.bit_count = 0; volume.fourcc = 0x31545844;
    Block(slices.bits, 1, 0xf800);
    Block(slices.bits + volume.pitch, 1, 0x001f);
    before = HostVulkan::Statistics();
    f.Check(&volume, 0xff0000ff, .5f, .5f, .75f);
    f.Uploaded(before, Path::BC, true);
    f.Check(&volume, 0xffff0000, .5f, .5f, .25f);
    f.gpu.Forget(volume.owner, volume.handle);
    std::puts("ANDROID UPLOAD DXT1-5, transparent BC1, alpha, partial blocks, padded rows and mips PASS");
}

void TestOtherFormat(Fixture &f)
{
    unsigned short red = 0xf800;
    auto s = Bgra(reinterpret_cast<unsigned char *>(&red), 1, 1, 2, 50);
    s.bit_count = 16; s.r_mask = 0xf800; s.g_mask = 0x7e0; s.b_mask = 0x1f; s.a_mask = 0;
    auto before = HostVulkan::Statistics();
    f.Check(&s, 0xffff0000);
    f.Uploaded(before, Path::Decode);
    f.gpu.Forget(s.owner, s.handle);
}
}

int main(int argc, char **argv)
{
    const bool require_bc = argc == 2 && !strcmp(argv[1], "--require-bc");
    assert(argc == 1 || require_bc);
    for (const bool native : {true, false})
    {
        unsetenv("NEO98_VULKAN_DECODE_DXT");
        if (native) unsetenv("NEO98_VULKAN_DECODE_TEXTURES");
        else setenv("NEO98_VULKAN_DECODE_TEXTURES", "1", 1);
        auto *gpu = HostVulkan::Install();
        if (!gpu) return 77;
        {
            Fixture fixture{*gpu, native, require_bc};
            fixture.Check(nullptr, 0xffffffff); // populate 2D and volume white textures
            TestBgra(fixture);
            TestCubeVolume(fixture);
            TestCompressed(fixture);
            TestOtherFormat(fixture);
            gpu->Release(fixture.target.bits, fixture.pixels.size() * 4);
        }
        const auto s = HostVulkan::Statistics();
        assert(s.uploads == s.native_bgra_uploads + s.native_bc_uploads + s.decoded_uploads);
        if (!native) assert(!s.native_bgra_uploads && !s.native_bc_uploads);
        if (native && require_bc) assert(s.native_bc_uploads >= 5);
        std::printf("ANDROID UPLOAD %s PASS: BGRA %llu BC %llu decoded %llu hits %llu\n",
                    native ? "native" : "forced decode", s.native_bgra_uploads, s.native_bc_uploads,
                    s.decoded_uploads, s.texture_hits);
        HostVulkan::EndSession();
    }
}
