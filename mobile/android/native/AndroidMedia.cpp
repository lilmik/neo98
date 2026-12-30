// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../runtime/Outputs.h"
#include "../../core/Runtime.h"
#include "host_vulkan.h"
#ifdef NEO98_ANDROID_TRIAL
#include "tests/TrialSurface.h"
#endif
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <android/native_window.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace {
class AndroidDisplay final : public N98Display::Backend {
    ANativeWindow_Buffer buffer{};
    bool native = false;
    bool restoreFormat = false;

public:
    Gpu::Backend *Install() override {
#ifdef NEO98_ANDROID_TRIAL
        if (trialPath == TrialSurface::Software) return nullptr;
#endif
        auto *gpu = HostVulkan::Install();
        __android_log_print(gpu ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, "Neo98GPU",
            "Renderer %s, Android presentation %s", gpu ? HostVulkan::DeviceName() : "Windows software",
            gpu && HostVulkan::CanPresentAndroid() ? "available" : "CPU");
        return gpu;
    }

    bool Prepare() override {
#ifdef NEO98_ANDROID_TRIAL
        if (trialPath == TrialSurface::Readback) return false;
#endif
        native = HostVulkan::CanPresentAndroid();
        return native;
    }
    bool CanAppendToFlip() const override { return native; }

    N98Display::Result Present(const N98Display::Frame &frame, void *target,
                               void *, N98Display::Completion) override {
        if (!native || !frame.Valid()) return N98Display::Fallback;
        const auto result = HostVulkan::PresentAndroid(frame, static_cast<ANativeWindow *>(target));
        if (result == N98Display::Fallback) {
            // ANativeWindow_lock connects the CPU producer until this Surface
            // is destroyed. Never keep trying Vulkan on a CPU-owned queue.
            __android_log_print(ANDROID_LOG_WARN, "Neo98GPU", "Using synchronized CPU presentation");
        }
        return result;
    }

    void Invalidate() override {
        if (!native) return;
        HostVulkan::InvalidateAndroid();
        native = false;
        restoreFormat = true;
        N98Media::SuspendDirectPresentation();
    }

    void EndSession() override {
        // Aggregate only, once per Windows session. This also lets a local
        // release build confirm actual GPU work without the QA harness.
        const auto stats = HostVulkan::Statistics();
        if (stats.batches || stats.presents) LogStatistics();
        native = false;
        restoreFormat = false;
        HostVulkan::EndSession();
    }

    unsigned long long RenderPasses() const override { return HostVulkan::Statistics().batches; }
    void LogStatistics() const override {
        const auto s = HostVulkan::Statistics();
        __android_log_print(ANDROID_LOG_INFO, "Neo98GPU",
            "draws=%llu batches=%llu pipelines=%llu textures=%llu readbacks=%llu resident=%llu ram=%llu skipped=%llu merged=%llu tnl=%llu",
            s.draws, s.batches, s.pipelines, s.uploads, s.readbacks, s.resident, s.ram, s.skipped,
            s.merged_draws, s.direct_tnl);
    }

    bool Map(void *target, N98Display::Mapping &map) override {
        auto *window = static_cast<ANativeWindow *>(target);
        int width, height;
        neo98_extent(&width, &height);
        // A retiring swapchain may have negotiated BGRA. CPU output always
        // writes RGBA, and must reconnect only after Vulkan has detached.
        if (restoreFormat) {
            if (ANativeWindow_setBuffersGeometry(window, width, height, WINDOW_FORMAT_RGBA_8888)) return false;
            restoreFormat = false;
        }
#ifdef NEO98_ANDROID_TRIAL
        const auto before = TrialSurface::Clock::now();
#endif
        if (ANativeWindow_lock(window, &buffer, nullptr) != 0) return false;
#ifdef NEO98_ANDROID_TRIAL
        trialSurface.mapped = TrialSurface::Clock::now();
        trialSurface.lock += trialSurface.mapped - before;
#endif
        if (buffer.format != WINDOW_FORMAT_RGBA_8888 || !buffer.bits ||
            buffer.width != width || buffer.height != height ||
            width < 1 || width > 4096 || height < 1 || height > 4096 ||
            buffer.stride < width || buffer.stride > INT_MAX / 4) {
            // Every successful lock must be released, including bad geometry.
            ANativeWindow_unlockAndPost(window);
            return false;
        }
        // Write the final channel order once. Reading a mapped window back
        // for a second in-place conversion is particularly costly on Android.
        map = {static_cast<uint8_t *>(buffer.bits), buffer.stride * 4, width, height,
               N98Display::PixelOrder::RGBA};
        return true;
    }

    bool Unmap(void *target) override {
#ifdef NEO98_ANDROID_TRIAL
        const auto before = TrialSurface::Clock::now();
        trialSurface.fill += before - trialSurface.mapped;
#endif
        const int result = ANativeWindow_unlockAndPost(static_cast<ANativeWindow *>(target));
#ifdef NEO98_ANDROID_TRIAL
        trialSurface.post += TrialSurface::Clock::now() - before;
#endif
        return result == 0;
    }
} display;

constexpr unsigned period = 512, buffers = 3;

struct Speaker {
    AAudioStream *device = nullptr;
    N98AudioStream stream{};
    std::atomic<bool> stopped{true}, paused{false}, failed{false};
    std::mutex control;
    std::condition_variable wake;
    std::thread clock;

    static aaudio_data_callback_result_t Fill(AAudioStream *, void *owner, void *data, int32_t frames) {
        auto &self = *static_cast<Speaker *>(owner);
        auto *samples = static_cast<short *>(data);
        while (frames > 0) {
            const unsigned count = std::min(unsigned(frames), self.stream.period);
            if (self.stopped.load() || self.failed.load()) return AAUDIO_CALLBACK_RESULT_STOP;
            if (self.paused.load()) {
                std::memset(samples, 0, count * self.stream.channels * sizeof(short));
            } else if (!self.stream.pull(self.stream.context, samples, count)) {
                return AAUDIO_CALLBACK_RESULT_STOP;
            }
            samples += count * self.stream.channels;
            frames -= count;
        }
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    static void Error(AAudioStream *, void *owner, aaudio_result_t) {
        auto &self = *static_cast<Speaker *>(owner);
        // AAudio cannot be stopped or closed from its own callbacks.
        self.failed = true;
        self.wake.notify_one();
    }

    bool Open() {
        AAudioStreamBuilder *builder = nullptr;
        if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) return false;
        AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
        AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setSampleRate(builder, stream.rate);
        AAudioStreamBuilder_setChannelCount(builder, stream.channels);
        AAudioStreamBuilder_setFramesPerDataCallback(builder, stream.period);
        AAudioStreamBuilder_setBufferCapacityInFrames(builder, stream.period * stream.buffers);
        AAudioStreamBuilder_setDataCallback(builder, Fill, this);
        AAudioStreamBuilder_setErrorCallback(builder, Error, this);
        const auto opened = AAudioStreamBuilder_openStream(builder, &device);
        AAudioStreamBuilder_delete(builder);
        if (opened != AAUDIO_OK || !device) return false;
        if (AAudioStream_getFormat(device) != AAUDIO_FORMAT_PCM_I16 ||
            AAudioStream_getSampleRate(device) != int32_t(stream.rate) ||
            AAudioStream_getChannelCount(device) != int32_t(stream.channels)) return false;
        return AAudioStream_requestStart(device) == AAUDIO_OK;
    }

    void Close() {
        if (!device) return;
        AAudioStream_requestStop(device);
        AAudioStream_close(device);
        device = nullptr;
    }

    // Keep mixer positions and completion notifications advancing even if
    // the device is unavailable. Failed native streams are drained before
    // the first silent pull, so there is only one mixer clock at a time.
    void Clock() {
        using namespace std::chrono;
        std::unique_lock<std::mutex> lock(control);
        while (!stopped.load() && !failed.load()) {
            wake.wait_for(lock, milliseconds(100));
        }
        if (stopped.load()) return;
        Close();
        short scratch[period * 2];
        const auto interval = nanoseconds(1000000000LL * stream.period / stream.rate);
        auto next = steady_clock::now() + interval;
        while (!stopped.load()) {
            if (paused.load()) {
                wake.wait(lock, [&] { return stopped.load() || !paused.load(); });
                next = steady_clock::now() + interval;
                continue;
            }
            if (wake.wait_until(lock, next) != std::cv_status::timeout) continue;
            if (stopped.load() || paused.load()) continue;
            if (!stream.pull(stream.context, scratch, stream.period)) return;
            next = std::max(next + interval, steady_clock::now());
        }
    }

    static bool Start(void *owner, N98AudioStream stream) {
        auto &self = *static_cast<Speaker *>(owner);
        if (stream.period != period || stream.channels != 2 || !stream.rate) return false;
        self.stream = stream;
        self.stopped = self.paused = self.failed = false;
        if (!self.Open()) self.failed = true;
        self.clock = std::thread([&self] { self.Clock(); });
        return true;
    }

    static void Stop(void *owner) {
        auto &self = *static_cast<Speaker *>(owner);
        {
            std::lock_guard<std::mutex> lock(self.control);
            self.stopped = true;
            self.Close();
        }
        self.wake.notify_one();
        if (self.clock.joinable()) self.clock.join();
    }

    static void Pause(void *owner, bool paused) {
        auto &self = *static_cast<Speaker *>(owner);
        std::lock_guard<std::mutex> lock(self.control);
        if (self.paused.exchange(paused) == paused) return;
        if (self.device && !self.failed.load()) {
            if (paused) {
                if (AAudioStream_requestPause(self.device) != AAUDIO_OK) self.failed = true;
                while (!self.failed.load()) {
                    auto state = AAudioStream_getState(self.device);
                    if (state == AAUDIO_STREAM_STATE_PAUSED) break;
                    if (state != AAUDIO_STREAM_STATE_PAUSING ||
                        AAudioStream_waitForStateChange(self.device, state, nullptr,
                                                       250000000) != AAUDIO_OK) self.failed = true;
                }
            } else if (AAudioStream_requestStart(self.device) != AAUDIO_OK) self.failed = true;
            if (self.failed.load()) self.Close();
        }
        self.wake.notify_one();
    }
} speaker;
} // namespace

N98Media::Outputs N98Media::PlatformOutputs() {
    return {display, {&speaker, period, buffers, Speaker::Start, Speaker::Stop, Speaker::Pause}};
}
