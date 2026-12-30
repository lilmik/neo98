// SPDX-License-Identifier: GPL-2.0-or-later
#include "Session.h"
#include "Runtime.h"
#include <algorithm>
#include <bitset>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace {
constexpr double framePeriod = 1.0 / 60;
double uptime() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Input {
    int kind;
    int32_t x, y;
    uint32_t flags;
    std::string text;

    bool physical() const {
        return kind == N98SessionPointer || kind == N98SessionTrackpad ||
               kind == N98SessionScroll || kind == N98SessionHardware || kind == N98SessionArrow ||
               (kind == N98SessionKey && (flags & (N98TouchDown | N98TouchUp)));
    }
    bool volumeKey() const {
        return kind == N98SessionKey && x >= 0xad && x <= 0xaf && !flags;
    }
    bool needsTextQueue() const {
        if (kind != N98SessionKey) return kind == N98SessionText;
        // Keep system shortcuts available even when a game stops reading text.
        if (physical() || (x == 0x73 && flags == 4)) return false;
        return !((x == 46 && flags == 6) || (x == 9 && (flags == 4 || flags == 5)) ||
                 (x == 27 && flags == 2) || ((x == 0x5b || x == 0x5c) && !flags) || volumeKey());
    }
    void dispatch() const {
        switch (kind) {
            case N98SessionPointer: neo98_pointer(x, y, flags); break;
            case N98SessionTrackpad: neo98_trackpad(x, y, flags); break;
            case N98SessionScroll: neo98_scroll(x, y); break;
            case N98SessionHardware: neo98_hardware_key(x, flags != 0); break;
            case N98SessionArrow: neo98_arrow(x, flags != 0); break;
            case N98SessionKey: neo98_key(x, flags); break;
            case N98SessionGameKey: neo98_game_key(x); break;
            case N98SessionText: neo98_text(text.c_str()); break;
            case N98SessionLaunch: neo98_open(text.c_str()); break;
            case N98SessionResize: neo98_resize_desktop(x, y); break;
        }
    }
};

using Queue = std::deque<Input>;
void discardPhysical(Queue &queue) {
    queue.erase(std::remove_if(queue.begin(), queue.end(),
                               [](const Input &input) { return input.physical(); }), queue.end());
}
int32_t addMotion(int32_t a, int32_t b) {
    return int32_t(std::clamp<int64_t>(int64_t(a) + b, INT32_MIN, INT32_MAX));
}
} // namespace

struct N98Session {
    explicit N98Session(N98SessionClock clock) : now(clock ? clock : uptime) {}

    // Producers touch only this group, always under the same lock. Never
    // enter the guest or the platform renderer with the lock held.
    std::mutex mutex;
    std::condition_variable wake;
    Queue waiting;
    bool paused = false, flush = false, release = false;
    bool sendingFrame = false, retryFrame = false, syncFeedbackReady = false;

    // Everything below belongs to the Windows worker thread.
    const N98SessionClock now;
    Queue events;
    bool machinePaused = false, shell = false, muted = false;
    int volume = -1;
    double blockedSince = -1, nextFlush = 0, nextVolume = 0;
    double nextFrame = 0, lastFlip = 0, flipPeriod = framePeriod, activeUntil = 0;
    double syncPresentUntil = 0;
    bool quiet = false;
    unsigned lastPaced = 0, lastFrame = 0;
    bool presented = false;
    int status = N98SessionStopped;
    std::string error;

    void enqueue(int kind, int32_t x, int32_t y, uint32_t flags, std::string_view text);
    bool prepareTurn();
    bool capture(double time, bool interactive);
    void finish(bool failed);
};

N98Session *n98_session_create(N98SessionClock clock) { return new N98Session(clock); }
void n98_session_destroy(N98Session *s) { delete s; }

void N98Session::enqueue(int kind, int32_t x, int32_t y, uint32_t flags, std::string_view text) {
    if (kind == N98SessionResize) {
        // Retain the most recent orientation even while paused.
        waiting.erase(std::remove_if(waiting.begin(), waiting.end(),
                       [](const Input &i) { return i.kind == N98SessionResize; }), waiting.end());
    } else if ((kind == N98SessionPointer || kind == N98SessionTrackpad) && waiting.size() >= 2) {
        auto &last = waiting.back();
        const auto &prior = waiting[waiting.size() - 2];
        // Preserve the exact initial down/up position of each button state.
        if (last.kind == kind && prior.kind == kind && last.flags == flags && prior.flags == flags) {
            last.x = kind == N98SessionPointer ? x : addMotion(last.x, x);
            last.y = kind == N98SessionPointer ? y : addMotion(last.y, y);
            return;
        }
    } else if (kind == N98SessionText && text.size() > 16) {
        // Split pasted UTF-8 after the scalar reaching 16 bytes, never in
        // the middle of a multibyte character. Keep each text-ready check.
        while (!text.empty()) {
            auto count = std::min<size_t>(16, text.size());
            while (count < text.size() && (uint8_t(text[count]) & 0xc0) == 0x80) ++count;
            waiting.push_back({kind, x, y, flags, std::string(text.substr(0, count))});
            text.remove_prefix(count);
        }
        return;
    }
    waiting.push_back({kind, x, y, flags, std::string(text)});
}

static void submit(N98Session *s, int kind, int32_t x, int32_t y, uint32_t flags, std::string_view text) {
    if (kind < N98SessionPointer || kind > N98SessionArrow) return;
    if (kind == N98SessionKey && (x < 1 || x > 255)) return;
    if (kind == N98SessionHardware && (x < 0 || x > 255)) return;
    if (kind == N98SessionArrow && (x < 37 || x > 40 || flags > 1)) return;
    {
        std::lock_guard<std::mutex> lock(s->mutex);
        if (s->paused && kind != N98SessionResize) return;
        s->enqueue(kind, x, y, flags, text);
    }
    s->wake.notify_one();
}

void n98_session_send(N98Session *s, int kind, int32_t x, int32_t y, uint32_t flags, const char *text) {
    submit(s, kind, x, y, flags, text ? text : "");
}

void n98_session_text(N98Session *s, const uint8_t *bytes, size_t length) {
    if (bytes) submit(s, N98SessionText, 0, 0, 0, {reinterpret_cast<const char *>(bytes), length});
}

void n98_session_release(N98Session *s) {
    {
        std::lock_guard<std::mutex> lock(s->mutex);
        discardPhysical(s->waiting);
        s->release = true;
    }
    s->wake.notify_one();
}

void n98_session_pause(N98Session *s, int paused) {
    {
        std::lock_guard<std::mutex> lock(s->mutex);
        s->paused = paused != 0;
        if (paused) {
            discardPhysical(s->waiting);
            s->release = s->flush = true;
        }
    }
    s->wake.notify_one();
}

void n98_session_frame_done(N98Session *s, int retry) {
    std::lock_guard<std::mutex> lock(s->mutex);
    s->syncFeedbackReady = s->sendingFrame && !retry;
    s->retryFrame = retry != 0;
    s->sendingFrame = false;
}

void n98_session_sync_presented(N98Session *s, double seconds) {
    {
        std::lock_guard<std::mutex> lock(s->mutex);
        if (!std::exchange(s->syncFeedbackReady, false)) return;
    }
    if (seconds > framePeriod)
        s->syncPresentUntil = s->now() + std::min(framePeriod, seconds - framePeriod);
}

bool N98Session::prepareTurn() {
    for (;;) {
        bool releaseNow, flushNow, suspend;
        {
            std::unique_lock<std::mutex> lock(mutex);
            wake.wait(lock, [this] { return !paused || flush; });
            releaseNow = std::exchange(release, false);
            flushNow = std::exchange(flush, false);
            suspend = paused;
            // Losing focus can also invalidate a partially dispatched batch.
            if (releaseNow) discardPhysical(events);
            if (events.empty() && !waiting.empty()) events.swap(waiting);
        }

        // The guest ignores physical input while suspended. Resume first.
        if (machinePaused && !suspend) {
            neo98_pause(0);
            machinePaused = false;
            syncPresentUntil = 0;
        }
        if (releaseNow) {
            neo98_release_input();
            syncPresentUntil = 0;
        }
        bool interactive = false;
        std::bitset<516> changed;
        while (!events.empty()) {
            const auto &event = events.front();
            // DirectInput polling needs a turn between the edges of one
            // key, but let independent keys in the same chord through.
            if (event.kind == N98SessionHardware || event.kind == N98SessionArrow ||
                (event.kind == N98SessionKey && event.physical())) {
                const auto index = event.kind == N98SessionHardware ? event.x :
                    event.kind == N98SessionArrow ? 256 + event.x - 37 : 260 + event.x;
                if (changed[index]) break;
                changed[index] = true;
            }
            if (event.needsTextQueue() && !neo98_text_ready()) {
                const double time = now();
                if (blockedSince < 0) blockedSince = time;
                if (time - blockedSince < 0.5) break;
            }
            blockedSince = -1;
            interactive = true;
            if (event.volumeKey()) nextVolume = 0;
            event.dispatch();
            events.pop_front();
        }
        if (machinePaused != suspend) {
            neo98_pause(suspend);
            machinePaused = suspend;
        }
        if (flushNow) neo98_flush();
        if (!suspend) return interactive;
    }
}

// A paced flip is a complete picture. Avoid recapturing the old front
// just before the next flip, then fall back to timed GDI if flips stop.
bool N98Session::capture(double time, bool interactive) {
    if (interactive) syncPresentUntil = 0;
    const unsigned paced = neo98_paced_serial();
    const bool flipped = paced != lastPaced;
    const double grace = std::min(0.100, flipPeriod * 1.5);
    if (!flipped && (time < nextFrame || (!interactive && time - lastFlip < grace))) return false;
    const unsigned serial = neo98_frame_serial();
    {
        std::lock_guard<std::mutex> lock(mutex);
        // Expensive synchronous presents leave a small window for guest work.
        if (!flipped && !retryFrame && time < syncPresentUntil) return false;
        if (sendingFrame || (!flipped && presented && serial == lastFrame && !retryFrame)) return false;
        sendingFrame = true;
        retryFrame = false;
        syncFeedbackReady = false;
    }
    syncPresentUntil = 0;
    if (flipped) {
        const double elapsed = time - lastFlip;
        flipPeriod = elapsed > 0.2 ? framePeriod :
            std::max(framePeriod, flipPeriod * 0.65 + std::min(0.067, elapsed) * 0.35);
        lastFlip = time;
    }
    lastPaced = paced;
    nextFrame = (flipped || time - nextFrame > framePeriod * 0.5 ? time : nextFrame) + framePeriod;
    lastFrame = serial;
    presented = true;
    return true;
}

void N98Session::finish(bool failed) {
    if (failed) error = neo98_error();  // Runtime teardown may reset its error.
    const bool restart = neo98_finish() != 0;
    status = failed ? N98SessionFailed : restart ? N98SessionReboot : N98SessionStopped;
}

int n98_session_start(N98Session *s, const char *drive, const char *program, int width, int height) {
    if (neo98_start(drive, program, width, height) != 1) {
        s->finish(true);
        return 0;
    }
    s->nextFlush = s->now() + 15;
    s->status = N98SessionRunning;
    return 1;
}

const char *n98_session_error(const N98Session *s) { return s->error.c_str(); }

void n98_session_stop(N98Session *s) {
    if (s->status == N98SessionRunning) s->finish(false);
}

N98SessionStep n98_session_step(N98Session *s, void (*after_pump)(void)) {
    N98SessionStep step{};
    step.volume = -1;
    if (s->status == N98SessionRunning) {
        const bool interactive = s->prepareTurn();
        const int result = neo98_pump();
        if (after_pump) after_pump();
        if (result <= 0) {
            s->finish(result < 0);
        } else {
            if (!s->shell && neo98_shell_ready() == 1) {
                s->shell = true;
                step.shell = 1;
            }
            const double time = s->now();
            if (s->shell && time >= s->nextVolume) {
                s->nextVolume = time + 0.25;
                const int volume = neo98_master_volume();
                const bool muted = neo98_master_muted() != 0;
                if (volume != s->volume || muted != s->muted) {
                    step.volume = s->volume = volume;
                    step.muted = s->muted = muted;
                }
            }
            if (time >= s->nextFlush) {
                neo98_flush();
                s->nextFlush = time + 15;
            }
            if (s->capture(time, interactive)) {
                step.present = 1;
                step.half_width = neo98_half_width() == 1;
            }
            // A producer wakes the worker through the condition variable.
            // Keep the short poll during input, animation and startup.
            if (interactive || step.present || !s->shell) s->activeUntil = time + 0.25;
            s->quiet = s->presented && time >= s->activeUntil && s->events.empty();
        }
    }
    step.status = s->status;
    return step;
}

void n98_session_idle(N98Session *s) {
    if (s->status != N98SessionRunning) return;
    const auto delay = neo98_idle_wait_us(s->quiet ? 24000 : 6000);
    if (!delay) return;
    std::unique_lock<std::mutex> lock(s->mutex);
    if ((s->events.empty() || s->blockedSince >= 0) && s->waiting.empty() &&
        !s->paused && !s->flush && !s->release)
        s->wake.wait_for(lock, std::chrono::microseconds(
            s->retryFrame || s->sendingFrame ? std::min(6000u, delay) : delay));
}
