// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <CoreVideo/CVPixelBuffer.h>
#include "win98_display_modes.h"

namespace MetalDisplay {
struct Pointer {
    int x = 0, y = 0;
    unsigned width = 0, height = 0;
    const unsigned *mask = nullptr, *color = nullptr;
};
struct Frame {
    Win98DisplayModes::Surface surface{};
    Pointer pointer{};
    bool resident = false;  // only a live 32-bit DirectDraw scanout
    bool screen = false;    // USER will call ReleaseScreen before freeing this allocation
    struct { int left = 0, top = 0, right = 0, bottom = 0; } systemDialog;
};
using Completion = void (*)(void *, int);
enum Result { Fallback = -1, Unchanged = 0, Ready = 1, Submitted = 2 };
bool Prepare();
void ReleaseScreen(const unsigned char *bits);
// Caller keeps the output buffer until completion. A shared RAM view is
// consumed before returning. Only immutable GPU inputs can be asynchronous.
Result Present(const Frame &, CVPixelBufferRef, void *context, Completion);
}
