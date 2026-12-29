// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Call on the Windows thread after boot. A zero return leaves synchronized
// CPU presentation available on the same native target.
int neo98_enable_display(void);

enum {
    N98DisplayRetry = -1,  // target unavailable, keep the last complete picture
    N98DisplayUnchanged = 0,
    N98DisplayReady = 1,   // native, synchronous
    N98DisplaySubmitted = 2,
    N98DisplayCopied = 3   // synchronized CPU fallback
};
typedef void (*Neo98FrameCompletion)(void *context, int success);

// target belongs to the platform that supplied the display backend. Only
// Submitted transfers the callback, exactly once, possibly before return.
// Keep target and context alive until then. With a null completion the
// provider must finish all access before returning.
int neo98_present(void *target, void *context, Neo98FrameCompletion completion);

#ifdef __cplusplus
}
#endif
