// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../mobile/core/Runtime.h"
#include "../../mobile/core/Display.h"
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#ifdef __cplusplus
extern "C" {
#endif
#if TARGET_OS_SIMULATOR || defined(NEO98_DEVICE_TESTING) || defined(NEO98_ANDROID_TRIAL)
// Read-only probe of the foreground guest window for the UI test runner.
const char *neo98_test_window(void);
int neo98_test_audio(void);
void neo98_mark_begin(const char *log_path, int custom);
void neo98_mark_tick(void);
int neo98_mark_active(void);
#endif
#ifdef NEO98_ANDROID_TRIAL
// One fixed launch per QA process, sampled only on the Windows thread.
void neo98_trial_command(const char *command);
unsigned neo98_trial_flips(void);
#endif
#ifdef NEO98_DEVICE_TESTING
int neo98_metal_check(const char *name, const char *log_path);
// Cumulative counters. Read the worker's last published snapshot only.
typedef struct {
    uint64_t mount, fonts, registry, replay, setup, video, start;
    uint64_t pumps, sleeps, audio, shared, resident, copies, unchanged;
    uint64_t engine, display, display_wait, worker_cpu;
} N98TrialStats;
N98TrialStats neo98_trial_stats(void);
void neo98_profile_begin(const char *path);
#endif
#ifdef __cplusplus
}
#endif
