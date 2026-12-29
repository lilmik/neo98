// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../runtime/SimulatorWindow.h"
#include "../../tools/host_wheel.h"

// Points relative to the Device Hub window, excluding its bezel and
// toolbar. The iPad display stays centered when the panel rotates.
// Flutter maps this whole panel to the live Windows viewport.
struct N98Canvas {
    double left, top, width, height;
    bool contains(double x, double y) const {
        return x >= left && y >= top && x < left + width && y < top + height;
    }
    N98Input input(int kind, double x, double y) const {
        return {kind, int32_t((x - left) * N98Unit / width),
                      int32_t((y - top) * N98Unit / height), 0, 0};
    }
    double scale() const { return (width > height ? width : height) / 1180.0; }
};

// The display is centered four points below the window midpoint in both
// Device Hub layouts. The zoom controls can change its scale independently
// of the window frame. Keep the old rectangles only as startup estimates.
static inline double n98_center_y(double h) { return h / 2 + 4; }
static inline N98Canvas n98_canvas(double w, double h, uint32_t panelW, uint32_t panelH,
                                   uint32_t zoom = 0) {
    if (!((panelW == 820 && panelH == 1180) || (panelW == 1180 && panelH == 820))) return {};
    if (zoom) {
        const auto scale = double(zoom) / N98Unit;
        const auto width = panelW * scale, height = panelH * scale;
        return {(w - width) / 2, n98_center_y(h) - height / 2, width, height};
    }
    if (w == 819 && h == 1032) {
        if (panelW == 820 && panelH == 1180) return {148, 143, 523, 754};
        if (panelW == 1180 && panelH == 820) return {33, 258, 754, 524};
    }
    // The enlarged canvas uses a floating toolbar and a different scale.
    if (w == 1218 && h == 1032) {
        if (panelW == 820 && panelH == 1180) return {282, 49, 655, 942};
        if (panelW == 1180 && panelH == 820) return {138, 193, 942, 656};
    }
    return {};
}

// Share the Mac client's signed wheel convention (one notch = 120) and
// fractional trackpad accumulation. Scale precise deltas into panel points.
static inline HostScroll n98_scroll(HostWheel &wheel, HostScrollEvent event, double scale) {
    if (event.precise) {
        return wheel.Points(event.points_y, -event.points_x, scale, event.begin, event.momentum);
    }
    if (!std::isfinite(event.lines_y) || !std::isfinite(event.lines_x) ||
        std::fabs(event.lines_y) > 2048 || std::fabs(event.lines_x) > 2048) return {};
    return HostWheelFromView(wheel, event);
}
