// SPDX-License-Identifier: GPL-2.0-or-later
#include "../sim-window/Canvas.h"
#include <cassert>
#include <cstdio>

// Device Hub keeps the same window frame across zooms. Replay measured
// display rectangles instead of generating both sides from the projection.
static void zoomTests() {
    N98Link link{};
    n98_store(&link.enabled, 1);
    const uint64_t now = 9000000000;
    for (const auto &actual : {N98Canvas{386, 198, 447, 644}, {332, 120, 555, 800},
                               {273, 34, 674, 972}, {124, 183, 970, 675}}) {
        const bool portrait = actual.width < actual.height;
        const int pw = portrait ? 820 : 1180, ph = portrait ? 1180 : 820;
        n98_size(&link, pw, ph);
        const double x = actual.left + .85 * actual.width, y = actual.top + .1 * actual.height;
        n98_hover(&link, x - 609, y - n98_center_y(1032), now);
        n98_calibrate(&link, .85 * pw, .1 * ph, now + 5000000);
        auto fitted = n98_canvas(1218, 1032, pw, ph, n98_load(&link.zoom));
        assert(fabs(fitted.width - actual.width) < 3);
        for (auto u : {.01, .5, .99}) for (auto v : {.01, .5, .99}) {
            const auto mx = actual.left + u * actual.width, my = actual.top + v * actual.height;
            assert(fitted.contains(mx, my));
            for (auto kind : {N98Hover, N98Scroll, N98Down, N98Drag, N98Up}) {
                auto e = fitted.input(kind, mx, my);
                assert(fabs(double(e.x) / N98Unit - u) * pw < 3);
                assert(fabs(double(e.y) / N98Unit - v) * ph < 3);
            }
        }
    }
    // An unknown window size can acquire a fit, without turning unrelated
    // devices into sources of input.
    assert(n98_canvas(1000, 900, 1180, 820, link.zoom).contains(500, 454));
    assert(!n98_canvas(1000, 900, 980, 800, link.zoom).contains(500, 454));
}

int main() {
    zoomTests();
    auto portrait = n98_canvas(819, 1032, 820, 1180);
    auto landscape = n98_canvas(819, 1032, 1180, 820);
    auto largePortrait = n98_canvas(1218, 1032, 820, 1180);
    auto largeLandscape = n98_canvas(1218, 1032, 1180, 820);
    assert(largePortrait.scale() == largeLandscape.scale() && largePortrait.scale() > portrait.scale());
    const auto start = largePortrait.input(N98Down, 304, 548);
    assert(start.x * 820LL / N98Unit == 27 && start.y * 1180LL / N98Unit == 625);
    assert(largeLandscape.contains(241, 268) && !largePortrait.contains(241, 268));
    assert(!n98_canvas(818, 1032, 820, 1180).contains(409, 520));
    assert(!n98_canvas(819, 1032, 820, 820).contains(409, 520));
    for (auto view : {portrait, landscape, largePortrait, largeLandscape}) {
        assert(view.contains(view.left, view.top));
        assert(!view.contains(view.left - 1, view.top));
        assert(!view.contains(view.left + view.width, view.top));
        assert(!view.contains(view.left, view.top + view.height));
        auto center = view.input(N98Hover, view.left + view.width / 2, view.top + view.height / 2);
        assert(center.x == N98Unit / 2 && center.y == N98Unit / 2);
        assert(!center.vertical && !center.horizontal);
    }
    const auto icon = portrait.input(N98Down, 220, 219);
    assert(icon.x * 820LL / N98Unit == 112 && icon.y * 1180LL / N98Unit == 118);
    assert(landscape.contains(117, 318) && !portrait.contains(117, 318));
    assert(!landscape.contains(220, 219));
    const auto rotated = landscape.input(N98Down, 117, 318);
    assert(rotated.x * 1180LL / N98Unit == 131 && rotated.y * 820LL / N98Unit == 93);

    HostWheel wheel;
    HostScrollEvent event;
    event.lines_y = -1;
    event.lines_x = -.5;
    auto out = n98_scroll(wheel, event, portrait.scale());
    assert(out.y == -120 && out.x == 120);
    event.lines_y = 1;
    event.lines_x = 0;
    assert(n98_scroll(wheel, event, landscape.scale()).y == 120);
    event.precise = true;
    event.points_y = .1;
    event.points_x = -.1;
    int total = 0;
    for (int i = 0; i < 100; i++) {
        out = n98_scroll(wheel, event, landscape.scale());
        assert(out.x == out.y);
        total += out.y;
    }
    assert(total == int(10 * 3 / landscape.scale()));
    puts("Portrait and landscape projection, bounds, signed wheel and precise scroll passed");
}
