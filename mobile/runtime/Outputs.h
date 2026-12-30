// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../core/Audio.h"
#include "../core/DisplayBackend.h"

namespace X86 { class Application; }

namespace N98Media {
// Implement once per host. Backends must outlive the Windows session and
// their respective callback drains. Graphics and audio are independent.
struct Outputs {
    N98Display::Backend &display;
    N98AudioBackend audio;
};
Outputs PlatformOutputs();

void StartVideo(N98Display::Backend &display);
void FlushVideoIfDue(X86::Application &guest);
void SuspendDirectPresentation(); // CPU owns this producer until a new target arrives
void DetachVideo(); // before closing guest handles
void StopVideo();   // after closing them, before freeing guest RAM
Gpu::Backend *Renderer();
N98Display::Backend *Display();
} // namespace N98Media
