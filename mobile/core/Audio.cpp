// SPDX-License-Identifier: GPL-2.0-or-later
#include "Audio.h"
#include "../../src/sound.h"
#include <atomic>
#include <climits>
#include <cstring>
#include <mutex>

namespace {
static_assert(sizeof(short) == 2);
constexpr unsigned frameBytes = Sound::OutputChannels * sizeof(short);

struct Output {
    N98AudioBackend backend{};
    std::recursive_mutex mutex;
    std::atomic<bool> active{false};
    std::atomic<unsigned> callbacks{0};

    static bool pull(void *context, short *samples, unsigned frames) {
        auto &out = *static_cast<Output *>(context);
        if (!out.active.load() || !samples || !frames || frames > out.backend.period) return false;
        if (out.mutex.try_lock()) {
            Sound::Shared().Render(samples, frames);
            out.mutex.unlock();
            out.callbacks.fetch_add(1, std::memory_order_relaxed);
        } else {
            // A guest updating a sound buffer must never block the audio thread.
            std::memset(samples, 0, frames * frameBytes);
        }
        return out.active.load();
    }

    bool start() {
        if (active.load()) return true;
        active = true;
        N98AudioStream stream{Sound::OutputRate, Sound::OutputChannels,
                              backend.period, backend.buffers, this, pull};
        if (backend.start(backend.context, stream)) return true;
        stop();
        return false;
    }

    void stop() {
        if (active.exchange(false)) backend.stop(backend.context);
    }
} output;
} // namespace

void n98_audio_install(N98AudioBackend backend) {
    // SetOutput only stops a previous provider whose owner has changed.
    // Detach first since multiple devices share this adapter.
    n98_audio_uninstall();
    output.callbacks.store(0, std::memory_order_relaxed);
    if (!backend.start || !backend.stop || !backend.pause || !backend.buffers ||
        !backend.period || backend.period > UINT_MAX / frameBytes) return;
    output.backend = backend;
    Sound::Output device;
    device.owner = &output;
    device.Start = [](void *p) { return static_cast<Output *>(p)->start(); };
    device.Stop = [](void *p) { static_cast<Output *>(p)->stop(); };
    device.Lock = [](void *p) { static_cast<Output *>(p)->mutex.lock(); };
    device.Unlock = [](void *p) { static_cast<Output *>(p)->mutex.unlock(); };
    device.block = backend.period;
    Sound::SetOutput(device);
}

void n98_audio_uninstall() {
    Sound::SetOutput({});
    output.backend = {};
}

bool n98_audio_start() {
    return Sound::Shared().Live() && Sound::Shared().StartOutput();
}

void n98_audio_pause(bool paused) {
    if (output.active.load()) output.backend.pause(output.backend.context, paused);
}

unsigned n98_audio_callbacks() {
    return output.callbacks.load(std::memory_order_relaxed);
}

bool n98_audio_active() {
    return output.active.load();
}
