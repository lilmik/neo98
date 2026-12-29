// SPDX-License-Identifier: GPL-2.0-or-later
#include "../sim-window/Canvas.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

int main() {
    assert(n98_canvas_matches(819, 1032, 820, 1180));
    assert(!n98_canvas_matches(818, 1032, 820, 1180));
    assert(!n98_canvas_matches(819, 1032, 1180, 820));
    const auto center = n98_canvas_input(N98Down, N98Width / 2., N98Height / 2.);
    assert(center.x == N98Unit / 2 && center.y == N98Unit / 2);
    const auto icon = n98_canvas_input(N98Down, 220 - N98Left, 219 - N98Top);
    assert(icon.x * 820LL / N98Unit == 112);
    assert(icon.y * 1180LL / N98Unit == 118);
    char name[32];
    snprintf(name, sizeof(name), "/n98-%08x%08x%08x", arc4random(), arc4random(), arc4random());
    assert(!n98_valid_name("/wrong") && !n98_valid_name(nullptr));
    auto *host = n98_map(name, 1);
    if (!host) { perror("Create right-click queue"); return 1; }
    assert(!n98_map(name, 1));
    auto *guest = n98_map(name, 0);
    assert(guest && !n98_map(name, 0));
    n98_size(guest, 820, 1180);
    assert(n98_tick(guest, 1) && n98_load(&host->enabled));
    assert(n98_load(&host->width) == 820 && n98_load(&host->height) == 1180);
    N98Input e{};
    for (int phase : {N98Down, N98Up, N98Down, N98Drag, N98Drag, N98Up}) {
        assert(n98_push(host, {phase, N98Unit / 2, N98Unit / 4}));
        assert(n98_pop(guest, &e) && e.kind == phase && e.x == N98Unit/2 && e.y == N98Unit/4);
        assert(!n98_pop(guest, &e));
    }
    for (int i = 0; i < N98Capacity; ++i) assert(n98_push(host, {N98Drag, 1, 2}));
    assert(!n98_push(host, {N98Up, 1, 2}));
    assert(n98_pop(guest, &e) && e.kind == N98Release && !n98_pop(guest, &e));
    assert(n98_tick(guest, 0) && !n98_load(&host->enabled));
    n98_close(host, name);
    assert(!n98_tick(guest, 0));
    n98_close(guest, nullptr);
    puts("Simulator geometry, right button, drag, release, overflow and disconnect passed");
}
