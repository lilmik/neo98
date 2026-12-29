// SPDX-License-Identifier: GPL-2.0-or-later
// Measure draw submission separately from the final GPU wait and readback.
// No Windows drive, guest code or display refresh limit is involved.
#import <Foundation/Foundation.h>
#include "gpu_backend.h"
#include "host_metal.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
constexpr int side = 32, tile = 8, width = side * tile;
constexpr int draws = side * side;

struct Image {
    std::vector<unsigned> pixels;
    Gpu::Surface surface{};
    Image(unsigned id, int w, unsigned color) : pixels(w * w, color) {
        surface.owner = 1;
        surface.handle = id;
        surface.bits = reinterpret_cast<unsigned char *>(pixels.data());
        surface.width = surface.height = w;
        surface.pitch = w * 4;
        surface.bit_count = 32;
        surface.r_mask = 0xff0000;
        surface.g_mask = 0xff00;
        surface.b_mask = 0xff;
        surface.a_mask = 0xff000000;
    }
};
struct Vertex { float x, y, z, w; unsigned color; float u, v; };

// A CPU write to an unrelated off-screen surface must not invalidate any
// of the uploaded textures. Keep allocations and image transfers untimed.
void sources(Gpu::Backend &gpu, unsigned count) {
    Image other(1, 8, 0);
    std::vector<Image> images;
    images.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        images.emplace_back(2 + i, 8, 0xff220000 + i);
        gpu.SetTexture(0, &images.back().surface);
    }
    constexpr int iterations = 1024;
    std::vector<double> cpu;
    for (unsigned sample = 0; sample < 10; ++sample) {
        const auto start = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
        for (int i = 0; i < iterations; ++i) gpu.Sync(other.surface, true);
        const auto end = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
        if (sample) cpu.push_back((end - start) / 1000.0);
    }
    std::sort(cpu.begin(), cpu.end());
    std::printf("sources textures=%u writes=%d cpu_us=%.3f\n", count, iterations, cpu[cpu.size()/2]);
    HostMetal::EndSession();
}

enum class Mode { stable, changing, uniforms };

void measure(Gpu::Backend &gpu, Mode mode) {
    constexpr unsigned colors[] = {0xff2277cc, 0xff55cc11};
    Image target(1, width, 0), a(2, tile, colors[0]), b(3, tile, colors[1]);
    Gpu::State state;
    state.viewport_width = state.viewport_height = width;
    state.render[22] = 1;
    state.stage[0][1] = state.stage[0][4] = 2; // select arg1
    state.stage[0][2] = state.stage[0][5] = 2; // texture
    state.stage[1][1] = 1;
    Gpu::Draw draw{};
    draw.primitive = Gpu::TriangleStrip;
    draw.fvf = 0x144;
    draw.stride = sizeof(Vertex);
    draw.vertex_count = 4;
    draw.primitive_count = 2;
    const bool change = mode == Mode::changing, uniforms = mode == Mode::uniforms;
    std::vector<double> submit, cpu, total;
    for (int pass = 0; pass < 35; ++pass) @autoreleasepool {
        const unsigned phase = unsigned(pass) & 1;
        const auto passes = HostMetal::RenderPasses();
        assert(gpu.Begin(target.surface, nullptr));
        gpu.Clear(1, 0xff000000, 1, 0, nullptr, 0, state);
        for (unsigned i = 0; i < 8; ++i) gpu.SetTexture(i, &a.surface);
        const auto start = Clock::now();
        const auto cpuStart = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
        for (int i = 0; i < draws; ++i) {
            if (uniforms) {
                state.viewport_width = state.viewport_height = tile;
                state.viewport_x = i % side * tile;
                state.viewport_y = i / side * tile;
                state.stage[0][2] = state.stage[0][5] = 3; // texture factor
                state.render[60] = colors[phase ^ (i & 1)];
            } else if (change || i == 0) {
                const bool odd = (change && (i & 1)) != bool(phase);
                gpu.SetTexture(0, odd ? &b.surface : &a.surface);
                state.stage[0][16] = state.stage[0][17] = odd ? 2 : 1; // linear or nearest
                state.render[9] = odd ? 1 : 2; // alternate pipeline
            }
            const float x = float((i % side) * tile) - .5f, y = float((i / side) * tile) - .5f;
            const Vertex quad[] = {{x,y,.5f,1,~0u,0,0}, {x+tile,y,.5f,1,~0u,1,0},
                                   {x,y+tile,.5f,1,~0u,0,1}, {x+tile,y+tile,.5f,1,~0u,1,1}};
            draw.vertices = reinterpret_cast<const unsigned char *>(quad);
            gpu.Draw(draw, state);
        }
        gpu.End();
        gpu.Flush();
        const auto cpuEnd = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
        const auto encoded = Clock::now();
        gpu.Sync(target.surface, false);
        const auto done = Clock::now();
        assert(HostMetal::RenderPasses() == passes + 1);
        for (int y = 0; y < width; ++y)
            for (int x = 0; x < width; ++x) {
                const unsigned expected = colors[phase ^ (mode == Mode::stable ? 0 : (x / tile) & 1)];
                assert(target.pixels[y * width + x] == expected);
            }
        if (pass >= 4) {
            assert(cpuEnd > cpuStart);
            cpu.push_back((cpuEnd - cpuStart) / 1000.0);
            submit.push_back(std::chrono::duration<double, std::micro>(encoded - start).count());
            total.push_back(std::chrono::duration<double, std::micro>(done - start).count());
        }
    }
    std::sort(submit.begin(), submit.end());
    std::sort(total.begin(), total.end());
    std::sort(cpu.begin(), cpu.end());
    std::printf("%s draws=%d submit_us=%.3f cpu_us=%.3f including_readback_us=%.3f\n",
                change ? "changing" : uniforms ? "uniforms" : "stable", draws,
                submit[submit.size()/2], cpu[cpu.size()/2], total[total.size()/2]);
    for (auto *image : {&a, &b, &target})
        gpu.Release(image->surface.bits, image->pixels.size() * 4);
    HostMetal::EndSession();
}
}

int main() {
    @autoreleasepool {
        auto *gpu = HostMetal::Install();
        assert(gpu);
        measure(*gpu, Mode::stable);
        measure(*gpu, Mode::changing);
        measure(*gpu, Mode::uniforms);
        for (unsigned n : {0u, 64u, 512u, 2048u}) @autoreleasepool { sources(*gpu, n); }
    }
}
