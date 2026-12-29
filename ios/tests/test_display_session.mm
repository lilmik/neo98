// SPDX-License-Identifier: GPL-2.0-or-later
// Optional on-disk integration check for a disposable Win98 SE installation.
// The harness deliberately reads the CPU copy only as an independent reference.
#import <Foundation/Foundation.h>
#include "Mobile.h"
#import <CoreVideo/CoreVideo.h>
#include "user.h"
#include "x86_app.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mach/mach.h>
#include <pthread.h>
#include <string>
#include <vector>
#include <unistd.h>

namespace {
using Clock = std::chrono::steady_clock;
std::string foreground() {
    char name[128] = {};
    User::GetClassName(User::GetForegroundWindow(), name, sizeof name);
    return name;
}
void waitFor(const char *name, double settle = 0.6, unsigned flips = 0) {
    const auto start = Clock::now();
    const unsigned firstFlip = neo98_paced_serial();
    double ready = -1;
    for (;;)
        @autoreleasepool {
            if (neo98_pump() != 1) {
                std::fprintf(stderr, "Failed to pump Windows: %s\n", neo98_error());
                std::exit(1);
            }
            double t = std::chrono::duration<double>(Clock::now() - start).count();
            const auto active = foreground();
            // Explorer can focus the taskbar after an exclusive window exits.
            const bool desktop = (active == "Progman" || active == "Shell_TrayWnd") &&
                                 !User::ExclusiveMode() && !User::ScreenModeActive() && neo98_shell_ready();
            if (name ? active == name : desktop) {
                if (ready < 0)
                    ready = t;
                if (t - ready >= settle && neo98_paced_serial() - firstFlip >= flips &&
                    !User::PresentationBusy() && neo98_frame_ready())
                    return;
            } else
                ready = -1;
            if (t > 35) {
                std::fprintf(stderr, "Timeout looking for %s, got %s\n", name ? name : "Explorer",
                             foreground().c_str());
                std::exit(2);
            }
            if (neo98_idle())
                usleep(2000);
        }
}

void compare(const char *label, bool cpu = false) {
    int w = 0, h = 0;
    neo98_extent(&w, &h);
    assert(w > 0 && h > 0);
    CVPixelBufferRef pb = nullptr;
    NSDictionary *spec =
        @{(id)kCVPixelBufferMetalCompatibilityKey : @YES,
          (id)kCVPixelBufferIOSurfacePropertiesKey : @{}};
    std::vector<uint32_t> backing;
    if (cpu) {
        // Without an IOSurface, the same Apple provider must lock, write and
        // unlock this target. Guard its padding even for GPU-resident frames.
        backing.resize(size_t(w + 8) * h, 0xbadca11u);
        assert(CVPixelBufferCreateWithBytes(nullptr, w, h, kCVPixelFormatType_32BGRA, backing.data(),
                                           (w + 8) * 4, nullptr, nullptr, nullptr, &pb) == kCVReturnSuccess);
    } else {
        assert(CVPixelBufferCreate(nullptr, w, h, kCVPixelFormatType_32BGRA, (__bridge CFDictionaryRef)spec,
                                   &pb) == kCVReturnSuccess);
    }
    // Ask for synchronous completion so both paths see the same machine state.
    int status = neo98_present(pb, nullptr, nullptr);
    std::printf("%s (%s) %dx%d output=%d", label, foreground().c_str(), w, h, status);
    assert(status == (cpu ? N98DisplayCopied : N98DisplayReady));
    std::vector<unsigned> ref(size_t(w) * h);
    assert(neo98_copy_frame(reinterpret_cast<unsigned char *>(ref.data()), w * 4, w, h) == 1);
    assert(CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly) == kCVReturnSuccess);
    const auto *base = static_cast<const unsigned *>(CVPixelBufferGetBaseAddress(pb));
    const size_t stride = CVPixelBufferGetBytesPerRow(pb) / 4;
    unsigned mismatches = 0, changed = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto color = base[y * stride + x];
            if (color != ref[y * w + x] && ++mismatches == 1)
                std::fprintf(stderr, " first diff at %d,%d: %08x vs %08x\n", x, y, color, ref[y * w + x]);
            changed += color != base[h / 2 * stride + w / 2];
        }
    if (cpu)
        for (int y = 0; y < h; ++y)
            for (int x = w; x < w + 8; ++x) assert(backing[y * (w + 8) + x] == 0xbadca11u);
    CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
    CVPixelBufferRelease(pb);
    std::printf(" differing=%u nonuniform=%u\n", mismatches, changed);
    assert(!mismatches && changed > 1000);
}

// Like WindowsWorker, use a new OS thread for each boot of the same drive.
// The desktop fixture writes a registry value and requests EWX_REBOOT the
// first time. On subsequent boots it reads the value and requests shutdown.
struct Boot { const char *drive; int index; };
void *runBoot(void *data) {
    const auto &boot = *static_cast<Boot *>(data);
    @autoreleasepool {
        const bool portrait = boot.index % 2;
        const int width = portrait ? 820 : 1180, height = portrait ? 615 : 820;
        const int nextWidth = portrait ? 1180 : 820, nextHeight = portrait ? 820 : 615;
        assert(neo98_start(boot.drive, nullptr, width, height));
        assert(neo98_enable_display());
        waitFor("Progman", 1.2);
        int w, h;
        neo98_extent(&w, &h);
        assert(w == width && h == height);
        compare("boot");
        // In exclusive mode a tablet rotation must not resize the game's
        // back buffer. Check a real T&L frame again after changing direction.
        const char *demoOption = std::getenv("NEO98_TEST_DEMO_CYCLES");
        const bool demo = demoOption && std::string(demoOption) == "1";
        if (demo) {
            neo98_open("C:\\N98TEST\\DEMO3D.EXE");
            // The game creates its window before compiling its first pipeline.
            // A timed delay alone may capture a blank frame on a busy host.
            waitFor("NEO98Demo3D", 0.6, 3);
            neo98_extent(&w, &h);
            assert(w == 640 && h == 480);
            compare("game");
        }
        neo98_resize_desktop(nextWidth, nextHeight);
        if (demo) {
            waitFor("NEO98Demo3D", 0.6, 3);
            neo98_extent(&w, &h);
            assert(w == 640 && h == 480);
            compare("game rotated");
            compare("game fallback", true);
            neo98_key(27, 0);
        }
        waitFor(nullptr);
        neo98_extent(&w, &h);
        assert(w == nextWidth && h == nextHeight);
        compare("rotated");
        if (boot.index % 3 == 0) {
            neo98_open("C:\\WINDOWS\\COMMAND.COM");
            waitFor("tty", 1);
            neo98_text("exit\r");
            waitFor(nullptr);
        } else {
            neo98_open("C:\\WINDOWS\\CALC.EXE");
            waitFor("SciCalc");
        }
        neo98_open("C:\\REBOOT.EXE");
        auto deadline = Clock::now() + std::chrono::seconds(20);
        for (;;) @autoreleasepool {
            int result = neo98_pump();
            if (!result) break;
            assert(result == 1 && Clock::now() < deadline);
            if (neo98_idle()) usleep(2000);
        }
        const int restart = neo98_finish();
        assert(restart == (boot.index == 0));
        assert(!X86::Application::LiveChildren());
        assert(!X86::Application::LiveKernelObjects());
        assert(!User::LiveWindows() && !Gdi::LiveObjects());
        std::printf("boot %d finished, restart=%d\n", boot.index + 1, restart);
    }
    return nullptr;
}
void cycle(const char *drive, int count) {
    pthread_attr_t attr;
    assert(!pthread_attr_init(&attr));
    assert(!pthread_attr_setstacksize(&attr, 16 * 1024 * 1024));
    for (int i = 0; i < count; ++i) {
        Boot boot{drive, i};
        pthread_t thread;
        assert(!pthread_create(&thread, &attr, runBoot, &boot));
        assert(!pthread_join(thread, nullptr));
        // Sample after the worker and its autorelease pool are gone. Log
        // actual process footprint rather than the reserved guest address
        // range. Metering stays in the macOS harness, outside the app.
        task_vm_info_data_t vm{};
        mach_msg_type_number_t words = TASK_VM_INFO_COUNT;
        if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&vm), &words) == KERN_SUCCESS)
            std::printf("boot %d post-shutdown footprint=%.2f MiB\n", i + 1, vm.phys_footprint / 1048576.0);
    }
    pthread_attr_destroy(&attr);
}
} // namespace
int main(int argc, char **argv) {
    @autoreleasepool {
        setvbuf(stdout, nullptr, _IONBF, 0);
        if (argc == 5 && std::string(argv[1]) == "--disposable-copy" && std::string(argv[3]) == "--cycles") {
            const int count = std::atoi(argv[4]);
            assert(count >= 2);
            cycle(argv[2], count);
            return 0;
        }
        if (argc != 3 || std::string(argv[1]) != "--disposable-copy" ||
            !neo98_start(argv[2], nullptr, 1180, 820)) {
            std::fprintf(stderr, "Need a disposable Windows installation. %s\n", neo98_error());
            return 1;
        }
        assert(neo98_enable_display());
        waitFor(nullptr, 1.5);
        Gdi::POINT initial{};
        User::CursorPosition(&initial);
        assert(User::PointerVisible() && User::PointerComposited());
        assert(initial.x == 590 && initial.y == 410 && !User::PhysicalMouseButtons());
        compare("desktop");
        compare("desktop fallback", true);
        neo98_trackpad(100, 80, 0);
        waitFor(nullptr, .15);
        compare("pointer");
        neo98_open("C:\\WINDOWS\\CALC.EXE");
        waitFor("SciCalc");
        compare("calculator");
        neo98_open("C:\\WINDOWS\\NOTEPAD.EXE");
        waitFor("Notepad");
        neo98_text("Neo98");
        waitFor("Notepad");
        compare("notepad");
        neo98_open("C:\\Program Files\\Accessories\\MSPAINT.EXE");
        waitFor("MSPaintApp");
        compare("paint");
        neo98_open("C:\\Program Files\\Accessories\\WORDPAD.EXE");
        waitFor("WordPadClass");
        neo98_text("Win98");
        waitFor("WordPadClass");
        compare("wordpad");
        neo98_open("C:\\WINDOWS\\COMMAND.COM");
        waitFor("tty", 1.3);
        neo98_text("ver\r");
        waitFor("tty", 1);
        compare("DOS");
        std::puts("Win98 session: all Metal frames matched the CPU reference");
        return 0;
    }
}
