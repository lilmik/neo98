// SPDX-License-Identifier: GPL-2.0-or-later
#include "../runtime/SimulatorWindow.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

int main() {
    static_assert(N98Hover == 5 && N98Scroll == 6 && sizeof(N98Input) == 20);
    char name[32];
    snprintf(name, sizeof(name), "/n98-%08x%08x%08x", arc4random(), arc4random(), arc4random());
    assert(!n98_valid_name("/wrong") && !n98_valid_name(nullptr));
    auto *host = n98_map(name, 1);
    if (!host) { perror("Create simulator pointer queue"); return 1; }
    assert(!n98_map(name, 1));
    n98_store(&host->version, 0x4e390003);
    assert(!n98_map(name, 0));
    n98_store(&host->version, N98Protocol);
    auto *guest = n98_map(name, 0);
    assert(guest && !n98_map(name, 0));
    n98_size(guest, 820, 1180);
    assert(n98_tick(guest, 1) && n98_load(&host->enabled));
    assert(n98_load(&host->width) == 820 && n98_load(&host->height) == 1180);
    // Reference an idle hover before the 32-bit millisecond wrap. A direct
    // touch in the Win98 picture sends only the scale back across the link.
    const uint64_t t = (uint64_t(UINT32_MAX) - 8) * 1000000;
    n98_hover(host, -150, -200, t);
    n98_calibrate(guest, 110, 190, t + 18000000);
    assert(n98_load(&host->zoom) == N98Unit/2 && !n98_load(&host->hover));
    assert(!n98_load(&host->written));
    // Discard stale, unrelated, central, out-of-panel and pre-rotation samples.
    n98_hover(host, -300, -400, t);
    n98_calibrate(guest, 110, 190, t + 251000000);
    n98_hover(host, -300, 400, t);
    n98_calibrate(guest, 110, 190, t);
    n98_hover(host, 3, 3, t);
    n98_calibrate(guest, 413, 593, t);
    n98_hover(host, -413, -400, t);
    n98_calibrate(guest, -3, 190, t);
    n98_hover(host, -300, -400, t);
    assert(n98_size(guest, 1180, 820));
    n98_calibrate(guest, 290, 10, t);
    assert(n98_load(&host->zoom) == N98Unit/2 && !n98_load(&host->hover));
    n98_hover(host, -300, -400, t);
    assert(n98_tick(guest, 0) && !n98_load(&host->hover));
    assert(n98_tick(guest, 1));
    N98Input e{};
    for (int phase : {N98Down, N98Up, N98Down, N98Drag, N98Drag, N98Up}) {
        assert(n98_push(host, {phase, N98Unit / 2, N98Unit / 4}));
        assert(n98_pop(guest, &e) && e.kind == phase && e.x == N98Unit/2 && e.y == N98Unit/4);
        assert(e.vertical == 0 && e.horizontal == 0);
        assert(!n98_pop(guest, &e));
    }
    // Start close to the counter wrap so the first burst also crosses the
    // end of the ring. Only consecutive hover positions may be discarded.
    n98_store(&host->read, UINT32_MAX - 1);
    n98_store(&host->written, UINT32_MAX - 1);
    for (int i = 1; i <= 4; ++i) assert(n98_push(host, {N98Hover, i, i + 1}));
    assert(n98_push(host, {N98Scroll, 10, 20, -120, 240}));
    assert(n98_push(host, {N98Scroll, 11, 21, 120, 0}));
    assert(n98_push(host, {N98Hover, 30, 31}));
    assert(n98_push(host, {N98Hover, 32, 33}));
    assert(n98_push(host, {N98Down, 34, 35}));
    assert(n98_push(host, {N98Up, 36, 37}));
    assert(n98_push(host, {N98Hover, 38, 39}));
    assert(n98_pop(guest, &e) && e.kind == N98Hover && e.x == 4 && e.y == 5);
    assert(n98_pop(guest, &e) && e.kind == N98Scroll && e.x == 10 && e.y == 20);
    assert(e.vertical == -120 && e.horizontal == 240);
    assert(n98_pop(guest, &e) && e.kind == N98Scroll && e.x == 11 && e.y == 21);
    assert(e.vertical == 120 && e.horizontal == 0);
    assert(n98_pop(guest, &e) && e.kind == N98Hover && e.x == 32 && e.y == 33);
    assert(n98_pop(guest, &e) && e.kind == N98Down && e.x == 34);
    assert(n98_pop(guest, &e) && e.kind == N98Up && e.x == 36);
    assert(n98_pop(guest, &e) && e.kind == N98Hover && e.x == 38);
    assert(!n98_pop(guest, &e));

    int last = -1;
    for (int i = 0; i < N98Capacity * 2; ++i)
        if (n98_push(host, {N98Hover, i, 0})) last = i;
    assert(last >= 0 && last < N98Capacity);
    assert(n98_push(host, {N98Down, 42, 43}));
    assert(n98_push(host, {N98Up, 42, 43}));
    assert(n98_push(host, {N98Scroll, 42, 43, 0, -120}));
    assert(n98_pop(guest, &e) && e.kind == N98Hover && e.x == last);
    assert(n98_pop(guest, &e) && e.kind == N98Down);
    assert(n98_pop(guest, &e) && e.kind == N98Up);
    assert(n98_pop(guest, &e) && e.kind == N98Scroll && e.horizontal == -120);
    assert(!n98_pop(guest, &e));
    for (int i = 0; i < N98Capacity; ++i) assert(n98_push(host, {N98Drag, 1, 2}));
    assert(!n98_push(host, {N98Up, 1, 2}));
    assert(n98_pop(guest, &e) && e.kind == N98Release && !n98_pop(guest, &e));
    assert(e.x == 0 && e.y == 0 && e.vertical == 0 && e.horizontal == 0);
    assert(n98_tick(guest, 0) && !n98_load(&host->enabled));
    n98_close(host, name);
    assert(!n98_tick(guest, 0));
    n98_close(guest, nullptr);
    puts("Simulator hover, scroll, right button, drag, overflow and disconnect passed");
}
