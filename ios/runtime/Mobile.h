// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <CoreVideo/CVPixelBuffer.h>
#include <TargetConditionals.h>
#ifdef __cplusplus
extern "C" {
#endif
// Call on the Windows session's single worker thread, including input and I/O.
int neo98_start(const char *drive, const char *program, int width, int height);
int neo98_pump(void);
// Always on the Windows thread, outside Pump. Returns 1 for a guest reboot.
int neo98_finish(void);
void neo98_resize_desktop(int width, int height);
// Keep presenting the last complete frame during a desktop mode change.
int neo98_frame_ready(void);
const char *neo98_error(void);
int neo98_shell_ready(void);
int neo98_half_width(void);
int neo98_idle(void);
unsigned neo98_idle_wait_us(void);
unsigned neo98_frame_serial(void);
unsigned neo98_paced_serial(void);
int neo98_enable_metal_display(void);
// -1 requests the CPU fallback, 0 reuses the previous picture, 1 is ready.
// For 2 only, completion(context, success) runs on Metal's completion queue.
typedef void (*Neo98FrameCompletion)(void *context, int success);
int neo98_present_metal(CVPixelBufferRef target, void *context, Neo98FrameCompletion completion);
void neo98_extent(int *width, int *height);
int neo98_copy_frame(uint8_t *output, int outputPitch, int width, int height);
void neo98_pointer(int x, int y, unsigned buttons);
void neo98_trackpad(int dx, int dy, unsigned buttons);
void neo98_scroll(int vertical, int horizontal);
void neo98_hardware_key(unsigned usage, int down);
void neo98_release_input(void);
int neo98_text_ready(void);
int neo98_master_volume(void);
int neo98_master_muted(void);
// Modifiers: 1 Shift, 2 Ctrl, 4 Alt, 8 Windows.
void neo98_key(unsigned key, unsigned modifiers);
void neo98_game_key(unsigned key);
void neo98_text(const char *utf8);
void neo98_open(const char *guest_path);
void neo98_pause(int paused);
void neo98_flush(void);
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
