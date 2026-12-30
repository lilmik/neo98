// SPDX-License-Identifier: GPL-2.0-or-later
// Device-side Vulkan WSI pixel test. No app or Windows installation required.
#include "../../../tools/host_vulkan.h"
#include "../../../src/gpu_backend.h"
#include <android/hardware_buffer.h>
#include <media/NdkImageReader.h>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#ifdef NDEBUG
#error This fixture requires assertions
#endif

namespace {
using N98Display::Frame;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

void MediaOK(media_status_t status, const char *operation)
{
    if (status != AMEDIA_OK) std::fprintf(stderr, "%s failed: %d\n", operation, status);
    assert(status == AMEDIA_OK);
}

unsigned ReferencePixel(const Frame &f, const N98Display::Layout &layout, int x, int y)
{
    unsigned rgb = Win98DisplayModes::Pixel(f.surface, x, y);
    if (f.surface.depth == 8 && x >= layout.x0 && x < layout.x1 && y >= layout.y0 && y < layout.y1) {
        const unsigned i = f.surface.bits[size_t(y) * f.surface.stride + x];
        if (i < 10 || i >= 246) rgb = layout.system[i < 10 ? i : i - 236];
    }
    const int px = x - layout.left, py = y - layout.top;
    if (px >= 0 && py >= 0 && unsigned(px) < layout.width && unsigned(py) < layout.height) {
        const auto i = size_t(py) * layout.width + px;
        rgb = (rgb & f.pointer.mask[i]) ^ f.pointer.color[i];
    }
    return rgb & 0xffffffu;
}

class Reader {
    AImageReader *reader = nullptr;
    ANativeWindow *window = nullptr;
    int width, height;
public:
    Reader(int w, int h) : width(w), height(h)
    {
        const uint64_t usage = AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT;
        MediaOK(AImageReader_newWithUsage(w, h, AIMAGE_FORMAT_RGBA_8888, usage, 3, &reader), "AImageReader_newWithUsage");
        assert(reader);
        MediaOK(AImageReader_getWindow(reader, &window), "AImageReader_getWindow");
        assert(window && ANativeWindow_setBuffersGeometry(window, w, h, WINDOW_FORMAT_RGBA_8888) == 0);
    }
    Reader(const Reader &) = delete;
    Reader &operator=(const Reader &) = delete;
    ~Reader() { if (reader) AImageReader_delete(reader); }
    ANativeWindow *Window() const { return window; }
    ANativeWindow *Abandon()
    {
        // Retain the native handle while abandoning its consumer. An actual
        // stale producer can still be referenced by the Windows worker.
        ANativeWindow_acquire(window);
        AImageReader_delete(reader);
        reader = nullptr;
        return std::exchange(window, nullptr);
    }
    void Check(const Frame &reference, const char *label)
    {
        AImage *image = nullptr;
        int fence = -1;
        const auto deadline = Clock::now() + 5s;
        auto status = AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE;
        do {
            status = AImageReader_acquireNextImageAsync(reader, &image, &fence);
            if (status != AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE) break;
            std::this_thread::sleep_for(2ms);
        } while (Clock::now() < deadline);
        if (status != AMEDIA_OK) std::fprintf(stderr, "%s: no presented image (%d)\n", label, status);
        MediaOK(status, "acquire image");
        assert(image);
        if (fence >= 0) {
            pollfd wait{fence, POLLIN, 0};
            assert(poll(&wait, 1, 5000) == 1 && (wait.revents & POLLIN));
            assert(close(fence) == 0);
        }
        AHardwareBuffer *buffer = nullptr;
        MediaOK(AImage_getHardwareBuffer(image, &buffer), "AImage_getHardwareBuffer");
        assert(buffer);
        AHardwareBuffer_Desc desc{};
        AHardwareBuffer_describe(buffer, &desc);
        if (desc.format != AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM)
            std::fprintf(stderr, "%s: expected RGBA8 buffer, format=%u\n", label, desc.format);
        assert(desc.format == AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM && desc.layers == 1);
        assert(desc.width == unsigned(width) && desc.height == unsigned(height) && desc.stride >= desc.width);
        assert(reference.surface.width == width && reference.surface.height == height);
        void *mapped = nullptr;
        assert(AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, nullptr, &mapped) == 0 && mapped);
        const auto *data = static_cast<const unsigned char *>(mapped);
        const N98Display::Layout layout(reference);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const auto *p = data + 4 * (size_t(y) * desc.stride + x);
                const unsigned got = (unsigned(p[0]) << 16) | (unsigned(p[1]) << 8) | p[2];
                const unsigned expected = ReferencePixel(reference, layout, x, y);
                if (got != expected || p[3] != 255) {
                    std::fprintf(stderr, "%s pixel (%d,%d): RGBA=%02x%02x%02x%02x, expected=%06xff\n",
                                 label, x, y, p[0], p[1], p[2], p[3], expected);
                    assert(false);
                }
            }
        assert(AHardwareBuffer_unlock(buffer, nullptr) == 0);
        AImage_delete(image);
        std::printf("ANDROID PRESENT %s PASS (%dx%d exact RGBA)\n", label, width, height);
    }
    void CheckNoImage()
    {
        // Detect an unexpected queue submission even if the API reports an
        // unchanged frame. Earlier images have already been consumed.
        const auto deadline = Clock::now() + 100ms;
        do {
            AImage *image = nullptr;
            const auto status = AImageReader_acquireNextImage(reader, &image);
            assert(status == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE && !image);
            std::this_thread::sleep_for(2ms);
        } while (Clock::now() < deadline);
    }
};

class GuardedRows {
    void *mapping = nullptr;
    size_t page = size_t(sysconf(_SC_PAGESIZE));
public:
    unsigned char *bits = nullptr;
    explicit GuardedRows(size_t bytes)
    {
        assert(page > 0 && bytes < page);
        mapping = mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        assert(mapping != MAP_FAILED);
        auto *end = static_cast<unsigned char *>(mapping) + page;
        assert(mprotect(end, page, PROT_NONE) == 0);
        bits = end - bytes;
        std::memset(bits, 0xa5, bytes);
    }
    GuardedRows(const GuardedRows &) = delete;
    GuardedRows &operator=(const GuardedRows &) = delete;
    ~GuardedRows() { assert(munmap(mapping, page * 2) == 0); }
};

struct TestPointer {
    static constexpr unsigned Width = 7, Height = 5;
    unsigned mask[Width * Height], color[Width * Height];
    TestPointer()
    {
        for (unsigned i = 0; i < Width * Height; ++i) {
            constexpr unsigned masks[] = {0xffffff, 0, 0xffffff, 0xc3a557};
            constexpr unsigned colors[] = {0, 0x1278cd, 0xffffff, 0x631b2e};
            mask[i] = masks[i % 4]; color[i] = colors[i % 4];
        }
    }
    N98Display::Pointer At(int x, int y) { return {x, y, Width, Height, mask, color}; }
};

void PresentAndCheck(const Frame &frame, Reader &reader, const Frame &reference, const char *label)
{
    const auto before = HostVulkan::Statistics();
    N98Display::Result result = N98Display::Retry;
    for (unsigned i = 0; i < 20 && result == N98Display::Retry; ++i) {
        result = HostVulkan::PresentAndroid(frame, reader.Window());
        if (result == N98Display::Retry) std::this_thread::sleep_for(10ms);
    }
    if (result != N98Display::Ready) std::fprintf(stderr, "%s: native presentation returned %d\n", label, result);
    assert(result == N98Display::Ready);
    reader.Check(reference, label);
    const auto after = HostVulkan::Statistics();
    assert(after.readbacks == before.readbacks && after.presents == before.presents + 1);
    assert(after.resident == before.resident + unsigned(frame.resident));
    assert(after.ram == before.ram + unsigned(!frame.resident));
}

void TestCpuHandoff(Reader &reader, int w, int h)
{
    // WSI has just posted to this producer. Two CPU locks must work after
    // the renderer disconnects and restores the CPU output format.
    HostVulkan::InvalidateAndroid();
    auto *window = reader.Window();
    assert(ANativeWindow_setBuffersGeometry(window, w, h, WINDOW_FORMAT_RGBA_8888) == 0);
    for (unsigned pixel : {0x00375ac1u, 0x00936b42u}) {
        ANativeWindow_Buffer buffer{};
        assert(ANativeWindow_lock(window, &buffer, nullptr) == 0);
        assert(buffer.format == WINDOW_FORMAT_RGBA_8888 && buffer.bits && buffer.stride >= w);
        assert(buffer.width == w && buffer.height == h);
        for (int y = 0; y < h; ++y) {
            auto *row = static_cast<unsigned *>(buffer.bits) + size_t(y) * buffer.stride;
            std::fill_n(row, w, __builtin_bswap32(pixel) >> 8 | 0xff000000u);
        }
        assert(ANativeWindow_unlockAndPost(window) == 0);
        std::vector<unsigned> bits(size_t(w) * h, pixel);
        Frame reference;
        reference.surface = {reinterpret_cast<unsigned char *>(bits.data()), w, h, w * 4, 32, nullptr};
        reader.Check(reference, "Vulkan to CPU handoff");
    }
}

void TestRam(Reader &reader, int w, int h)
{
    unsigned palette[256];
    for (unsigned i = 0; i < 256; ++i)
        palette[i] = 0x73000000u | (((i * 53 + 7) & 255) << 16) | (((i * 97 + 3) & 255) << 8) | ((i * 13 + 5) & 255);
    for (unsigned i = 0; i < 20; ++i)
        Win98GdiPalette::DefaultColors[i] = (0x193271u + 0x010203u * i) & 0xffffff;
    TestPointer pointer;
    for (const int depth : {8, 16, 24, 32}) {
        const int row = w * (depth / 8), pitch = row + 5;
        // No readable padding after the final visible pixel. Uploading the
        // full pitch of that row would cross the guard page.
        GuardedRows rows(size_t(pitch) * (h - 1) + row);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                auto *p = rows.bits + size_t(y) * pitch + x * (depth / 8);
                if (depth == 8) {
                    constexpr unsigned indices[] = {0, 1, 4, 9, 10, 17, 100, 128, 245, 246, 252, 255};
                    p[0] = indices[(x + 3 * y) % (sizeof indices / sizeof *indices)];
                } else if (depth == 16) {
                    const unsigned v = (((x + y) & 1) << 15) | (((x * 3 + y) & 31) << 10) |
                        (((x + y * 7 + 1) & 31) << 5) | ((x * 11 + y * 5 + 2) & 31);
                    p[0] = v; p[1] = v >> 8;
                } else {
                    p[0] = 13 * x + 5 * y + 3;
                    p[1] = 7 * x + 19 * y + 1;
                    p[2] = 23 * x + 3 * y + 17;
                    if (depth == 32) p[3] = x + 9 * y;
                }
            }
        Frame frame;
        frame.surface = {rows.bits, w, h, pitch, depth, depth == 8 ? palette : nullptr};
        frame.pointer = depth == 16 || depth == 32 ? pointer.At(w - 3, h - 2) : pointer.At(-3, -2);
        if (depth == 8) frame.systemDialog = {3, 3, w - 2, h - 3};
        char label[64];
        std::snprintf(label, sizeof label, "RAM%d padded and clipped pointer", depth);
        PresentAndCheck(frame, reader, frame, label);
        if (depth == 8) {
            for (auto &c : palette) c ^= 0x00ff0b9du;
            frame.pointer = pointer.At(6, 5);
            PresentAndCheck(frame, reader, frame, "RAM8 changed palette in place");
            frame.surface.colors = nullptr;
            frame.systemDialog = {};
            frame.pointer = {};
            PresentAndCheck(frame, reader, frame, "RAM8 grayscale without pointer");
        }
    }
}

struct Resident {
    static constexpr unsigned Stale = 0x7935a8f2u;
    std::vector<unsigned> pixels, expected;
    Gpu::Surface surface;
    Frame frame, reference;
    Resident(int w, int h, unsigned handle) : pixels(size_t(w + 3) * h, Stale), expected(size_t(w) * h)
    {
        surface.bits = reinterpret_cast<unsigned char *>(pixels.data());
        surface.width = w; surface.height = h; surface.pitch = (w + 3) * 4;
        surface.bit_count = 32; surface.r_mask = 0xff0000; surface.g_mask = 0xff00; surface.b_mask = 0xff;
        surface.generation = 1; surface.owner = 17; surface.handle = handle; surface.session_scanout = true;
        frame.surface = {surface.bits, w, h, surface.pitch, 32}; frame.resident = true;
        reference.surface = {reinterpret_cast<const unsigned char *>(expected.data()), w, h, w * 4, 32};
    }
    void Draw(Gpu::Backend &gpu, unsigned clear, unsigned paint)
    {
        const int w = surface.width, h = surface.height;
        Gpu::State state;
        state.viewport_width = w; state.viewport_height = h;
        state.render[22] = 1; // D3DCULL_NONE
        assert(gpu.Begin(surface, nullptr));
        gpu.Clear(1, clear, 1, 0, nullptr, 0, state);
        // A triangle fully covers the viewport; an integer scissor makes
        // every expected covered pixel independent of triangle-edge rules.
        struct Vertex { float x, y, z, rhw; unsigned diffuse; };
        const Vertex vertices[] = {{-32, -32, 0, 1, paint}, {4.f*w+32, -32, 0, 1, paint}, {-32, 4.f*h+32, 0, 1, paint}};
        state.render[174] = 1;
        state.scissor[0] = 3; state.scissor[1] = 4; state.scissor[2] = w - 2; state.scissor[3] = h - 2;
        Gpu::Draw draw;
        draw.primitive = Gpu::TriangleList; draw.fvf = 0x44; draw.stride = sizeof(Vertex);
        draw.vertices = reinterpret_cast<const unsigned char *>(vertices); draw.vertex_count = 3; draw.primitive_count = 1;
        gpu.Draw(draw, state);
        gpu.End();
        assert(gpu.CanScanout(surface.bits));
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                expected[size_t(y)*w+x] = x >= 3 && x < w-2 && y >= 4 && y < h-2 ? paint : clear;
    }
    void Present(Reader &reader, const char *label)
    {
        reference.pointer = frame.pointer;
        PresentAndCheck(frame, reader, reference, label);
        CheckStale();
    }
    void CheckStale() const { for (auto p : pixels) assert(p == Stale); }
};

void TestResident16(Gpu::Backend &gpu, Reader &reader, int w, int h)
{
    constexpr uint16_t stale = 0x93e7;
    std::vector<uint16_t> pixels(size_t(w + 3) * h, stale), expected(size_t(w) * h);
    Gpu::Surface surface;
    surface.bits = reinterpret_cast<unsigned char *>(pixels.data());
    surface.width = w; surface.height = h; surface.pitch = (w + 3) * 2;
    surface.bit_count = 16; surface.r_mask = 0x7c00; surface.g_mask = 0x3e0; surface.b_mask = 0x1f;
    surface.owner = 17; surface.handle = 3; surface.generation = 1; surface.session_scanout = true;
    Frame frame, reference;
    frame.surface = {surface.bits, w, h, surface.pitch, 16}; frame.resident = true;
    reference.surface = {reinterpret_cast<const unsigned char *>(expected.data()), w, h, w * 2, 16};

    Gpu::State state;
    state.viewport_width = w; state.viewport_height = h;
    const auto initial = HostVulkan::Statistics();
    assert(gpu.Begin(surface, nullptr));
    gpu.Clear(1, 0xff000000u, 1, 0, nullptr, 0, state);
    assert(w * h >= 256);
    // Exercise every possible 8-bit sample in each channel, including all
    // rounding thresholds. The guest allocation must never be materialized.
    auto quantize = [](unsigned c) { return (c * 31 + 127) / 255; };
    for (unsigned i = 0; i < 256; ++i) {
        const int x = int(i % unsigned(w)), y = int(i / unsigned(w));
        const unsigned r = i, g = (i * 53 + 7) & 255, b = 255 - i;
        const int rect[] = {x, y, x + 1, y + 1};
        gpu.Clear(1, 0xff000000u | (r << 16) | (g << 8) | b, 1, 0, rect, 1, state);
        expected[i] = uint16_t((quantize(r) << 10) | (quantize(g) << 5) | quantize(b));
    }
    gpu.End();
    assert(gpu.CanScanout(surface.bits));
    TestPointer pointer;
    frame.pointer = reference.pointer = pointer.At(5, 3);
    PresentAndCheck(frame, reader, reference, "resident RGB555 quantization and pointer");
    for (auto p : pixels) assert(p == stale);
    assert(HostVulkan::Statistics().readbacks == initial.readbacks);
    assert(HostVulkan::PresentAndroid(frame, reader.Window()) == N98Display::Unchanged);
    reader.CheckNoImage();

    // The Win98 presentation contract interprets 16-bit RAM as RGB555.
    // A rendered RGB565 surface must not silently enter that native path.
    gpu.Forget(surface.owner, surface.handle);
    surface.handle = 4; surface.r_mask = 0xf800; surface.g_mask = 0x7e0;
    assert(gpu.Begin(surface, nullptr));
    gpu.Clear(1, 0xff6193dau, 1, 0, nullptr, 0, state);
    gpu.End();
    assert(!gpu.CanScanout(surface.bits));
    assert(HostVulkan::PresentAndroid(frame, reader.Window()) == N98Display::Fallback);
    assert(HostVulkan::Statistics().readbacks == initial.readbacks);
    gpu.Forget(surface.owner, surface.handle);
    std::puts("ANDROID PRESENT rejected RGB565 resident PASS");
}

void RunSession(Gpu::Backend &gpu, unsigned session)
{
    constexpr int w = 31, h = 19;
    Reader target(w, h);
    TestRam(target, w, h);
    assert((HostVulkan::Statistics().alternate_ram > 0) == (session == 2));
    assert(HostVulkan::Statistics().extra_ram_bytes == (session == 2 ? w * h * 4 : 0));
    TestResident16(gpu, target, w, h);
    TestPointer pointer;
    Resident front(w, h, 1), back(w, h, 2);
    const unsigned clear = 0x182468adu ^ session, draw = 0x0d89d32au ^ (session << 12);
    const auto initial = HostVulkan::Statistics();
    front.Draw(gpu, clear, draw);
    front.frame.pointer = pointer.At(5, 6);
    front.Present(target, "resident Clear+Draw");
    auto stats = HostVulkan::Statistics();
    assert(stats.draws > initial.draws && stats.readbacks == initial.readbacks);
    assert(HostVulkan::PresentAndroid(front.frame, target.Window()) == N98Display::Unchanged);
    target.CheckNoImage();
    assert(HostVulkan::Statistics().skipped == stats.skipped + 1);
    assert(HostVulkan::Statistics().presents == stats.presents);
    pointer.color[0] ^= 0x091324u; // changes visible pixels without changing its address or geometry
    front.Present(target, "resident cursor contents changed");
    HostVulkan::InvalidateAndroid();
    front.Present(target, "resident after invalidation");
    // A second resident target and then the first (cached) target must both
    // use their own live GPU images even though both guest allocations are stale.
    back.Draw(gpu, 0x209a371bu, 0x60c538a1u);
    back.Present(target, "resident back target");
    front.Present(target, "resident cached front target");
    front.CheckStale(); back.CheckStale();
    assert(HostVulkan::Statistics().readbacks == initial.readbacks);

    // Replacing with a new producer at the same geometry must invalidate the
    // reuse key even when the resident revision and cursor are unchanged.
    Reader replacement(w, h);
    front.Present(replacement, "resident new producer");
    ANativeWindow *abandoned = replacement.Abandon();
    pointer.color[0] ^= 0x45037bu;
    const auto lost = HostVulkan::PresentAndroid(front.frame, abandoned);
    if (lost == N98Display::Retry) std::puts("ANDROID PRESENT abandoned consumer RETRY PASS");
    else {
        // A WSI implementation may report native-window failure even before
        // it reaches acquire/present. The recovery test below remains mandatory.
        std::fprintf(stderr, "ANDROID PRESENT abandoned consumer: Retry not observed (result=%d)\n", lost);
        assert(lost == N98Display::Fallback);
    }
    ANativeWindow_release(abandoned);
    Reader recovered(w, h);
    front.Present(recovered, "resident recovery after lost producer");
    // A new geometry also recreates the render pass and swapchain. The old
    // consumer is kept alive here, making producer replacement observable.
    Reader resized(23, 17);
    TestRam(resized, 23, 17);
    TestCpuHandoff(resized, 23, 17);
    front.Present(recovered, "resident replacement after CPU handoff");
    assert(HostVulkan::Statistics().display_pipeline_pairs == 1);
    std::puts("ANDROID PRESENT reused both pipelines across producers PASS");
    front.CheckStale(); back.CheckStale();
    assert(HostVulkan::Statistics().readbacks == initial.readbacks);
    // End while the current producer and resident guest allocations still
    // exist, and verify that the renderer did not read back into them.
    HostVulkan::EndSession();
    front.CheckStale(); back.CheckStale();
    assert(!HostVulkan::CanPresentAndroid() && !HostVulkan::Statistics().presents);
    assert(!HostVulkan::Statistics().extra_ram_bytes);
    HostVulkan::EndSession(); // also idempotent in an already-ended session
    std::printf("ANDROID PRESENT END SESSION %u PASS\n", session);
}
} // namespace

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    for (unsigned session = 1; session <= 2; ++session) {
        if (session == 2) setenv("NEO98_VULKAN_OVERLAP_RAM", "1", 1);
        else unsetenv("NEO98_VULKAN_OVERLAP_RAM");
        auto *gpu = HostVulkan::Install();
        if (!gpu) {
            std::fprintf(stderr, "No Vulkan device for the Android WSI test\n");
            return 77;
        }
        std::printf("ANDROID PRESENT device: %s\n", gpu->Name());
        assert(HostVulkan::CanPresentAndroid());
        RunSession(*gpu, session);
    }
    std::puts("ANDROID VULKAN WSI PIXELS PASS");
}
