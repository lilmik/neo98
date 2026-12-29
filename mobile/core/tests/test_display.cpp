// SPDX-License-Identifier: GPL-2.0-or-later
// A non-Apple provider with a padded software target and a simulated GPU.
#ifndef NEO98_RUNTIME_CONTENT
#define NEO98_RUNTIME_CONTENT 1
#endif
#include "../DisplayBackend.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <utility>

using namespace N98Display;
namespace {
struct Target {
    std::array<uint32_t, 6> pixels{};
    bool mapped = false, busy = false, failUnlock = false;
};
struct Driver final : Backend {
    int presents = 0, maps = 0, unmaps = 0, invalidations = 0;
    Result result = Ready;
    Completion pending = nullptr;
    void *state = nullptr;
    bool inlineCompletion = false;
    Result Present(const Frame &frame, void *p, void *context, Completion cb) override {
        assert(!static_cast<Target *>(p)->mapped && frame.Valid());
        ++presents;
        if (result == Submitted) {
            if (!cb) return Ready;
            assert(!pending);
            if (inlineCompletion) cb(context, 1);
            else { pending = cb; state = context; }
        }
        return result;
    }
    void Invalidate() override { ++invalidations; }
    bool Map(void *p, Mapping &out) override {
        auto &t = *static_cast<Target *>(p);
        if (t.busy) return false;
        assert(!t.mapped);
        ++maps;
        t.mapped = true;
        out = {reinterpret_cast<uint8_t *>(t.pixels.data()), 12, 2, 2};
        return true;
    }
    bool Unmap(void *p) override {
        auto &t = *static_cast<Target *>(p);
        ++unmaps;
        assert(t.mapped);
        t.mapped = false;
        return !t.failUnlock;
    }
    void EndSession() override {
        if (pending) std::exchange(pending, nullptr)(state, 0);
    }
};

constexpr uint32_t pixels[] = {1, 0x80994411, 0x110077, 4};
int copy(uint8_t *out, int pitch, int w, int h) {
    return CopyOpaque(reinterpret_cast<const uint8_t *>(pixels), 8, out, pitch, w, h);
}
} // namespace

int main() {
    Target t;
    Driver d;
    Frame f;
    f.surface = {reinterpret_cast<const uint8_t *>(pixels), 2, 2, 8, 32};
    int completed = 0;
    auto cb = [](void *ctx, int ok) { *static_cast<int *>(ctx) += ok ? 1 : 10; };
    auto submit = [&] { return d.Deliver(&f, &t, &completed, cb, copy); };
    assert(submit() == N98DisplayReady);
    d.result = Unchanged;
    assert(submit() == N98DisplayUnchanged);
    d.result = Submitted;
    assert(d.Deliver(&f, &t, nullptr, nullptr, copy) == N98DisplayReady);
    assert(submit() == N98DisplaySubmitted && !completed);
    std::exchange(d.pending, nullptr)(d.state, 1);
    assert(completed == 1);
    d.inlineCompletion = true;
    assert(submit() == N98DisplaySubmitted && completed == 2);
    d.inlineCompletion = false;
    assert(submit() == N98DisplaySubmitted);
    d.EndSession();
    assert(completed == 12 && !d.maps && !d.unmaps && !d.invalidations);

    d.result = Fallback;
    assert(submit() == N98DisplayCopied);
    assert(d.invalidations == 1 && d.maps == 1 && d.unmaps == 1);
    assert((t.pixels == std::array<uint32_t, 6>{0xff000001, 0xff994411, 0, 0xff110077, 0xff000004, 0}));
    const int calls = d.presents;
    assert(d.Deliver(nullptr, &t, nullptr, nullptr, copy) == N98DisplayCopied);
    assert(d.presents == calls);
    t.busy = true;
    assert(submit() == N98DisplayRetry && d.unmaps == 2);
    t.busy = false;
    t.failUnlock = true;
    assert(submit() == N98DisplayRetry && !t.mapped);
    t.failUnlock = false;
    auto fail = [](uint8_t *, int, int, int) { return 0; };
    assert(d.Deliver(&f, &t, &completed, cb, fail) == N98DisplayRetry && !t.mapped);
    assert(d.Deliver(&f, nullptr, nullptr, nullptr, copy) == N98DisplayRetry);
    assert(completed == 12 && d.maps == 4 && d.unmaps == 4);
    auto *bytes = reinterpret_cast<uint8_t *>(t.pixels.data());
    t.pixels[0] = 0x123456;
    assert(CopyOpaque(bytes, 12, bytes, 12, 2, 2) && t.pixels[0] == 0xff123456);
    assert(!CopyOpaque(bytes, 4, bytes, 12, 2, 2));
    assert(!CopyOpaque(bytes, 12, bytes, 7, 2, 2));
    assert(!CopyOpaque(bytes, 12, bytes, 12, 4097, 2));
    std::puts("Display native, reuse, async completion, CPU fallback, pitch and retry passed");
}
