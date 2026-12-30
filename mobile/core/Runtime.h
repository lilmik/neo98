// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
// Worker-thread entry points implemented by the selected runtime backend.
#ifdef __cplusplus
extern "C" {
#endif
// Call on the Windows session's single worker thread, including input and I/O.
// Set before starting the worker. Bit 0 selects touch repeats in Flutter,
// bit 1 loads Win98's DLS bank, bit 2 routes full-screen Alt+F4 to WM_CLOSE.
void n98_set_compatibility(uint32_t flags);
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
unsigned neo98_idle_wait_us(unsigned maximum);
unsigned neo98_frame_serial(void);
unsigned neo98_paced_serial(void);
void neo98_extent(int *width, int *height);
int neo98_copy_frame(uint8_t *output, int outputPitch, int width, int height);
void neo98_pointer(int x, int y, unsigned buttons);
void neo98_trackpad(int dx, int dy, unsigned buttons);
void neo98_scroll(int vertical, int horizontal);
void neo98_hardware_key(unsigned usage, int down);
void neo98_arrow(unsigned vk, int down);
void neo98_release_input(void);
int neo98_text_ready(void);
int neo98_master_volume(void);
int neo98_master_muted(void);
// Modifiers: 1 Shift, 2 Ctrl, 4 Alt, 8 Windows.
// Low nibble: modifiers. Touch edges preserve the actual time between
// pointer down and pointer up. Shortcuts and IME commits remain atomic.
enum { N98TouchDown = 0x100, N98TouchUp = 0x200 };
void neo98_key(unsigned key, unsigned modifiers);
void neo98_game_key(unsigned key);
void neo98_text(const char *utf8);
// UTF-8 guest path, converted to the system code page on the Windows thread.
void neo98_open(const char *guest_path);
void neo98_pause(int paused);
void neo98_flush(void);
#ifdef __cplusplus
}
#endif
