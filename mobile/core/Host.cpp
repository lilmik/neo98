// SPDX-License-Identifier: GPL-2.0-or-later
#include "Host.h"
#include "DrivePaths.h"
#include "ElementalShortcut.h"
#include "Runtime.h"
#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct N98Host {
    N98HostState state{};
    std::string mounted, drive, data, startup, description;
    char gameDrive = 0;
    bool hasSetupLink = false;
    bool hasDescription = false;
    std::vector<std::pair<std::string, std::string>> programs;

    N98Host() { state.foreground = true; }
};

static bool desktopSize(intptr_t w, intptr_t h) {
    return w >= 640 && w <= 4096 && h >= 480 && h <= 4096;
}

static bool present(const char *drive, const char *relative) {
    std::error_code error;
    return std::filesystem::exists(std::filesystem::path(drive) / relative, error);
}

static bool completeGame(const char *drive) {
    if (!drive || !*drive) return 0;
    for (auto file : {"Elemarts/FT.exe", "Elemarts/game00.dat", "Elemarts/game01.dat", "Elemarts/Arts.dat"})
        if (!present(drive, file)) return 0;
    return 1;
}

static char gameDrive(const char *system, const std::string &data) {
    return completeGame(data.c_str()) ? 'D' : completeGame(system) ? 'C' : 0;
}

int n98_has_elemental_arts(const char *drive) {
    return gameDrive(drive, N98Drives::Data(drive)) != 0;
}

N98Host *n98_host_create() { return new N98Host; }
void n98_host_destroy(N98Host *h) { delete h; }
N98HostState n98_host_state(const N98Host *h) { return h->state; }
bool n98_host_interactive(const N98Host *h) {
    return h->state.running && h->state.ready && !n98_host_suspended(h);
}
bool n98_host_suspended(const N98Host *h) { return h->state.paused || !h->state.foreground; }
void n98_host_foreground(N98Host *h, bool value) { h->state.foreground = value; }
void n98_host_pause(N98Host *h, bool value) { h->state.paused = value; }
void n98_host_ready(N98Host *h) { h->state.ready = h->state.running; }

void n98_host_stop(N98Host *h) {
    ++h->state.generation; // Ignore delayed texture completions from this worker.
    h->state.running = h->state.ready = h->state.paused = false;
}

N98BootAction n98_host_start(N98Host *h, const char *id, const char *drive,
                             intptr_t width, intptr_t height, const char *startup) {
    if (!id || !*id || !drive || !*drive || !startup || !desktopSize(width, height) ||
        (!h->mounted.empty() && (h->mounted != id || h->drive != drive))) return N98BootInvalid;
    if (h->state.running) {
        h->state.paused = false;
        return N98BootResume;
    }
    auto data = N98Drives::Data(drive);
    const char game = gameDrive(drive, data);
    if (*startup && !(std::string_view(startup) == "elemarts" && game)) return N98BootMissingProgram;
    h->mounted = id;
    h->drive = drive;
    h->startup = startup;
    h->data = std::move(data);
    h->gameDrive = game;
#ifndef NEO98_ANDROID_TRIAL
    // Before Explorer indexes the desktop. Trial builds must never modify the seed.
    h->hasSetupLink = game && N98Drives::EnsureElementalShortcut(drive);
#endif
    h->programs.clear();
    h->description.clear();
    h->hasDescription = false;
    h->state = {h->state.generation + 1, h->state.foreground, true, false, false, 0, 0, false};
    return N98BootNew;
}

const char *n98_host_active(const N98Host *h) { return h->mounted.c_str(); }
const char *n98_host_startup(const N98Host *h) { return h->startup.c_str(); }
const char *n98_host_boot_path(const N98Host *h) {
    if (h->startup != "elemarts") return R"(C:\WINDOWS\EXPLORER.EXE)";
    return h->gameDrive == 'D' ? R"(D:\Elemarts\FT.exe)" : R"(C:\Elemarts\FT.exe)";
}

bool n98_host_add_program(N98Host *h, const char *id, const char *relative) {
    if (!h->state.running || !id || !*id || !relative || !*relative ||
        n98_host_program_path(h, id)) return false;
    std::string_view path(relative);
    bool data = path.substr(0, 3) == "D:/";
    if (data) path.remove_prefix(3);
    if (std::string_view(id) == "elemarts") {
        if (!h->gameDrive || path != "Elemarts/FT.exe") return false;
        data = h->gameDrive == 'D'; // Older imports can still contain the game on C.
    } else if (std::string_view(id) == "elemartsSetup") {
        if (!h->hasSetupLink || data || path != "WINDOWS/Desktop/游戏/魔法少年设置.lnk") return false;
    }
    if (path.empty() || (data && h->data.empty())) return false;
    if (path.front() == '/' || path.find_first_of("\\:") != path.npos) return false;
    for (const auto &part : std::filesystem::path(relative))
        if (part == "..") return false;
    if (!present((data ? h->data : h->drive).c_str(), path.data())) return false;
    std::string guest = data ? "D:\\" : "C:\\";
    guest += path;
    std::replace(guest.begin(), guest.end(), '/', '\\');
    h->programs.emplace_back(id, std::move(guest));
    return true;
}
size_t n98_host_program_count(const N98Host *h) { return h->programs.size(); }
const char *n98_host_program_id(const N98Host *h, size_t i) {
    return i < h->programs.size() ? h->programs[i].first.c_str() : nullptr;
}
const char *n98_host_program_path(const N98Host *h, const char *id) {
    if (id)
        for (const auto &entry : h->programs)
            if (entry.first == id) return entry.second.c_str();
    return nullptr;
}

static int32_t clamp32(intptr_t v) {
    return static_cast<int32_t>(std::clamp<intptr_t>(v, INT32_MIN, INT32_MAX));
}

bool n98_host_input(const N98Host *h, N98Session *session, const char *method,
                    const intptr_t *v, size_t count, bool captured, bool locked) {
    if (!h->state.running || !session || !method || !v || count < 2) return false;
    const std::string_view action(method);
    const auto x = v[0], y = v[1];
    int kind;
    uint32_t flags = 0;
    if (action == "pointer" || action == "trackpad") {
        const bool absolute = action == "pointer";
        if (count != 3 || v[2] < 0 || v[2] > 7) return false;
        kind = absolute ? N98SessionPointer : N98SessionTrackpad;
        flags = uint32_t(v[2]);
    } else if (count != 2) {
        return false;
    } else if (action == "resize") {
        if (!desktopSize(x, y)) return false;
        kind = N98SessionResize;
    } else if (action == "hardware") {
        if (captured || x < 4 || x > 255 || y < 0 || y > 1) return false;
        kind = N98SessionHardware;
        flags = uint32_t(y);
    } else if (action == "arrow") {
        // The touch keyboard remains usable while the host owns external HID.
        if (x < 37 || x > 40 || y < 0 || y > 1) return false;
        kind = N98SessionArrow;
        flags = uint32_t(y);
    } else if (action == "scroll" || action == "touchScroll") {
        // Native pointer lock forwards physical wheels only.
        if (locked && action == "scroll") return false;
        kind = N98SessionScroll;
    } else if (action == "key") {
        if (x < 1 || x > 255) return false;
        const bool direct = h->startup == "elemarts" && y == 0 &&
                            (x == 13 || x == 27 || (x >= 37 && x <= 40));
        kind = direct ? N98SessionGameKey : N98SessionKey;
        flags = uint32_t(y & 15);
        if (y == N98TouchDown || y == N98TouchUp) flags = uint32_t(y);
    } else return false;
    n98_session_send(session, kind, clamp32(x), clamp32(y), flags, nullptr);
    return true;
}

bool n98_host_frame(N98Host *h, int width, int height, bool half, const char *description) {
    auto &s = h->state;
    if (!s.running || (s.width == width && s.height == height && s.half_width == half &&
        h->hasDescription == (description != nullptr) && (!description || h->description == description)))
        return false;
    s.width = width;
    s.height = height;
    s.half_width = half;
    h->hasDescription = description != nullptr;
    h->description = description ? description : "";
    return true;
}

const char *n98_host_description(const N98Host *h) {
    return h->hasDescription ? h->description.c_str() : nullptr;
}

bool n98_frame_extent(int *width, int *height) {
    if (!neo98_frame_ready()) return false;
    neo98_extent(width, height);
    return *width > 0 && *width <= 4096 && *height > 0 && *height <= 4096;
}
