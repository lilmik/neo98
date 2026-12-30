// SPDX-License-Identifier: GPL-2.0-or-later
// The Win98 side of presentation. All platform resources stay behind
// DisplayBackend. Access USER on the Windows worker, never in a GPU callback.
#include "Outputs.h"
#include "../core/Runtime.h"
#include "win_image.h"
#define private public
#include "x86_app.h"
#undef private
#include "gpu_backend.h"
#include <chrono>
#ifdef NEO98_DEVICE_TESTING
#include "MobileProfile.h"
#endif

namespace {
using App = X86::Application;
N98Display::Backend *display;
Gpu::Backend *gpu;
bool direct, awaitingFlip;
using Clock = std::chrono::steady_clock;
Clock::time_point deadline;
unsigned presented;
struct Scanout {
    uint8_t *output;
    int pitch, width, height, sourcePitch;
};
Scanout *scanout = nullptr;

bool readFrame(N98Display::Frame &frame) {
    auto &s = frame.surface;
    unsigned serial;
    if (const auto *overlay = User::Overlay(s.width, s.height, serial)) {
        s.bits = reinterpret_cast<const unsigned char *>(overlay);
        s.stride = s.width * 4;
    } else if (User::PresentationSurface()) {
        User::ScreenMode(s.width, s.height, s.depth);
        s.bits = User::ScanoutBits();
        s.stride = User::ScanoutStride();
        s.colors = User::ScreenColors();
        Gdi::RECT dialog{};
        if (User::IndexedSystemDialog(dialog))
            frame.systemDialog = {dialog.left, dialog.top, dialog.right, dialog.bottom};
        frame.screen = gpu && s.bits == User::ScreenBits() && s.stride == User::ScreenStride();
        frame.resident = (s.depth == 32 || s.depth == 16) && gpu && gpu->CanScanout(s.bits);
        if (gpu && !frame.resident) {
            Gpu::Surface surface;
            surface.bits = const_cast<unsigned char *>(s.bits);
            gpu->Sync(surface, false);
        }
        if (User::PointerComposited() && User::PointerVisible()) {
            auto *owner = static_cast<App *>(User::PointerOwner());
            App::PointerPicture pointer;
            if (!owner || !owner->ResolvePointer(User::PointerShape(), pointer) || !pointer.image)
                return false;
            Gdi::POINT point{};
            User::CursorPosition(&point);
            frame.pointer = {point.x - int(pointer.hot_x), point.y - int(pointer.hot_y),
                             pointer.image->width, pointer.image->height, pointer.image->mask, pointer.image->color};
        }
    } else {
        // USER still owns composition for colour ramps and cursor trails.
        return false;
    }
    return true;
}

int copyFrame(uint8_t *output, int outputPitch, int width, int height, N98Display::PixelOrder order) {
    int w, h; unsigned serial;
    const auto *overlay = User::Overlay(w, h, serial);
    if (!overlay) User::PixelsSize(w, h);
    if (!output || w != width || h != height || w < 1 || h < 1 || w > 4096 || h > 4096 ||
        outputPitch < 4 * w || (outputPitch & 3)) return 0;
    Scanout target{output, outputPitch, width, height, width * 4};
#ifdef NEO98_DEVICE_TESTING
    MobileProfile::Scope time(MobileProfile::copy);
    ++MobileProfile::copies;
#endif
    scanout = &target;
    const auto *source = overlay ? reinterpret_cast<const unsigned char *>(overlay) : User::PresentationPixels();
    scanout = nullptr;
    return N98Display::CopyOpaque(source, target.sourcePitch, output, outputPitch, width, height, order);
}
} // namespace

namespace N98Media {
Gpu::Backend *Renderer() { return gpu; }
N98Display::Backend *Display() { return display; }

void StartVideo(N98Display::Backend &provider) {
    deadline = {};
    presented = 0;
    awaitingFlip = false;
    display = &provider;
    gpu = display->Install();
    App::SetGpuBackend(gpu);
    if (gpu) {
        User::SetHostScanoutProvider(gpu, [](void *owner, const unsigned char *bits, bool read) {
            auto *backend = static_cast<Gpu::Backend *>(owner);
            if (!read) return backend->CanScanout(bits);
            Gpu::Surface surface;
            surface.bits = const_cast<unsigned char *>(bits);
            backend->Sync(surface, false);
            return true;
        }, [](const unsigned char *bits, int w, int h) {
            if (!scanout || scanout->width != w || scanout->height != h) return (const unsigned char *)nullptr;
            int pitch = 0;
            const auto *rows = display->ScanoutRows(bits, w, h, pitch, scanout->output, scanout->pitch);
            if (rows) scanout->sourcePitch = pitch;
            return rows;
        }, [](const unsigned char *bits) { display->ReleaseScreen(bits); });
    }
}

void FlushVideoIfDue(App &guest) {
    // A timer or CPU slice can yield between adjacent Direct3D batches.
    // Keep the encoder until presentation, an idle guest or the next
    // display interval. Locks/readbacks still flush on demand.
    if (!gpu) return;
    const auto frame = App::PacedFrameSerial();
    const auto now = Clock::now();
    if (awaitingFlip || frame != presented || now >= deadline ||
        (gpu->HasPendingWork() && !guest.SystemRunnable())) {
        // The session captures every paced flip immediately after the pump.
        // Keep the completed draw and native presentation in one submission
        // when both use the same queue. Idle/timeout flushes are unchanged.
        const bool append = !awaitingFlip && frame != presented && direct && display->CanAppendToFlip() &&
                            gpu->HasPendingWork() && User::PresentationSurface() &&
                            gpu->CanScanout(User::ScanoutBits());
        if (!append) gpu->Flush();
        // A producer can disappear between this pump and presentation. If
        // delivery never happens, drain the batch on the very next pump.
        awaitingFlip = append;
        presented = frame;
        deadline = now + std::chrono::microseconds(16667);
    }
}

void SuspendDirectPresentation() {
    direct = false;
    User::SetHostDirectPresentation(false);
}

void DetachVideo() {
    if (gpu) gpu->Flush();
    // USER materializes its last deferred screen and releases the old view
    // while the GPU and provider are both still available.
    User::SetHostScanoutProvider(nullptr, nullptr);
    direct = false;
}
void StopVideo() {
    App::SetGpuBackend(nullptr);
    if (display) display->EndSession();
    gpu = nullptr;
    display = nullptr;
}
} // namespace N98Media

unsigned neo98_frame_serial() {
    int w, h; unsigned serial;
    User::Overlay(w, h, serial);
    return User::FrameSerial() + serial;
}
unsigned neo98_paced_serial() { return App::PacedFrameSerial(); }
void neo98_extent(int *width, int *height) {
    unsigned serial;
    if (!User::Overlay(*width, *height, serial)) User::PixelsSize(*width, *height);
}
int neo98_enable_display() {
    direct = display && gpu && display->Prepare();
    User::SetHostDirectPresentation(direct);
    return direct;
}
int neo98_present(void *target, void *context, Neo98FrameCompletion completion) {
    if (!display || !target) return N98DisplayRetry;
    if (direct && User::PresentationBusy()) return N98DisplayUnchanged;
#ifdef NEO98_DEVICE_TESTING
    MobileProfile::Scope time(MobileProfile::display);
#endif
    N98Display::Frame frame;
    if (direct && !frame.Resolve(readFrame(frame), [](int &width, int &height) {
            User::PixelsSize(width, height);
            return User::Pixels();
        })) return N98DisplayRetry;
    const int result = display->Deliver(direct ? &frame : nullptr, target, context,
                                        completion, copyFrame);
    if (result == N98DisplayReady || result == N98DisplayCopied) awaitingFlip = false;
    return result;
}
int neo98_copy_frame(uint8_t *output, int outputPitch, int width, int height) {
    return copyFrame(output, outputPitch, width, height, N98Display::PixelOrder::BGRA);
}
