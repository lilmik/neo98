// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../mobile/core/Runtime.h"
#include "../../mobile/core/Display.h"
#include <TargetConditionals.h>
#ifdef __cplusplus
extern "C" {
#endif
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
