// SPDX-License-Identifier: GPL-2.0-or-later
#include "../runtime/SimulatorWindow.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

int main() {
    char name[32];
    snprintf(name, sizeof(name), "/n98-%08x%08x%08x", arc4random(), arc4random(), arc4random());
    assert(!n98_valid_name("/wrong") && !n98_valid_name(nullptr));
    auto *window = n98_map(name, 1);
    if (!window) { perror("Create local window"); return 1; }
    assert(!n98_map(name, 1));
    auto *guest = n98_map(name, 0);
    assert(guest && !n98_map(name, 0));
    assert(n98_tick(guest, 1) && n98_load(&window->enabled));
    const uint32_t rows[] = {1,2,3,4,5,6};
    assert(n98_frame(guest, rows, 12, 2, 2));
    assert(n98_lock(window) && !n98_frame(guest, rows, 12, 2, 2));
    auto pixels = static_cast<uint32_t *>(n98_pixels(window));
    assert(pixels[0] == 1 && pixels[1] == 2 && pixels[2] == 4 && pixels[3] == 5);
    n98_unlock(window);
    assert(!n98_frame(guest, rows, 4, 2, 2));
    assert(!n98_frame(guest, rows, 4, 1, N98MaxSide+1));
    N98Input e{};
    for (int b : {1, 1, 0, 2, 2, 0, 1, 3, 2, 0}) {
        assert(n98_push(window, {N98Move, 122, 174, b}));
        assert(n98_pop(guest, &e) && e.buttons == b && e.x == 122 && e.y == 174);
        assert(!n98_pop(guest, &e));
    }
    for (int i = 0; i < N98Capacity; ++i) assert(n98_push(window, {N98Move, 1, 2, 1}));
    assert(!n98_push(window, {N98Move, 1, 2, 0}));
    assert(n98_pop(guest, &e) && e.kind == N98Release && !n98_pop(guest, &e));
    n98_close(window, name);
    assert(!n98_tick(guest, 0));
    n98_close(guest, nullptr);
    puts("Shared simulator frame, mouse transitions, overflow and disconnect passed");
}
