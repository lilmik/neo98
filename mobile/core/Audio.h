// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Interleaved signed 16-bit PCM in native byte order. The driver owns the
// buffers and calls pull on its audio thread, directly into the next buffer.
// Supply 1..period frames and space for frames * channels samples. The
// callback writes silence on contention, returns false to discard on stop.
typedef struct {
    unsigned rate, channels, period, buffers;
    void *context;
    bool (*pull)(void *context, short *samples, unsigned frames);
} N98AudioStream;

// All control calls are serialized on the Windows worker. start may trigger
// callbacks immediately. stop must close even a partially opened device and
// drain all outstanding callbacks before returning. The host owns context
// through uninstall. The maximum callback period also sets DirectSound's
// write lead, so select it before installing the backend.
typedef struct {
    void *context;
    unsigned period, buffers;
    bool (*start)(void *context, N98AudioStream stream);
    void (*stop)(void *context);
    void (*pause)(void *context, bool paused);
} N98AudioBackend;

// One output per guest. Installing a new backend detaches the old one.
// A zero backend or uninstall selects the mixer's silent clock.
void n98_audio_install(N98AudioBackend backend);
void n98_audio_uninstall(void);
// Optional eager start for diagnostics. Normal playback opens lazily on
// the first source. Returns false if there is no device or opening failed.
bool n98_audio_start(void);
void n98_audio_pause(bool paused);
// Successful mixer callbacks since install, excluding lock contention.
unsigned n98_audio_callbacks(void);
bool n98_audio_active(void);

#ifdef __cplusplus
}
#endif
