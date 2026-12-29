// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "Session.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One UI-thread owner per application, distinct from the worker for each
// boot. All input strings are borrowed for the duration of the call only.
typedef struct N98Host N98Host;
typedef struct {
    uint64_t generation;
    bool foreground, running, ready, paused;
    int width, height;
    bool half_width;
} N98HostState;

typedef enum {
    N98BootInvalid, N98BootMissingProgram, N98BootNew, N98BootResume
} N98BootAction;

N98Host *n98_host_create(void);
void n98_host_destroy(N98Host *host);
N98HostState n98_host_state(const N98Host *host);
bool n98_host_interactive(const N98Host *host);
bool n98_host_suspended(const N98Host *host);
void n98_host_foreground(N98Host *host, bool foreground);
void n98_host_pause(N98Host *host, bool paused);
void n98_host_ready(N98Host *host);
void n98_host_stop(N98Host *host);
// Reject an attempt to replace a mounted drive, including after shutdown.
// On a new boot register the available menu programs before starting the worker.
N98BootAction n98_host_start(N98Host *host, const char *id, const char *drive,
                             intptr_t width, intptr_t height, const char *startup);
int n98_has_elemental_arts(const char *drive);
// Catalog paths are relative to C unless prefixed with D:/. Elemental
// Arts uses the complete installation on D or a legacy installation on C.
bool n98_host_add_program(N98Host *host, const char *id, const char *relative);
size_t n98_host_program_count(const N98Host *host);
// Returned UTF-8 strings belong to the host. Copy them before mutating it.
const char *n98_host_active(const N98Host *host);
const char *n98_host_startup(const N98Host *host);
const char *n98_host_boot_path(const N98Host *host);
const char *n98_host_program_id(const N98Host *host, size_t index);
const char *n98_host_program_path(const N98Host *host, const char *id);
// Ignore duplicate event sources when the platform owns hardware input.
// Values are in Flutter's order, without narrowing a platform integer first.
bool n98_host_input(const N98Host *host, N98Session *session, const char *method,
                    const intptr_t *values, size_t count, bool captured, bool locked);
// Publish every texture, but notify the UI of metadata only when it changes.
bool n98_host_frame(N98Host *host, int width, int height, bool half_width, const char *description);
const char *n98_host_description(const N98Host *host);

// Worker thread only. Keep the last good buffer through a mode switch.
bool n98_frame_extent(int *width, int *height);

#ifdef __cplusplus
}
#endif
