// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone deadline-policy tests, with a deterministic guest clock.
#include <cassert>
#include <cstdio>
#include <initializer_list>

namespace User {
static bool tracking;
bool FrameTrackActive() { return tracking; }
}
namespace X86 {
struct Application {
    struct Thread {
        bool fiber = true, done = false, suspended = false;
        unsigned block = 1;
        unsigned long long deadline = 0;
    } threads[2];
    struct Timer {
        bool used = false, pending = false;
        unsigned long long deadline = 0;
    } timers[2];
    struct Event {
        unsigned references = 0;
        bool timer = false, active = false, absolute = false;
        unsigned long long due = 0;
        const Application *timer_owner = nullptr;
    };
    static Event events[4];
    static inline unsigned long long now = 100000;
    static inline unsigned scan_time = 0;
    static inline bool network = false, journal = false;
    bool runnable = false, dos_vm = false, timers_armed = false;
    unsigned hold_starter_thread = 0;
    unsigned long long hold_starter_until = 0, timers_next_due = 0;
    bool signal_parent = false;
    Application *parent = nullptr;
    static unsigned long long Now() { return now; }
    static bool HasNetworkSockets() { return network; }
    static bool JournalAny() { return journal; }
    unsigned ThreadSlotLimit() const { return 2; }
    void TickWaitableTimers() {
        if (signal_parent) parent->runnable = true;
    }
    bool SystemRunnable();
    unsigned IdleWaitMicroseconds(unsigned limit);
};
Application::Event Application::events[4];
struct ChildProcess {
    bool used = false, done = false;
    Application *app = nullptr;
} children[3];
bool Application::SystemRunnable() {
    now += scan_time;
    if (runnable) return true;
    for (const auto &child : children)
        if (child.used && !child.done && child.app && child.app->runnable) return true;
    return false;
}
#include "x86_idle_wait.inc"
}

using X86::Application;
using X86::children;
int main() {
    Application root, child, dead;
    children[0] = {true, false, &child};
    children[1] = {true, true, &dead};
    children[2] = {false, false, &root};
    constexpr auto start = 100000ull;
    const auto check = [&](unsigned expected, unsigned limit = 24000) {
        Application::now = start;
        assert(root.IdleWaitMicroseconds(limit) == expected);
    };
    check(24000);
    check(6000, 6000);
    check(0, 0);
    dead.threads[0].deadline = start + 1;
    check(24000);

    // Sleep, frame pacing and vertical blank across all processes.
    root.threads[0] = {true, false, false, 3, start + 16000};
    child.threads[0] = {true, false, false, 3, start + 3000};
    check(3000);
    check(3000, 6000);
    child.threads[0].suspended = true;
    check(16000);
    root.threads[0] = {};
    child.threads[0] = {};

    // A message timer and a relative kernel timer can be earlier than an
    // active poll or an unrelated process's external wait.
    root.threads[0].block = 9;
    child.timers[0] = {true, false, start + 4000};
    check(4000);
    check(4000, 6000);
    root.threads[0] = {};
    check(4000);
    child.timers[0].pending = true;
    check(24000);
    child.timers[0] = {};
    child.timers_armed = true;
    child.timers_next_due = start + 2000;
    check(2000);
    check(2000, 6000);
    child.timers_next_due = 0;
    Application::events[0] = {1, true, true, true, 0, &child};
    check(6000); // Absolute timer: different clock, short poll.
    Application::events[1] = {1, true, true, false, start + 1000, &child};
    check(1000); // Relative timer is still earlier than the short poll.
    check(1000, 6000);
    Application::events[1] = {};
    child.timers_armed = false;

    for (const unsigned block : {2u, 7u, 12u, 14u, 16u}) {
        child.threads[0] = {true, false, false, block, start + 500};
        check(500);
        check(500, 6000);
        child.threads[0].deadline = start + 10000;
        check(block == 2 || block == 7 ? 10000 : 6000);
    }
    child.threads[0] = {};
    child.threads[0].block = 10;
    check(6000);
    child.threads[0] = {};
    root.hold_starter_thread = 1;
    root.hold_starter_until = start + 100;
    check(100);
    root.hold_starter_thread = 0;
    Application::network = true;
    check(6000);
    Application::network = false;
    User::tracking = true;
    check(6000);
    User::tracking = false;
    Application::journal = true;
    check(6000);
    Application::journal = false;

    // Runnable threads always take priority over sleeping. An overdue timer
    // without a runnable owner stays on the short poll without a busy loop.
    child.runnable = true;
    check(0);
    child.runnable = false;
    root.runnable = true;
    check(0);
    root.runnable = false;
    child.timers_armed = true;
    child.signal_parent = true;
    child.parent = &root;
    check(0);
    root.runnable = false;
    child.signal_parent = false;
    child.timers_armed = false;
    child.timers[0] = {true, false, start - 1};
    check(6000);
    child.timers[0] = {};
    root.threads[0] = {true, false, false, 3, start + 3000};
    Application::scan_time = 1000;
    check(2000);
    Application::scan_time = 3000;
    check(0);
    std::puts("Idle wake deadlines passed");
}
