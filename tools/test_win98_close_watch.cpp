// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/win98_close_watch.h"
#include <cassert>
#include <cstdio>

int main()
{
    using Win98Close::Watch;
    Watch watch{};
    auto close = [&](unsigned t) {
        watch.request(17, 23, 41, t);
        assert(watch.targets(17, 23));
        assert(!watch.targets(17, 24) && !watch.targets(18, 23));
    };
    auto poll = [&](unsigned now) {
        return watch.observe(now, false, 0, true, true, false);
    };
    auto consumeQuit = [&](unsigned t) {
        assert(watch.checkWindows(t, true));
        assert(!watch.observe(t, true, 77, false, true, false));
        assert(watch.quit && watch.quitCode == 77);
    };

    assert(!poll(1000));
    close(0);
    // Merely ignoring WM_CLOSE or hiding the window must not end the task.
    for (unsigned i = 0; i <= Watch::timeoutMs; ++i) assert(!poll(i));
    assert(!poll(Watch::timeoutMs + 1) && !watch.pid);
    close(0);
    assert(!watch.observe(60, true, 0, false, false, false) && !watch.pid);
    close(0);
    assert(!watch.observe(60, true, 0, false, true, true) && !watch.pid);
    close(0);
    consumeQuit(20);
    assert(watch.trailingKey(41, 0x104, true));
    assert(!watch.trailingKey(42, 0x104, true));
    assert(!watch.trailingKey(41, 0x104, false));
    assert(!watch.trailingKey(41, 0x10, true));
    assert(!poll(24) && watch.polls == 1);
    assert(!watch.dispatchedAfterQuit(0xc020, true, false));
    assert(!watch.dispatchedAfterQuit(0x0113, true, true));
    assert(!watch.dispatchedAfterQuit(0xc020, false, true));
    assert(watch.dispatchedAfterQuit(0xc020, true, true));
    assert(!watch.polls && watch.quit && watch.since == 20);
    // A filtered or blocking wait, or a real message, cancels recovery.
    assert(!watch.observe(26, false, 0, false, true, false) && !watch.pid);
    close(0);
    consumeQuit(27);
    for (unsigned i = 1; i < Watch::minimumPolls; ++i) assert(!poll(800));
    assert(watch.checkWindows(800, false));
    assert(!watch.observe(800, false, 0, true, true, true) && !watch.pid);
    // Ignore the request if a second close replaced it. Preserve wrap-around.
    close(1000);
    consumeQuit(1110);
    const unsigned start = ~0u - 250;
    close(start - 15);
    assert(!watch.quit && !watch.quitCode && !watch.polls);
    consumeQuit(start);
    for (unsigned i = 0; i < Watch::minimumPolls; ++i) assert(!poll(start + 499));
    assert(!watch.checkWindows(start + 499, false));
    assert(watch.checkWindows(start + 500, false));
    assert(poll(start + 500) && watch.quitCode == 77);
    std::puts("Full-screen close watch passed");
}
