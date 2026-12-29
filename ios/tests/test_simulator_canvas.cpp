// SPDX-License-Identifier: GPL-2.0-or-later
#include "../sim-window/Canvas.h"
#include <cassert>
#include <cstdio>

int main() {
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
