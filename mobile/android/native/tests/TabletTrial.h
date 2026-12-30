// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "TabletBootTrace.h"
#include "TrialSurface.h"
#include "host_vulkan.h"
#include "../../../core/Session.h"
#include "../../../core/Runtime.h"
#include "../../../../ios/runtime/Mobile.h"
#include "../../../../src/x86_cpu.h"
#include <android/log.h>
#include <charconv>
#include <chrono>
#include <ctime>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

// One trial per guest session, constructed on the Windows worker before start.
// Observe the selected complete frames before normal Android presentation.
class TabletTrial {
public:
    // Fail closed. Even a manually started QA build must never launch a
    // browser on the system selected in the library. Only benchmark.py
    // creates the marker after it has made an independent C + registry copy.
    static std::string scratchDrive(const std::string &selected, bool &bootOnly) {
        constexpr std::string_view systems = "/files/Systems/";
        const auto split = selected.rfind(systems);
        if (split == std::string::npos || !endsWith(selected, "/C")) return {};
        const auto begin = split + systems.size();
        const auto id = selected.substr(begin, selected.size() - begin - 2);
        if (id.size() != 36 || id.find_first_not_of("0123456789abcdefABCDEF-") != id.npos) return {};
        const auto dir = selected.substr(0, split) + "/cache/Neo98-Tablet-Trial/" + id;
        std::ifstream marker(dir + "/.ready");
        std::string ready, mode;
        if (!std::getline(marker, ready) || ready != id) return {};
        if (std::getline(marker, mode) && mode != "boot-only") return {};
        bootOnly = mode == "boot-only";
        return dir + "/C";
    }

    TabletTrial(N98Session *session, bool bootOnly, bool graphics = false)
        : session_(session), bootOnly_(bootOnly), start_(Clock::now()), engine_(engineName()), cpuStart_(processCpuMs()),
          bootTrace_(start_), deadline_(start_ + std::chrono::seconds(60)) {
        if (graphics) stage_ = Stage::Done;
    }

    TabletBootTrace &bootTrace() { return bootTrace_; }
    void presented(int result, double elapsed) {
        if (stage_ == Stage::Done) return;
        frames_ += result == N98DisplayReady || result == N98DisplayCopied;
        copied_ += result == N98DisplayCopied;
        retries_ += result == N98DisplayRetry;
        submitUs_ += static_cast<long long>(elapsed * 1000000);
    }

    TabletTrial(const TabletTrial &) = delete;
    TabletTrial &operator=(const TabletTrial &) = delete;

    ~TabletTrial() {
        if (stage_ != Stage::Done) finish("interrupted");
    }

    void step(const N98SessionStep &step) {
        if (stage_ == Stage::Done) return;
        const auto now = Clock::now();
        if (step.status != N98SessionRunning) {
            finish("interrupted");
            return;
        }
        if (step.shell && !shell_) {
            shell_ = true;
            shellMs_ = elapsed(start_, now);
            bootTrace_.shell(now);
        }
        const bool expired = now >= deadline_;
        if (stage_ == Stage::Desktop || stage_ == Stage::Home || stage_ == Stage::Page) {
            if (expired) {
                finish(stage_ == Stage::Desktop ? "desktop-timeout" :
                       stage_ == Stage::Home ? "home-timeout" : "page-timeout");
                return;
            }
        }
        // Advance input waits even when the guest has stopped producing frames.
        if (stage_ == Stage::Location || stage_ == Stage::Typing || stage_ == Stage::Navigate) {
            if (!expired) return;
            if (stage_ == Stage::Location) {
                n98_session_send(session_, N98SessionKey, 0x4c, 0, 2, nullptr); // Ctrl+L
                stage_ = Stage::Typing;
                deadline_ = now + std::chrono::milliseconds(500);
            } else if (stage_ == Stage::Typing) {
                n98_session_send(session_, N98SessionText, 0, 0, 0, "file:///C:/N98CPU.HTM");
                stage_ = Stage::Navigate;
                deadline_ = now + std::chrono::milliseconds(1500);
            } else {
                stage_ = Stage::Page;
                navigated_ = Clock::now();
                pageCpuStart_ = processCpuMs();
                nextPageProbe_ = navigated_;
                deadline_ = navigated_ + std::chrono::seconds(40);
                n98_session_send(session_, N98SessionKey, 13, 0, 0, nullptr);
            }
            return;
        }

        // Page completion is carried by the title and does not require a
        // visible redraw. Check it at most every 25 ms between frames.
        const bool pageProbe = stage_ == Stage::Page && now >= nextPageProbe_;
        const bool exitingSettle = stage_ == Stage::Settle && expired;
        if (!step.present && !exitingSettle && !pageProbe) return;
        if (stage_ == Stage::Page) nextPageProbe_ = now + std::chrono::milliseconds(25);
        const char *description = neo98_test_window();
        const std::string_view window = description ? description : "";
        if (endsWith(window, "|Session Manager")) {
            finish(stage_ == Stage::Page ? "page-prompt" :
                   stage_ == Stage::Home ? "home-prompt" : "desktop-prompt");
            return;
        }
        if (stage_ == Stage::Page) {
            if (window.find("N98error") != window.npos) {
                finish("page-error");
                return;
            }
            const auto marker = window.find("N98done_");
            if (marker == window.npos) return;
            pageMs_ = elapsed(navigated_, now);
            pageCpuMs_ = cpuElapsed(pageCpuStart_);
            const bool parsed = parseResults(window.substr(marker + std::string_view("N98done_").size()));
            finish(parsed && checksum_ == 58887 && scrollY_ == 768 ? "ok" : "page-invalid-result");
            return;
        }

        if (stage_ == Stage::Settle) {
            if (!startsWith(window, "Progman|")) {
                finish("desktop-interrupted");
            } else if (exitingSettle) {
                stage_ = Stage::Home;
                opened_ = Clock::now();
                homeCpuStart_ = processCpuMs();
                deadline_ = opened_ + std::chrono::seconds(75);
                n98_session_send(session_, N98SessionLaunch, 0, 0, 0,
                    R"(C:\Program Files\RetroZilla\retrozilla.exe)");
            }
            return;
        }

        if (stage_ == Stage::Desktop && !shell_) return;
        if (stage_ == Stage::Home && window.find("RetroZilla Home") == window.npos) return;
        int width = 0, height = 0;
        if (!neo98_frame_ready()) return;
        neo98_extent(&width, &height);
        if (width < 1 || height < 1 || width > 4096 || height > 4096) return;

        if (stage_ == Stage::Desktop) {
            if (!startsWith(window, "Progman|")) return;
            desktopWidth_ = width;
            desktopHeight_ = height;
            bootMs_ = elapsed(start_, now);
            bootCpuMs_ = cpuElapsed(cpuStart_);
            bootTrace_.close(now);
            if (bootOnly_) {
                finish("boot-only");
                return;
            }
            stage_ = Stage::Settle;
            deadline_ = now + std::chrono::seconds(2);
            return;
        }

        if (!titleSeen_) {
            titleSeen_ = true;
            titleMs_ = elapsed(opened_, now);
        }
        if (homeLogoVisible(width, height)) {
            homeMs_ = elapsed(opened_, now);
            homeCpuMs_ = cpuElapsed(homeCpuStart_);
            homeWidth_ = width;
            homeHeight_ = height;
            stage_ = Stage::Location;
            deadline_ = now + std::chrono::milliseconds(2300);
        }
    }

private:
    using Clock = std::chrono::steady_clock;
    enum class Stage { Desktop, Settle, Home, Location, Typing, Navigate, Page, Done };

    static long long elapsed(Clock::time_point start, Clock::time_point end) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
    }

    static long long processCpuMs() {
        timespec ts{};
        if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return -1;
        return static_cast<long long>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
    }

    static long long cpuElapsed(long long start) {
        const auto end = processCpuMs();
        return start < 0 || end < start ? -1 : end - start;
    }

    bool parseResults(std::string_view result) {
        // The trailing underscore delimits the last value from browser chrome.
        int values[5]{};
        for (auto &value : values) {
            const auto separator = result.find('_');
            if (separator == result.npos) return false;
            const char *end = result.data() + separator;
            const auto parsed = std::from_chars(result.data(), end, value);
            if (parsed.ec != std::errc{} || parsed.ptr != end || value < 0) return false;
            result.remove_prefix(separator + 1);
        }
        jsMs_ = values[0];
        layoutMs_ = values[1];
        scrollMs_ = values[2];
        checksum_ = values[3];
        scrollY_ = values[4];
        return true;
    }

    static const char *engineName() {
        switch (X86::ProcessCpuBackend()) {
            case X86::CpuBackend::Unicorn: return "unicorn";
            case X86::CpuBackend::Fex: return "fex";
            case X86::CpuBackend::Native: return "native";
            case X86::CpuBackend::Arm64: return "arm64";
            case X86::CpuBackend::None: return "none";
        }
        return "unknown";
    }

    static bool startsWith(std::string_view text, std::string_view prefix) {
        return text.substr(0, prefix.size()) == prefix;
    }

    static bool endsWith(std::string_view text, std::string_view suffix) {
        return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
    }

    // Same BGRA grid and thresholds as SimulatorTrial.homeLogoVisible().
    // The title arrives before the initial document paint. The white page
    // surrounding the red/orange logo distinguishes it from splash or chrome.
    static bool homeLogoVisible(int width, int height) {
        const int pitch = width * 4;
        std::vector<uint8_t> pixels(size_t(pitch) * height);
        if (!neo98_copy_frame(pixels.data(), pitch, width, height)) return false;
        int logo = 0, white = 0;
        for (int y = 12; y < 52; ++y) {
            const uint8_t *line = pixels.data() + size_t(y * height / 64) * pitch;
            for (int x = 32; x < 64; ++x) {
                const auto *pixel = line + (x * width / 96) * 4;
                if (pixel[2] > 180 && pixel[1] < 190 && pixel[0] < 80) ++logo;
                if (pixel[2] > 240 && pixel[1] > 240 && pixel[0] > 240) ++white;
            }
        }
        return logo > 20 && white > 700;
    }

    void finish(const char *status) {
        stage_ = Stage::Done;
        bootTrace_.close(Clock::now());
        char trace[2048];
        bootTrace_.format(trace);
        // __android_log_print has a smaller formatting buffer than logd's
        // record size. Build the JSON here before writing one complete line.
        char record[3072];
        const auto stats = HostVulkan::Statistics();
        const int length = std::snprintf(record, sizeof(record),
            "{\"status\":\"%s\",\"engine\":\"%s\",\"shell_ms\":%lld,\"boot_ms\":%lld,"
            "\"title_ms\":%lld,\"home_ms\":%lld,\"desktop\":[%d,%d],\"home\":[%d,%d],"
            "\"page_ms\":%lld,\"js_ms\":%d,\"layout_ms\":%d,\"scroll_ms\":%d,"
            "\"checksum\":%d,\"scroll_y\":%d,\"boot_cpu_ms\":%lld,\"home_cpu_ms\":%lld,\"page_cpu_ms\":%lld,"
            "\"resident\":%llu,\"ram\":%llu,\"draws\":%llu,\"readbacks\":%llu,"
            "\"frames\":%u,\"copied\":%u,\"retries\":%u,\"path\":\"%s\",\"submit_us\":%lld,\"boot_trace\":%s}",
            status, engine_, shellMs_, bootMs_, titleMs_, homeMs_,
            desktopWidth_, desktopHeight_, homeWidth_, homeHeight_,
            pageMs_, jsMs_, layoutMs_, scrollMs_, checksum_, scrollY_, bootCpuMs_, homeCpuMs_, pageCpuMs_,
            stats.resident, stats.ram, stats.draws, stats.readbacks, frames_, copied_, retries_,
            trialPath == TrialSurface::Software ? "software" :
            trialPath == TrialSurface::Readback ? "readback" : "direct", submitUs_, trace);
        __android_log_write(ANDROID_LOG_INFO, "Neo98Trial",
            length > 0 && size_t(length) < sizeof(record) ? record : "{\"status\":\"trace-overflow\"}");
    }

    N98Session *const session_;
    const bool bootOnly_;
    const Clock::time_point start_;
    const char *const engine_;
    const long long cpuStart_;
    TabletBootTrace bootTrace_;
    Clock::time_point deadline_, opened_{}, navigated_{}, nextPageProbe_{};
    Stage stage_ = Stage::Desktop;
    bool shell_ = false, titleSeen_ = false;
    long long shellMs_ = 0, bootMs_ = 0, titleMs_ = 0, homeMs_ = 0;
    long long pageMs_ = 0, bootCpuMs_ = 0, homeCpuMs_ = 0, pageCpuMs_ = 0;
    long long homeCpuStart_ = 0, pageCpuStart_ = 0;
    int jsMs_ = 0, layoutMs_ = 0, scrollMs_ = 0, checksum_ = 0, scrollY_ = 0;
    int desktopWidth_ = 0, desktopHeight_ = 0, homeWidth_ = 0, homeHeight_ = 0;
    unsigned frames_ = 0, copied_ = 0, retries_ = 0;
    long long submitUs_ = 0;
};
