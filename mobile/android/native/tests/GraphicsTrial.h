// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "TrialSurface.h"
#include "host_vulkan.h"
#include "../../../../ios/runtime/Mobile.h"
#include "../../../../src/x86_cpu.h"
#include <algorithm>
#include <android/log.h>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace X86 {
extern unsigned android_trial_frames;
extern unsigned long long trial_dp2_read, trial_dp2_reused;
extern bool trial_read_full;
}

// Built only into a QA APK. The only possible launch targets are below, on
// TabletTrial's validated disposable drive. Never transfer guest memory or
// capture a frame during a timed run.
class GraphicsTrial {
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    std::string scene, path, rate, command;
    const char *expectedTitle = nullptr;
    unsigned seconds = 0;
    Time armed{}, first{}, start{}, last{};
    long long cpuStart = 0, submitUs = 0;
    unsigned late = 0;
    long long lateInterval = 0, lateSubmit = 0;
    TrialGpu stages, lateStages;
    HostVulkan::AndroidStats initial{};
    unsigned long long dp2Read = 0, dp2Reused = 0;
    unsigned flips = 0, paced = 0, guest = 0, frames = 0, copied = 0, retries = 0;
    std::vector<long long> intervals;
    bool finished = false;

    static long long us(Time a, Time b) {
        return std::chrono::duration_cast<std::chrono::microseconds>(b - a).count();
    }
    static long long cpu() {
        timespec t{};
        return clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t) == 0 ?
            static_cast<long long>(t.tv_sec) * 1000000 + t.tv_nsec / 1000 : -1;
    }

public:
    bool configure(const std::string &scratch) {
        trialPath = TrialSurface::Direct;
        // No flags survive a reboot in the QA process.
        unsetenv("NEO98_UNCAPPED");
        unsetenv("NEO98_VULKAN_NO_MERGE");
        unsetenv("NEO98_VULKAN_CONVERT_VERTICES");
        unsetenv("NEO98_VULKAN_OVERLAP_RAM");
        unsetenv("NEO98_VULKAN_REBIND");
        X86::trial_read_full = false;
        neo98_trial_command("");
        std::ifstream spec(scratch + "/../.graphics");
        if (!spec) return true;
        if (!(spec >> scene >> path >> rate >> seconds) || seconds < 3 || seconds > 60 ||
            (rate != "paced" && rate != "uncapped")) return false;
        if (path == "software") trialPath = TrialSurface::Software;
        else if (path == "readback") trialPath = TrialSurface::Readback;
        else if (path != "direct") return false;
        std::string flag;
        while (spec >> flag) {
            if (flag == "unmerged") setenv("NEO98_VULKAN_NO_MERGE", "1", 1);
            else if (flag == "converted") setenv("NEO98_VULKAN_CONVERT_VERTICES", "1", 1);
            else if (flag == "overlap") setenv("NEO98_VULKAN_OVERLAP_RAM", "1", 1);
            else if (flag == "rebind") setenv("NEO98_VULKAN_REBIND", "1", 1);
            else if (flag == "full") X86::trial_read_full = true;
            else return false;
        }
        if (scene == "browser") return rate == "paced";
        if (X86::ProcessCpuBackend() != X86::CpuBackend::Fex) return false;
        if (scene == "grid" || scene == "layers") {
            const bool rgb = trialPath == TrialSurface::Software;
            expectedTitle = rgb ? "|N98scene rgb" : "|N98scene hal";
            command = rgb ? "N98GFX.EXE rgb" : "N98GFX.EXE hal";
            if (scene == "layers") {
                expectedTitle = rgb ? "|N98layers rgb" : "|N98layers hal";
                command += " layers";
            }
        } else if (scene == "rgb555" && trialPath != TrialSurface::Software) {
            expectedTitle = "|N98rgb555 hal";
            command = "N98GFX.EXE rgb555";
        } else if (scene == "palette" && trialPath != TrialSurface::Readback) {
            expectedTitle = "|N98palette";
            command = "N98GFX.EXE palette";
        } else if ((scene == "demo" || scene == "still") && trialPath != TrialSurface::Software) {
            expectedTitle = "|NEO98 Direct3D Demo";
            command = "DEMO3D.EXE 1024x768 32 detail=2";
            if (scene == "still") command += " still";
        } else return false;
        if (rate == "uncapped") {
            command += " novsync";
            setenv("NEO98_UNCAPPED", "1", 1);
        }
        neo98_trial_command(command.c_str());
        intervals.reserve(60 * seconds + 100);
        armed = Clock::now();
        return true;
    }

    bool active() const { return expectedTitle != nullptr; }
    const char *program(const char *original) const {
        if (!active()) return original;
        return scene == "demo" || scene == "still" ? R"(C:\N98TEST\DEMO3D.EXE)" : R"(C:\N98GFX.EXE)";
    }

    // Completed submissions to the Android producer, not physical display
    // refreshes. Guest flips and Windows notifications are counted separately.
    void presented(int result, int w, int h, double elapsed) {
        if (!active() || finished) return;
        if (result == N98DisplayRetry) {
            if (start != Time{}) ++retries;
            return;
        }
        if (result != N98DisplayReady && result != N98DisplayCopied) return;
        const auto now = Clock::now();
        if (first == Time{}) {
            const char *title = neo98_test_window();
            if (title && std::string_view(title).find("|N98error") != std::string_view::npos) {
                fail("fixture-error");
                return;
            }
            if (w != 1024 || h != 768 || !title ||
                std::string_view(title).find(expectedTitle) == std::string_view::npos) return;
            if (scene != "palette" && trialPath != TrialSurface::Software && !HostVulkan::Statistics().draws)
                return;
            first = now;
        }
        if (w != 1024 || h != 768) { fail("mode-changed"); return; }
        if (start == Time{}) {
            if (now - first < std::chrono::seconds(3)) return;
            start = last = now;
            cpuStart = cpu();
            flips = neo98_trial_flips();
            paced = neo98_paced_serial();
            guest = neo98_frame_serial();
            frames = X86::android_trial_frames;
            initial = HostVulkan::Statistics();
            dp2Read = X86::trial_dp2_read;
            dp2Reused = X86::trial_dp2_reused;
            return;
        }
        copied += result == N98DisplayCopied;
        const auto delivery = static_cast<long long>(elapsed * 1000000);
        submitUs += delivery;
        intervals.push_back(us(last, now));
        if (result == N98DisplayReady) stages.add(trialGpu);
        if (intervals.back() > 20000) {
            ++late;
            lateInterval += intervals.back();
            lateSubmit += delivery;
            if (result == N98DisplayReady) lateStages.add(trialGpu);
        }
        last = now;
        if (now - start < std::chrono::seconds(seconds)) return;
        const auto cpuEnd = cpu();
        const auto end = HostVulkan::Statistics();
        finished = true;
        std::sort(intervals.begin(), intervals.end());
        __android_log_print(ANDROID_LOG_INFO, "Neo98GfxTrial",
            "{\"status\":\"ok\",\"scene\":\"%s\",\"path\":\"%s\",\"pace\":\"%s\","
            "\"startup_us\":%lld,\"wall_us\":%lld,\"cpu_us\":%lld,\"submit_us\":%lld,"
            "\"frames\":%zu,\"p95_us\":%lld,\"max_us\":%lld,\"copied\":%u,\"retries\":%u,"
            "\"flips\":%u,\"paced\":%u,\"updates\":%u,\"draws\":%llu,\"batches\":%llu,"
            "\"resident\":%llu,\"ram\":%llu,\"readbacks\":%llu,\"skipped\":%llu,"
            "\"pipelines\":%llu,\"uploads\":%llu,\"blits\":%llu,\"descriptors\":%llu,"
            "\"guest_frames\":%u,\"textures_bgra_total\":%llu,\"textures_bc_total\":%llu,"
            "\"textures_decoded_total\":%llu,\"texture_hits\":%llu,\"merged_draws\":%llu,"
            "\"dp2_bytes\":%llu,\"dp2_reuse\":%llu,\"direct_tnl\":%llu,\"direct_screen\":%llu,"
            "\"alternate_ram\":%llu,\"extra_ram_bytes\":%llu,\"late_frames\":%u,\"late_us\":%lld,\"late_submit_us\":%lld,"
            "\"binding_writes\":%llu,\"binding_skips\":%llu,"
            "\"gpu_us\":{\"wait\":%lld,\"upload\":%lld,\"window\":%lld,\"commands\":%lld,\"present\":%lld},"
            "\"late_gpu_us\":{\"wait\":%lld,\"upload\":%lld,\"window\":%lld,\"commands\":%lld,\"present\":%lld}}",
            scene.c_str(), path.c_str(), rate.c_str(), us(armed, first), us(start, now),
            cpuStart >= 0 && cpuEnd >= cpuStart ? cpuEnd - cpuStart : -1LL, submitUs,
            intervals.size(), intervals[(intervals.size() * 95 - 1) / 100], intervals.back(), copied, retries,
            neo98_trial_flips() - flips, neo98_paced_serial() - paced, neo98_frame_serial() - guest,
            end.draws - initial.draws, end.batches - initial.batches, end.resident - initial.resident,
            end.ram - initial.ram, end.readbacks - initial.readbacks, end.skipped - initial.skipped,
            end.pipelines - initial.pipelines, end.uploads - initial.uploads, end.blits - initial.blits,
            end.descriptors - initial.descriptors, X86::android_trial_frames - frames,
            end.native_bgra_uploads, end.native_bc_uploads, end.decoded_uploads,
            end.texture_hits - initial.texture_hits, end.merged_draws - initial.merged_draws,
            X86::trial_dp2_read - dp2Read, X86::trial_dp2_reused - dp2Reused,
            end.direct_tnl - initial.direct_tnl, end.direct_screen - initial.direct_screen,
            end.alternate_ram - initial.alternate_ram, end.extra_ram_bytes, late, lateInterval, lateSubmit,
            end.binding_writes - initial.binding_writes, end.binding_skips - initial.binding_skips,
            stages.micros(TrialGpu::Wait), stages.micros(TrialGpu::Upload), stages.micros(TrialGpu::Window),
            stages.micros(TrialGpu::Commands), stages.micros(TrialGpu::Present),
            lateStages.micros(TrialGpu::Wait), lateStages.micros(TrialGpu::Upload), lateStages.micros(TrialGpu::Window),
            lateStages.micros(TrialGpu::Commands), lateStages.micros(TrialGpu::Present));
    }
    void fail(const char *reason) {
        if (!active() || finished) return;
        finished = true;
        __android_log_print(ANDROID_LOG_ERROR, "Neo98GfxTrial", "{\"status\":\"%s\"}", reason);
    }
};
