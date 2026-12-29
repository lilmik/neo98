// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One zero-initialized state per foreground view, used on the UI thread.
// Relative motion enters with positive Y up. The output uses Windows screen
// coordinates and signed wheel units (one notch = 120).
typedef struct {
    uint32_t buttons;
    float x, y, scrollX, scrollY;
} N98RelativeMouse;
typedef struct { int32_t x, y; } N98Delta;
bool n98_mouse_can_lock(float dx, float dy, bool dragging);
bool n98_mouse_button(N98RelativeMouse *mouse, unsigned bit, bool down);
N98Delta n98_mouse_move(N98RelativeMouse *mouse, float dx, float dy);
N98Delta n98_mouse_wheel(N98RelativeMouse *mouse, float dx, float dy);

typedef struct {
    N98RelativeMouse mouse;
    uint32_t startKey;
    uint8_t held[32];
    bool capturing, locked;
} N98HostInput;

// On a capture change the caller releases pending physical input and
// refreshes the native mouse. A focus loss also cancels pending shortcuts.
bool n98_input_capture(N98HostInput *input, bool enable, bool foreground, bool running);
void n98_input_lose_focus(N98HostInput *input);
typedef enum { N98LockUnchanged, N98LockChanged, N98LockReleaseButtons } N98LockChange;
N98LockChange n98_input_lock(N98HostInput *input, bool available, bool requested, bool granted);

// USB HID keyboard page 0x07. Supply one whole host event, including
// stationary modifiers. Unknown keys have usage 0. Only entries marked
// forward are sent to the guest worker, in their original order.
enum { N98ModShift = 1, N98ModCtrl = 2, N98ModAlt = 4, N98ModSystem = 8 };
typedef enum { N98KeyStationary, N98KeyDown, N98KeyUp, N98KeyChanged } N98KeyPhase;
typedef struct {
    uint32_t usage, modifiers;
    N98KeyPhase phase;
    bool forward;
} N98HostKey;
typedef enum { N98KeysHost, N98KeysConsumed, N98KeysStart, N98KeysReleaseCapture } N98KeyRoute;
N98KeyRoute n98_input_keys(N98HostInput *input, N98HostKey *keys, size_t count, bool alternateStart);

#ifdef __cplusplus
}
#endif
