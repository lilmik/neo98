// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// A full-screen close request is advisory. Only finish a broken quit
// loop after the targeted thread destroyed its window, consumed WM_QUIT,
// and kept polling an empty queue. A modal dialog or a veto cancels it.
namespace Win98Close {
struct Watch {
    unsigned pid = 0, tid = 0, window = 0, since = 0, quitCode = 0, polls = 0;
    bool quit = false;
    static constexpr unsigned graceMs = 500, timeoutMs = 5000, minimumPolls = 128;

    void request(unsigned process, unsigned thread, unsigned hwnd, unsigned now) {
        *this = {process, thread, hwnd, now};
    }
    bool targets(unsigned process, unsigned thread) const {
        return pid && pid == process && tid == thread;
    }
    bool checkWindows(unsigned now, bool consumedQuit) const {
        return consumedQuit || (quit && polls + 1 >= minimumPolls && now - since >= graceMs);
    }
    // Alt or F4 can still be queued for the now destroyed window when
    // the application reads WM_QUIT. Deliver those keys as usual without
    // treating them as a sign of life or as empty polls.
    bool trailingKey(unsigned hwnd, unsigned message, bool gone) const {
        return gone && window && hwnd == window && message >= 0x100 && message <= 0x109;
    }
    // Input services may post a final registered message to their hidden
    // dispatcher after WM_QUIT. It must be delivered and cannot count as
    // idle. Start the idle check over without extending its timeout.
    bool dispatchedAfterQuit(unsigned message, bool gone, bool hiddenDispatcher) {
        if (!quit || !gone || !hiddenDispatcher || message < 0xc000 || message > 0xffff) return false;
        polls = 0;
        return true;
    }
    // All times are guest milliseconds. Unsigned subtraction handles wrap.
    bool observe(unsigned now, bool consumedQuit, unsigned code, bool idlePoll,
                 bool windowGone, bool hasVisibleWindow) {
        if (!pid) return false;
        const unsigned elapsed = now - since;
        if (elapsed > timeoutMs) {
            *this = {};
        } else if (consumedQuit && !quit) {
            if (!windowGone || hasVisibleWindow) { *this = {}; return false; }
            quit = true;
            quitCode = code;
            since = now;
        } else if (quit) {
            if (!idlePoll || !windowGone || hasVisibleWindow) { *this = {}; return false; }
            if (++polls >= minimumPolls && elapsed >= graceMs) return true;
        }
        return false;
    }
};
}
