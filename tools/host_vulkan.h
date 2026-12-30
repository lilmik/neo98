// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef __ANDROID__
#include <android/native_window.h>
#include "../mobile/core/DisplayFrame.h"
#endif
namespace Gpu { class Backend; }
namespace HostVulkan
{
// Vulkan provider for Direct3D fixed function, programmable shaders and Glide.
// Driver capabilities reflect the provider and optional runtime compiler.
Gpu::Backend *Install();
// Optional desktop presentation on the SDL X11 child. Other hosts and native
// Wayland keep their existing presentation path. Detach before destroying it.
bool AttachX11(void *display, unsigned long window);
// The same for a host that owns the screen: buffers of the screen's size, in
// one of the layouts (DRM format modifiers) its display engine shows.
struct ScreenBuffer
{
    int fd = -1;   // a dmabuf, XRGB8888; it stays the backend's
    unsigned offset = 0, stride = 0, width = 0, height = 0;
    unsigned long long modifier = 0;
};
bool AttachScreen(unsigned width, unsigned height, const unsigned long long *layouts, unsigned count);
void Detach();
bool CanPresent(const unsigned char *bits);
// A CPU-owned, palettized page. Retain the original indices in guest memory
// so palette cycling, locks and save states all see the unmodified bytes.
bool CanPresentIndexed(int width, int height, int pitch);
bool PresentIndexed(const unsigned char *bits, int width, int height, int pitch, const unsigned *palette,
                    int window_width, int window_height, int canvas_width, int canvas_height);
bool Present(const unsigned char *bits, int width, int height, int canvas_width = 0, int canvas_height = 0);
// The picture into the buffer the screen does not show. The guest's part of
// it starts at x, y and is width x height large. The caller shows the buffer
// before it asks for the next one.
struct ScreenArea { int x, y, width, height; };
bool Draw(const unsigned char *bits, const ScreenArea &area, int canvas_width, int canvas_height, ScreenBuffer &shown);
void ReadScanout(const unsigned char *bits);
#ifdef __ANDROID__
struct AndroidStats
{
    unsigned long long batches = 0, draws = 0, pipelines = 0, uploads = 0, readbacks = 0,
                       descriptors = 0, blits = 0, presents = 0, resident = 0, ram = 0, skipped = 0;
    unsigned long long native_bgra_uploads = 0, native_bc_uploads = 0, decoded_uploads = 0, texture_hits = 0;
    unsigned long long merged_draws = 0;
    unsigned long long direct_tnl = 0, direct_screen = 0;
    unsigned long long display_pipeline_pairs = 0;
    unsigned long long alternate_ram = 0, extra_ram_bytes = 0;
    unsigned long long binding_writes = 0, binding_skips = 0;
};
AndroidStats Statistics();
const char *DeviceName();
bool CanPresentAndroid();
N98Display::Result PresentAndroid(const N98Display::Frame &, ANativeWindow *);
void InvalidateAndroid();
void EndSession();
#endif
}
