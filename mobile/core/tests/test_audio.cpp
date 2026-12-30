// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise the real mixer on a fake pull device, without opening speakers.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../Audio.h"
#include "../../../src/sound.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <future>
#include <random>

// The standalone mixer references both from ResetAll. These tests do not
// use the PC speaker or microphone.
namespace Sound::Speaker { void Reset() {} }
namespace Sound::Microphone { void ResetAll() {} }

namespace {
struct Device {
    unsigned starts = 0, stops = 0, pauses = 0;
    bool fail = false, paused = false;
    N98AudioStream stream{};

    static bool start(void *owner, N98AudioStream pcm) {
        auto &d = *static_cast<Device *>(owner);
        assert(d.starts == d.stops);
        ++d.starts;
        d.stream = pcm;
        assert(pcm.rate == 44100 && pcm.channels == 2);
        return !d.fail;
    }

    static void stop(void *owner) {
        auto &d = *static_cast<Device *>(owner);
        assert(d.starts == d.stops + 1);
        ++d.stops;
        // Even on failed start a late callback must no longer enqueue PCM.
        short scratch[2]{};
        assert(!d.pull(scratch, 1));
    }

    static void pause(void *owner, bool paused) {
        auto &d = *static_cast<Device *>(owner);
        assert(d.starts == d.stops + 1);
        ++d.pauses;
        d.paused = paused;
    }

    bool pull(short *samples, unsigned frames) {
        return stream.pull(stream.context, samples, frames);
    }

    N98AudioBackend backend(unsigned period = 512, unsigned buffers = 3) {
        return {this, period, buffers, start, stop, pause};
    }
};

// Compare the old direct mixer call with the portable callback, including
// rate conversion, independent channel gains and short native buffers.
void comparePCM() {
    Device device;
    n98_audio_install(device.backend());
    auto &mixer = Sound::Shared();
    std::mt19937 random(54321);
    std::array<unsigned char, 65536> ring;
    for (auto &b : ring) b = static_cast<unsigned char>(random());
    std::array<short, 1024> direct{}, pulled{};
    for (unsigned rate : {8000u, 11025u, 22050u, 44100u, 48000u, 96000u}) {
        for (unsigned bits : {8u, 16u}) for (unsigned channels : {1u, 2u}) {
            const auto id = mixer.OpenRing(ring.data(), ring.size(), {rate, channels, bits});
            assert(id);
            mixer.PlayRing(id, true);
            for (unsigned i = 0; i < 500; ++i) {
                unsigned frames = random() % 512 + 1;
                unsigned start = (random() % ring.size()) & ~3u;
                mixer.SetMasterVolume(random());
                mixer.SetVolume(id, random());
                mixer.SetRingCursor(id, start);
                mixer.Render(direct.data(), frames);
                unsigned end = mixer.RingCursor(id);
                mixer.SetRingCursor(id, start);
                assert(device.pull(pulled.data(), frames));
                assert(mixer.RingCursor(id) == end);
                assert(std::equal(direct.begin(), direct.begin() + frames * 2, pulled.begin()));
            }
            mixer.Close(id);
        }
    }
    assert(n98_audio_callbacks() == 12000);
    n98_audio_uninstall();
}
} // namespace

int main() {
    auto &mixer = Sound::Shared();
    Device a, b;
    n98_audio_install(a.backend());
    n98_audio_pause(true);
    assert(mixer.Live() && !a.starts && !a.pauses);
    assert(n98_audio_start());
    assert(a.stream.period == 512 && a.stream.buffers == 3 && Sound::OutputBlock() == 512);
    std::array<unsigned char, 4096> ring{};
    for (unsigned i = 0; i < ring.size(); i += 4) {
        ring[i] = 1;
        ring[i + 1] = 2;
        ring[i + 2] = 3;
        ring[i + 3] = 4;
    }
    const auto id = mixer.OpenRing(ring.data(), ring.size(), {});
    assert(id && a.starts == 1 && mixer.RingLead(id) == 2048);
    mixer.PlayRing(id, true);
    std::array<short, 1024> pcm;
    assert(!a.pull(nullptr, 512) && !a.pull(pcm.data(), 0) && !a.pull(pcm.data(), 513));
    assert(a.pull(pcm.data(), 512));
    for (unsigned i = 0; i < pcm.size(); i += 2) {
        assert(pcm[i] == 513 && pcm[i + 1] == 1027);
    }
    assert(n98_audio_callbacks() == 1 && mixer.RingCursor(id) == 2048);

    // Guest code holds a recursive lock across an update. A concurrent
    // callback must return promptly, without consuming a single guest frame.
    Sound::Lock();
    Sound::Lock();
    auto callback = std::async(std::launch::async, [&] { return a.pull(pcm.data(), 512); });
    assert(callback.wait_for(std::chrono::seconds(3)) == std::future_status::ready);
    assert(callback.get());
    Sound::Unlock();
    Sound::Unlock();
    assert(std::all_of(pcm.begin(), pcm.end(), [](short s) { return !s; }));
    assert(n98_audio_callbacks() == 1 && mixer.RingCursor(id) == 2048);

    n98_audio_pause(true);
    assert(a.paused);
    n98_audio_pause(false);
    assert(a.pauses == 2 && !a.paused && a.starts == 1);
    mixer.SetMasterMute(true);
    pcm.fill(99);
    assert(a.pull(pcm.data(), 128));
    assert(pcm[0] == 0 && pcm[255] == 0 && pcm[256] == 99);
    assert(mixer.RingCursor(id) == 2560 && n98_audio_callbacks() == 2);
    mixer.SetMasterMute(false);

    // A different device can choose a shorter period. Its initial startup
    // failure must tear down the partially opened stream and allow retry.
    n98_audio_install(b.backend(192, 2));
    assert(a.stops == 1 && !b.starts && mixer.RingLead(id) == 768);
    assert(n98_audio_callbacks() == 0);
    b.fail = true;
    assert(!n98_audio_start() && !n98_audio_active() && b.stops == 1);
    b.fail = false;
    assert(mixer.StartOutput() && n98_audio_active() && b.starts == 2);
    assert(b.stream.buffers == 2 && b.stream.period == 192);
    assert(b.pull(pcm.data(), 192) && pcm[0] == 513 && pcm[1] == 1027);
    assert(mixer.RingCursor(id) == 3328);
    mixer.Close(id);
    n98_audio_uninstall();
    n98_audio_uninstall();
    n98_audio_pause(false);
    assert(b.stops == 2 && !b.pauses && !mixer.Live() && !n98_audio_active());

    n98_audio_install(a.backend(0));
    assert(!mixer.Live());
    n98_audio_install({});
    assert(!mixer.Live() && !n98_audio_start() && mixer.StartOutput() && a.starts == 1);
    comparePCM();
    std::puts("12000 PCM buffers, DirectSound lead, nonblocking callback, pause and backend replacement passed");
}
