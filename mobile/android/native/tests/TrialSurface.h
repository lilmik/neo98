// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <chrono>
#include <utility>

// One Windows worker maps, copies, posts and samples these counters.
struct TrialSurface {
    using Clock = std::chrono::steady_clock;
    Clock::duration lock{}, fill{}, post{};
    Clock::time_point mapped{};
};
inline TrialSurface trialSurface;
