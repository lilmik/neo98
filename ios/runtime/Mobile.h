// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../mobile/core/Runtime.h"
#include <CoreVideo/CVPixelBuffer.h>
#include <TargetConditionals.h>
#ifdef __cplusplus
extern "C" {
#endif
int neo98_enable_metal_display(void);
// -1 requests the CPU fallback, 0 reuses the previous picture, 1 is ready.
// For 2 only, completion(context, success) runs on Metal's completion queue.
typedef void (*Neo98FrameCompletion)(void *context, int success);
int neo98_present_metal(CVPixelBufferRef target, void *context, Neo98FrameCompletion completion);
#if TARGET_OS_SIMULATOR || defined(NEO98_DEVICE_TESTING)
// Read-only probe of the foreground guest window for the UI test runner.
const char *neo98_test_window(void);
int neo98_test_audio(void);
void neo98_mark_begin(const char *log_path, int custom);
void neo98_mark_tick(void);
int neo98_mark_active(void);
#endif
#ifdef NEO98_DEVICE_TESTING
int neo98_metal_check(const char *name, const char *log_path);
void neo98_profile_begin(const char *path);
#endif
#ifdef __cplusplus
}
#endif
