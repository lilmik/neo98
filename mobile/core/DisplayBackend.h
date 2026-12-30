// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "Display.h"
#include "DisplayFrame.h"

namespace Gpu { class Backend; }

namespace N98Display {
enum class PixelOrder { BGRA, RGBA };

// A writable, top-down 32-bit mapping of the platform's output. Row pitch is
// in bytes. It is requested only if native presentation cannot be used.
struct Mapping {
    uint8_t *bytes = nullptr;
    int pitch = 0, width = 0, height = 0;
    PixelOrder order = PixelOrder::BGRA;
};

// The platform owns one provider through EndSession. Rendering stays on
// Gpu::Backend (src/gpu_backend.h), with no intermediate draw command layer.
// These hooks operate once per boot, frame, or screen allocation.
class Backend {
public:
    virtual ~Backend() = default;
    virtual Gpu::Backend *Install() { return nullptr; }
    virtual bool Prepare() { return false; }
    // A synchronous producer on the renderer's own queue may append the
    // presentation pass to the last batch of a paced flip.
    virtual bool CanAppendToFlip() const { return false; }
    // Sample resident textures on the rendering queue or synchronize with it.
    // Finish reading all borrowed RAM and pointer planes before returning.
    // Only a retained GPU resource may outlive the call, via Submitted.
    virtual Result Present(const Frame &, void *, void *, Completion) { return Fallback; }
    virtual void Invalidate() {} // CPU publication breaks previous-frame reuse.
    virtual void ReleaseScreen(const unsigned char *) {}
    // Optional synchronous scanout view. Can write directly into output.
    // A null view asks USER to synchronize the original surface instead.
    virtual const unsigned char *ScanoutRows(const unsigned char *, int, int, int &,
                                             unsigned char *, int) { return nullptr; }
    // Map/Unmap must bracket exactly one synchronous copy on success.
    virtual bool Map(void *target, Mapping &mapping) = 0;
    virtual bool Unmap(void *target) = 0;
    // Drain pending work and drop all guest views before freeing the arena.
    virtual void EndSession() {}
    virtual unsigned long long RenderPasses() const { return 0; }
    virtual void LogStatistics() const {}

    using Copy = int (*)(uint8_t *, int pitch, int width, int height, PixelOrder);
    // A null frame selects the CPU path, e.g. for unsupported composition.
    int Deliver(const Frame *, void *target, void *context, Completion, Copy);
};

// Windows XRGB to opaque BGRA or RGBA, including padded rows or in-place scanout.
int CopyOpaque(const uint8_t *source, int sourcePitch, uint8_t *output, int outputPitch,
               int width, int height, PixelOrder order = PixelOrder::BGRA);
} // namespace N98Display
