// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct N98Session N98Session;
enum {
    N98SessionPointer = 1, N98SessionTrackpad, N98SessionScroll,
    N98SessionHardware, N98SessionKey, N98SessionGameKey,
    N98SessionText, N98SessionLaunch, N98SessionResize, N98SessionArrow
};
enum {
    N98SessionFailed = -1, N98SessionStopped = 0,
    N98SessionRunning = 1, N98SessionReboot = 2
};
typedef struct {
    int status;
    int shell;        // First shell-ready transition only.
    int volume;       // -1 when unchanged.
    int muted;
    int present;      // Deliver one frame and call n98_session_frame_done once.
    int half_width;
} N98SessionStep;

// Create one session per boot. Optional monotonic time source in seconds,
// or NULL to use std::chrono::steady_clock.
typedef double (*N98SessionClock)(void);
N98Session *n98_session_create(N98SessionClock clock);
// Destroy only after the worker and any asynchronous frame delivery finish.
void n98_session_destroy(N98Session *session);

// Thread-safe producers. Text is copied before returning. For key events x
// is the virtual key or HID usage, flags the modifiers or down bit. Pointer
// and trackpad flags are button masks. Scroll passes vertical then horizontal.
void n98_session_send(N98Session *session, int kind, int32_t x, int32_t y,
                      uint32_t flags, const char *text);
// For non-NUL-terminated UTF-8 spans, including pastes with embedded NULs.
void n98_session_text(N98Session *session, const uint8_t *bytes, size_t length);
void n98_session_pause(N98Session *session, int paused);
void n98_session_release(N98Session *session);
void n98_session_frame_done(N98Session *session, int retry);

// All functions below belong to one OS thread. Boot failure and terminal
// steps close the runtime before returning. The optional hook is called
// immediately after a pump, before teardown (e.g. a benchmark observer).
int n98_session_start(N98Session *session, const char *drive, const char *program,
                      int width, int height);
N98SessionStep n98_session_step(N98Session *session, void (*after_pump)(void));
// Optional feedback from a successful synchronous present. Call on the worker
// after n98_session_frame_done(session, 0) and before the next step.
void n98_session_sync_presented(N98Session *session, double seconds);
// For a host-initiated stop between turns. Return any unsubmitted frame first.
void n98_session_stop(N98Session *session);
const char *n98_session_error(const N98Session *session);
// Wait after submitting any requested frame. Pending input interrupts sleep.
void n98_session_idle(N98Session *session);

#ifdef __cplusplus
}
#endif
