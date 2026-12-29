// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <CoreVideo/CVPixelBuffer.h>
#include "../../mobile/core/DisplayFrame.h"

namespace MetalDisplay {
using N98Display::Pointer;
using N98Display::Frame;
using N98Display::Completion;
using N98Display::Result;
using N98Display::Fallback;
using N98Display::Unchanged;
using N98Display::Ready;
using N98Display::Submitted;
bool Prepare();
void ReleaseScreen(const unsigned char *bits);
void Invalidate(); // Another path may publish a CPU frame.
void EndSession(); // Call after the graphics queue has drained.
// Caller keeps the output buffer until completion. A shared RAM view is
// consumed before returning. Only immutable GPU inputs can be asynchronous.
Result Present(const Frame &, CVPixelBufferRef, void *context, Completion);
}
