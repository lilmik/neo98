// SPDX-License-Identifier: GPL-2.0-or-later
// Developer builds only. Counters are cumulative, in microseconds. Windows
// uses one OS thread. Only the Metal completion handler runs off that thread.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdio>

namespace MobileProfile {
using Time = std::chrono::steady_clock;
using Count = unsigned long long;
inline FILE *log;
inline Time::time_point started, next;
inline Count draws, submitted, tnl, tnlPrimitives, screen, textures, dxt, copies;
inline Count resident, shared, unchanged;
// Count actual work on the submission thread. Constants cover the two
// common D3D blocks, not application-defined shader registers.
inline Count bindRequests, bindChanges, vertexOffsets, uniformRequested, uniformWritten;
inline Count textureMisses, sourceChecks, sourceMatches, colorDownloads, depthDownloads;
inline std::atomic<Count> completed{}, timed{}, gpuUs{}, errors{};

struct Timer {
    Time::time_point begin;
    Time::duration elapsed{};
    Count micros() const { return std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count(); }
    unsigned depth = 0;
};
inline Timer replay, engine, wait, copy, draw, display, displayWait, depthWait;
struct Scope {
    Timer &timer;
    explicit Scope(Timer &t) : timer(t) {
        if (log && !timer.depth++) timer.begin = Time::now();
    }
    ~Scope() {
        if (log && !--timer.depth)
            timer.elapsed += Time::now() - timer.begin;
    }
};

inline void sample(unsigned presents) {
    const auto now = Time::now();
    if (now < next) return;
    next = now + std::chrono::seconds(2);
    std::fprintf(log, "%.6f,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
                      "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
                 std::chrono::duration<double>(now - started).count(), presents, copies,
                 engine.micros(), draw.micros(), copy.micros(), wait.micros(), draws, submitted, tnl, tnlPrimitives,
                 screen, textures, dxt, completed.load(), timed.load(), gpuUs.load(), errors.load(),
                 resident, shared, unchanged, display.micros(),
                 bindRequests, bindChanges, vertexOffsets, uniformRequested, uniformWritten,
                 textureMisses, sourceChecks, sourceMatches, colorDownloads, depthDownloads,
                 displayWait.micros(), depthWait.micros());
    std::fflush(log);
}
}
