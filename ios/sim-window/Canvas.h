// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../runtime/SimulatorWindow.h"

// Device Hub points, excluding the bezel. Only accept the measured
// portrait layout. Never stretch an unknown window over the guest.
enum { N98Left = 148, N98Top = 143, N98Width = 523, N98Height = 754 };

static inline bool n98_canvas_matches(double w, double h, uint32_t panelW, uint32_t panelH) {
    return w == 819 && h == 1032 && panelW == 820 && panelH == 1180;
}

// Coordinates are in the half-open display rectangle, relative to its top left.
static inline N98Input n98_canvas_input(int kind, double x, double y) {
    return {kind, int32_t(x * N98Unit / N98Width), int32_t(y * N98Unit / N98Height)};
}
