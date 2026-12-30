// SPDX-License-Identifier: GPL-2.0-or-later
#include "../Host.h"
#include "../Runtime.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <unistd.h>

namespace fs = std::filesystem;
using std::string_view;

// Verify the UI boundary without booting a guest. Session tests exercise
// the consumer on the Windows thread independently.
struct N98Session {
    int kind = 0;
    int32_t x = 0, y = 0;
    uint32_t flags = 0;
};
void n98_session_send(N98Session *s, int kind, int32_t x, int32_t y, uint32_t flags, const char *) {
    *s = {kind, x, y, flags};
}
static int w, h, available;
int neo98_frame_ready() { return available; }
void neo98_extent(int *width, int *height) { assert(available); *width = w; *height = h; }

int main() {
    char root[] = "neo98-test-drive-XXXXXX";
    assert(mkdtemp(root));
    const fs::path drive(root);
    fs::create_directory(drive / "WINDOWS");
    std::ofstream(drive / "WINDOWS/CALC.EXE") << "calc";

    auto *host = n98_host_create();
    auto boot = [&](const char *id, int width, int height, const char *program = "") {
        return n98_host_start(host, id, root, width, height, program);
    };
    N98Session queue;
    auto send = [&](const char *name, std::initializer_list<intptr_t> args,
                    bool capture = false, bool lock = false) {
        return n98_host_input(host, &queue, name, args.begin(), args.size(), capture, lock);
    };
    assert(!send("key", {13, 0}));
    assert(boot("A", 639, 480) == N98BootInvalid);
    assert(boot("A", 640, 4097) == N98BootInvalid);
    assert(boot("A", 800, 600, "elemarts") == N98BootMissingProgram);
    assert(!*n98_host_active(host));
    assert(boot("A", 1180, 820) == N98BootNew);
    auto first = n98_host_state(host).generation;
    assert(string_view(n98_host_boot_path(host)) == R"(C:\WINDOWS\EXPLORER.EXE)");
    assert(n98_host_add_program(host, "calc", "WINDOWS/CALC.EXE"));
    for (auto path : {"/WINDOWS/CALC.EXE", "C:/WINDOWS/CALC.EXE", R"(WINDOWS\CALC.EXE)",
                      "WINDOWS/../WINDOWS/CALC.EXE", "WINDOWS/MISSING.EXE"})
        assert(!n98_host_add_program(host, "bad", path));
    assert(!n98_host_add_program(host, "elemarts", "WINDOWS/CALC.EXE"));
    assert(n98_host_program_count(host) == 1 && !n98_host_program_id(host, 1));
    assert(string_view(n98_host_program_id(host, 0)) == "calc");
    assert(string_view(n98_host_program_path(host, "calc")) == R"(C:\WINDOWS\CALC.EXE)");
    assert(!n98_host_interactive(host));
    n98_host_ready(host);
    assert(n98_host_interactive(host));
    n98_host_foreground(host, false);
    n98_host_pause(host, true);
    n98_host_foreground(host, true);
    assert(n98_host_suspended(host) && !n98_host_interactive(host));
    assert(boot("B", 800, 600) == N98BootInvalid);
    assert(boot("A", 820, 615) == N98BootResume);
    assert(n98_host_state(host).generation == first && n98_host_interactive(host));
    assert(send("hardware", {4, 1}) && queue.kind == N98SessionHardware && queue.flags == 1);
    assert(!send("hardware", {4, 1}, true));
    assert(send("arrow", {39, 1}, true, true) && queue.kind == N98SessionArrow && queue.flags == 1);
    assert(send("arrow", {39, 0}) && queue.flags == 0);
    assert(!send("arrow", {36, 1}) && !send("arrow", {41, 0}) && !send("arrow", {39, 2}));
    assert(!send("hardware", {256, 0}) && !send("hardware", {4, 2}));
    assert(!send("scroll", {120, 0}, false, true));
    assert(send("touchScroll", {-40, 0}, true, true));
    assert(queue.kind == N98SessionScroll && queue.x == -40 && queue.y == 0);
    assert(!send("touchScroll", {-40, 0, 1}));
    assert(send("scroll", {-120, 120}) && queue.x == -120 && queue.y == 120);
    assert(!send("pointer", {0, 0}) && !send("pointer", {0, 0, 8}));
    assert(send("pointer", {INTPTR_MAX, INTPTR_MIN, 7}));
    assert(queue.x == INT32_MAX && queue.y == INT32_MIN && queue.flags == 7);
    assert(!send("trackpad", {1, 2, 8}) && send("trackpad", {1, 2, 3}));
    assert(send("trackpad", {-1, 2, 4}));
    assert(queue.kind == N98SessionTrackpad && queue.x == -1 && queue.y == 2 && queue.flags == 4);
    assert(send("trackpad", {1, 2, 7}) && queue.flags == 7);
    assert(send("trackpad", {0, 0, 0}) && queue.flags == 0);
    assert(!send("resize", {640, 479}) && send("resize", {820, 615}));
    assert(queue.kind == N98SessionResize);
    assert(send("key", {13, 16}) && queue.kind == N98SessionKey && !queue.flags);
    assert(send("key", {27, N98TouchDown}) && queue.flags == N98TouchDown);
    assert(send("key", {27, N98TouchUp}) && queue.flags == N98TouchUp);
    assert(send("key", {17, N98TouchDown}) && queue.flags == N98TouchDown);
    assert(!send("key", {0, 0}) && !send("key", {256, 0}) && !send("unknown", {1, 1}));
    assert(n98_host_frame(host, 820, 615, false, nullptr));
    assert(!n98_host_frame(host, 820, 615, false, nullptr));
    assert(n98_host_frame(host, 820, 615, true, "tty"));
    assert(n98_host_frame(host, 640, 480, true, "tty"));
    assert(!n98_host_frame(host, 640, 480, true, "tty"));
    assert(n98_host_frame(host, 640, 480, false, "tty"));
    assert(string_view(n98_host_description(host)) == "tty");
    n98_host_stop(host);
    assert(n98_host_state(host).generation != first && !n98_host_interactive(host));
    assert(!n98_host_frame(host, 640, 480, false, "late"));
    assert(boot("B", 800, 600) == N98BootInvalid);
    fs::create_directory(drive / "Elemarts");
    for (auto file : {"FT.exe", "game00.dat", "game01.dat", "Arts.dat"}) {
        assert(!n98_has_elemental_arts(root));
        std::ofstream(drive / "Elemarts" / file) << file;
    }
    assert(boot("A", 640, 480, "elemarts") == N98BootNew);
    assert(!n98_host_program_count(host) && !n98_host_description(host));
    assert(string_view(n98_host_boot_path(host)) == R"(C:\Elemarts\FT.exe)");
    assert(send("key", {37, 0}) && queue.kind == N98SessionGameKey);
    assert(send("key", {37, 1}) && queue.kind == N98SessionKey && queue.flags == 1);
    n98_host_destroy(host);

    // D is a machine-local sibling. It can supply games, never implicitly
    // replace an application under WINDOWS, and never follow a drive link.
    const auto c = drive / "C", d = drive / "D";
    fs::create_directories(c / "Elemarts");
    fs::create_directory_symlink(drive, d);
    assert(!n98_has_elemental_arts(c.c_str()));
    fs::remove(d);
    fs::create_directories(d / "EKD");
    fs::create_directories(d / "WINDOWS");
    std::ofstream(d / "WINDOWS/CALC.EXE") << "calc";
    std::ofstream(d / "EKD/REKO3.COM") << "dos";
    fs::rename(drive / "Elemarts", d / "Elemarts");
    assert(n98_has_elemental_arts(c.c_str()));
    host = n98_host_create();
    assert(n98_host_start(host, "B", c.c_str(), 820, 615, "elemarts") == N98BootNew);
    assert(string_view(n98_host_boot_path(host)) == R"(D:\Elemarts\FT.exe)");
    assert(n98_host_add_program(host, "elemarts", "Elemarts/FT.exe"));
    assert(string_view(n98_host_program_path(host, "elemarts")) == n98_host_boot_path(host));
    assert(n98_host_add_program(host, "ekd", "D:/EKD/REKO3.COM"));
    assert(string_view(n98_host_program_path(host, "ekd")) == R"(D:\EKD\REKO3.COM)");
    for (auto path : {"WINDOWS/CALC.EXE", "D:/", "D://EKD/REKO3.COM", "D:/../D/EKD/REKO3.COM"})
        assert(!n98_host_add_program(host, "bad", path));
    n98_host_destroy(host);
    fs::remove_all(drive);

    int width, height;
    assert(!n98_frame_extent(&width, &height));
    available = 1; w = 640; h = 0;
    assert(!n98_frame_extent(&width, &height));
    h = 480;
    assert(n98_frame_extent(&width, &height) && width == 640 && height == 480);
    w = 4097;
    assert(!n98_frame_extent(&width, &height));
    puts("Host boot, program catalog, input routing, frame metadata and lifecycle passed");
}
