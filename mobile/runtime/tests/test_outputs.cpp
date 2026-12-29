// SPDX-License-Identifier: GPL-2.0-or-later
// Link the real mobile guest with an alternate provider, without Metal,
// CoreVideo or an audio device. Use only on the harness's disposable drive.
#include "../Outputs.h"
#include "../../core/Runtime.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace {
constexpr int width = 800, height = 600, stride = width + 4;
struct SoftwareDisplay final : N98Display::Backend {
    bool mapped = false, ended = false;
    bool Map(void *target, N98Display::Mapping &out) override {
        assert(!mapped && !ended);
        mapped = true;
        out = {static_cast<uint8_t *>(target), stride * 4, width, height};
        return true;
    }
    bool Unmap(void *) override {
        assert(mapped);
        mapped = false;
        return true;
    }
    void EndSession() override { assert(!mapped); ended = true; }
} display;
N98AudioStream audio;
bool paused = false, stopped = false;
} // namespace

N98Media::Outputs N98Media::PlatformOutputs() {
    return {display, {nullptr, 256, 2,
        [](void *, N98AudioStream stream) { audio = stream; return true; },
        [](void *) { stopped = true; },
        [](void *, bool pause) { paused = pause; }}};
}

int main(int argc, char **argv) {
    if (argc != 3 || std::strcmp(argv[1], "--disposable-copy")) return 2;
    assert(neo98_start(argv[2], nullptr, width, height));
    assert(!neo98_enable_display() && !N98Media::Renderer());
    assert(n98_audio_start() && audio.period == 256 && audio.buffers == 2);
    short samples[512];
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + seconds(35);
    std::vector<uint32_t> pixels(stride * height, 0);
    size_t changed = 0;
    do {
        assert(steady_clock::now() < deadline);
        assert(neo98_pump() == 1);
        assert(audio.pull(audio.context, samples, audio.period));
        if (!neo98_shell_ready() || !neo98_frame_ready()) continue;
        assert(neo98_present(pixels.data(), nullptr, nullptr) == N98DisplayCopied);
        assert(!display.mapped);
        changed = 0;
        for (int y = 0; y < height; ++y) {
            const auto *row = pixels.data() + stride * y;
            for (int x = 0; x < width; ++x) {
                assert((row[x] >> 24) == 255);
                changed += row[x] != pixels[0];
            }
            for (int x = width; x < stride; ++x) assert(!row[x]);
        }
        std::this_thread::sleep_for(milliseconds(1));
    } while (changed < 1000);
    neo98_pause(1);
    assert(paused);
    neo98_pause(0);
    assert(!paused && !stopped && n98_audio_callbacks());
    neo98_finish();
    assert(stopped && display.ended && !N98Media::Display());
    assert(neo98_present(pixels.data(), nullptr, nullptr) == N98DisplayRetry);
    std::puts("Win98 alternative backend passed: software desktop, PCM pull, pause and teardown");
}
