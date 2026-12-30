// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <chrono>
#include <utility>

// One Windows worker maps, copies, posts and samples these counters.
struct TrialSurface {
    enum Path { Software, Readback, Direct };
    using Clock = std::chrono::steady_clock;
    Clock::duration lock{}, fill{}, post{};
    Clock::time_point mapped{};
};
inline TrialSurface trialSurface;
// Distinct from the timers which are reset after each measurement phase.
inline TrialSurface::Path trialPath = TrialSurface::Direct;

// On the Windows thread only. No per-frame logging or driver timestamp
// queries. Capture CPU-side waits separately from the RAM upload.
struct TrialGpu {
    using Clock = TrialSurface::Clock;
    static constexpr unsigned Wait = 0, Upload = 1, Window = 2, Commands = 3, Present = 4, Count = 5;
    Clock::duration parts[Count]{};
    Clock::time_point last{};
    void begin() {
        for (auto &t : parts) t = {};
        last = Clock::now();
    }
    void mark(unsigned index) {
        const auto now = Clock::now();
        parts[index] += now - last;
        last = now;
    }
    void add(const TrialGpu &frame) {
        for (unsigned i = 0; i < Count; ++i) parts[i] += frame.parts[i];
    }
    long long micros(unsigned i) const {
        return std::chrono::duration_cast<std::chrono::microseconds>(parts[i]).count();
    }
};
inline TrialGpu trialGpu;
