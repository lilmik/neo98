// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "TrialFex.h"
#include "TrialSurface.h"
#include <chrono>
#include <cstdio>
#include <ctime>

// Worker-local timings for the original TabletTrial shell and desktop
// boundaries. Keep durations at clock precision until emitting the report.
class TabletBootTrace {
    using Clock = std::chrono::steady_clock;
    using Duration = Clock::duration;
    using TimePoint = Clock::time_point;

    struct Metric {
        Duration total{}, max{};
        long long count = 0;
    };

    struct Phase {
        Duration wall{};
        long long cpuUs = -1;
        Metric step, display, notify, idle;
        long long frames = 0, retries = 0;
        X86::TrialFex jit;
        TrialSurface surface;
    };

public:
    class Timer {
    public:
        Timer(Metric *metric, const Metric *excluded = nullptr)
            : metric_(metric), excluded_(excluded) {
            if (metric_) {
                start_ = Clock::now();
                if (excluded_) excludedBefore_ = excluded_->total;
            }
        }
        Timer(const Timer &) = delete;
        Timer &operator=(const Timer &) = delete;
        ~Timer() { finish(); }

        void finish() {
            if (!metric_) return;
            auto elapsed = Clock::now() - start_;
            if (excluded_) elapsed -= excluded_->total - excludedBefore_;
            metric_->total += elapsed;
            if (elapsed > metric_->max) metric_->max = elapsed;
            ++metric_->count;
            metric_ = nullptr;
        }

    private:
        Metric *metric_;
        const Metric *excluded_;
        TimePoint start_{};
        Duration excludedBefore_{};
    };

    explicit TabletBootTrace(TimePoint start) : start_(start) {}

    void beginStart() {
        phaseBegin_ = Clock::now();
        setup_ = phaseBegin_ - start_;
        phaseCpuBegin_ = threadCpuUs();
    }

    void endStart() {
        const auto now = Clock::now();
        const auto cpu = threadCpuUs();
        startWall_ = now - phaseBegin_;
        startCpuUs_ = cpuElapsed(phaseCpuBegin_, cpu);
        phaseBegin_ = now;
        phaseCpuBegin_ = cpu;
        previousJit_ = sampleJit();
        trialSurface = {};
        active_ = &preShell_;
    }

    void shell(TimePoint now) {
        const auto cpu = threadCpuUs();
        closePhase(now, cpu);
        active_ = &postShell_;
        phaseBegin_ = now;
        phaseCpuBegin_ = cpu;
    }

    void close(TimePoint now) {
        if (active_) closePhase(now, threadCpuUs());
    }

    Timer measureStep() { return Timer(active_ ? &active_->step : nullptr); }
    Timer measureDisplay() {
        return Timer(active_ ? &active_->display : nullptr, active_ ? &active_->notify : nullptr);
    }
    Timer measureNotify() { return Timer(active_ ? &active_->notify : nullptr); }
    Timer measureIdle() { return Timer(active_ ? &active_->idle : nullptr); }

    void frameResult(bool complete, bool retry) {
        if (!active_) return;
        if (complete) ++active_->frames;
        if (retry) ++active_->retries;
    }

    // Android logcat accepts a single line well above this report's size.
    void format(char (&out)[2048]) const {
        char pre[768], post[768];
        formatPhase(pre, preShell_);
        formatPhase(post, postShell_);
        std::snprintf(out, sizeof(out),
            "{\"setup_us\":%lld,\"start_us\":%lld,\"start_cpu_us\":%lld,"
            "\"pre_shell\":%s,\"post_shell\":%s}",
            us(setup_), us(startWall_), startCpuUs_, pre, post);
    }

private:
    static X86::TrialFex sampleJit() {
#ifdef NEO98_ANDROID_FEX
        return X86::ReadAndroidFexTrial();
#else
        return {};
#endif
    }

    static long long us(Duration d) {
        return std::chrono::duration_cast<std::chrono::microseconds>(d).count();
    }

    static long long threadCpuUs() {
        timespec ts{};
        if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return -1;
        return static_cast<long long>(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
    }

    static long long cpuElapsed(long long start, long long end) {
        return start < 0 || end < start ? -1 : end - start;
    }

    void closePhase(TimePoint now, long long cpu) {
        active_->wall = now - phaseBegin_;
        active_->cpuUs = cpuElapsed(phaseCpuBegin_, cpu);
        const auto jit = sampleJit();
        active_->jit = {jit.compiles - previousJit_.compiles,
                        jit.compileNs - previousJit_.compileNs,
                        jit.clears - previousJit_.clears,
                        jit.faults - previousJit_.faults,
                        jit.emulations - previousJit_.emulations,
                        jit.drops - previousJit_.drops};
        previousJit_ = jit;
        active_->surface = std::exchange(trialSurface, {});
        active_ = nullptr;
    }

    static void formatPhase(char (&out)[768], const Phase &p) {
        std::snprintf(out, sizeof(out),
            "{\"wall_us\":%lld,\"cpu_us\":%lld,\"step_us\":%lld,\"steps\":%lld,\"step_max_us\":%lld,"
            "\"display_us\":%lld,\"displays\":%lld,\"display_max_us\":%lld,"
            "\"notify_us\":%lld,\"notifications\":%lld,\"idle_us\":%lld,\"idles\":%lld,"
            "\"frames\":%lld,\"retries\":%lld,\"compiles\":%llu,\"jit_us\":%llu,\"clears\":%llu,"
            "\"faults\":%llu,\"emulations\":%llu,\"smc_drops\":%llu,"
            "\"lock_us\":%lld,\"fill_us\":%lld,\"post_us\":%lld}",
            us(p.wall), p.cpuUs, us(p.step.total), p.step.count, us(p.step.max),
            us(p.display.total), p.display.count, us(p.display.max),
            us(p.notify.total), p.notify.count, us(p.idle.total), p.idle.count, p.frames, p.retries,
            p.jit.compiles, p.jit.compileNs / 1000, p.jit.clears,
            p.jit.faults, p.jit.emulations, p.jit.drops,
            us(p.surface.lock), us(p.surface.fill), us(p.surface.post));
    }

    const TimePoint start_;
    Duration setup_{}, startWall_{};
    long long startCpuUs_ = -1, phaseCpuBegin_ = -1;
    TimePoint phaseBegin_{};
    Phase preShell_, postShell_;
    X86::TrialFex previousJit_;
    Phase *active_ = nullptr;
};
