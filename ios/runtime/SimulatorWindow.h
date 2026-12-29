// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Private Debug simulator queue for right-button events, hover and wheel.
// No primary clicks, keys or image buffers.
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum {
    N98Down = 1, N98Drag, N98Up, N98Release, N98Hover, N98Scroll,
    N98Capacity = 128, N98Unit = 1000000, N98Protocol = 0x4e390005
};
typedef struct N98Input {
    int32_t kind, x, y;
#ifdef __cplusplus
    int32_t vertical = 0, horizontal = 0;
#else
    int32_t vertical, horizontal;
#endif
} N98Input;
typedef struct {
    uint32_t version, read, written, overflow;
    uint64_t hostTime, guestTime;
    uint32_t enabled, width, height;
    uint32_t zoom;
    uint64_t hover;
    N98Input events[N98Capacity];
} N98Link;
// Darwin rounds a shared memory region up to an arm64 page.
#define N98_LINK_SIZE 16384u
#if defined(__cplusplus)
static_assert(sizeof(N98Link) <= N98_LINK_SIZE);
#endif
#define n98_load(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define n98_store(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)

static inline int n98_valid_name(const char *name) {
    return name && strlen(name) == 29 && !strncmp(name, "/n98-", 5) &&
           strspn(name + 5, "0123456789abcdef") == 24;
}
static inline uint64_t n98_now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static inline N98Link *n98_map(const char *name, int create) {
    if (!n98_valid_name(name)) return NULL;
    int fd = shm_open(name, create ? O_RDWR | O_CREAT | O_EXCL : O_RDWR, 0600);
    if (fd < 0) return NULL;
    struct stat info;
    void *raw = MAP_FAILED;
    if ((!create || ftruncate(fd, N98_LINK_SIZE) == 0) && fstat(fd, &info) == 0 &&
        info.st_size == (off_t)N98_LINK_SIZE && info.st_uid == geteuid()) {
        raw = mmap(NULL, N98_LINK_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    }
    close(fd);
    if (raw == MAP_FAILED) {
        if (create) shm_unlink(name);
        return NULL;
    }
    N98Link *p = (N98Link *)raw;
    if (create) {
        memset(p, 0, sizeof(*p));
        n98_store(&p->hostTime, n98_now());
        n98_store(&p->version, N98Protocol);
    } else {
        if (n98_load(&p->version) != N98Protocol || shm_unlink(name) != 0) {
            munmap(p, N98_LINK_SIZE);
            return NULL;
        }
        // The name disappears immediately. Only these two mappings survive.
        n98_store(&p->guestTime, n98_now());
    }
    return p;
}
static inline void n98_close(N98Link *p, const char *name) {
    if (name) {
        n98_store(&p->hostTime, 0);
        if (!n98_load(&p->guestTime) && n98_valid_name(name)) shm_unlink(name);
    } else {
        n98_store(&p->enabled, 0);
        n98_store(&p->guestTime, 0);
    }
    munmap(p, N98_LINK_SIZE);
}
static inline int n98_size(N98Link *p, uint32_t width, uint32_t height) {
    if (width == n98_load(&p->width) && height == n98_load(&p->height)) return 0;
    n98_store(&p->hover, 0);
    n98_store(&p->width, width);
    n98_store(&p->height, height);
    return 1;
}
static inline int n98_tick(N98Link *p, int enabled) {
    uint64_t other = n98_load(&p->hostTime), now = n98_now();
    n98_store(&p->guestTime, now);
    n98_store(&p->enabled, enabled != 0);
    if (!enabled) n98_store(&p->hover, 0);
    return other && (now < other || now - other < 3000000000ull);
}
// One atomic sample, relative to the center of the Device Hub canvas.
// Quarter-point offsets and a wrapping millisecond clock always travel
// together. Only the fitted scale goes back to the Mac, never touch events.
static inline void n98_hover(N98Link *p, double dx, double dy, uint64_t now) {
    if (!(fabs(dx) < 8191 && fabs(dy) < 8191)) return;
    const uint64_t sample = ((now / 1000000) << 32) |
        ((uint64_t)(uint16_t)lround(dx * 4) << 16) | (uint16_t)lround(dy * 4);
    n98_store(&p->hover, sample);
}
static inline void n98_calibrate(N98Link *p, double x, double y, uint64_t now) {
    const uint64_t sample = __atomic_exchange_n(&p->hover, 0, __ATOMIC_ACQ_REL);
    const uint32_t age = (uint32_t)(now / 1000000) - (uint32_t)(sample >> 32);
    const double w = n98_load(&p->width), h = n98_load(&p->height);
    if (!sample || age > 250 || !n98_load(&p->enabled) ||
        !(x >= 0 && x < w && y >= 0 && y < h)) return;
    x -= w / 2;
    y -= h / 2;
    const double dx = (int16_t)(sample >> 16) / 4.0, dy = (int16_t)sample / 4.0;
    const double radius2 = x*x + y*y;
    // Near the center the scale is poorly determined. A moving pointer
    // paired with an unrelated touch usually fails the reprojection test.
    if (radius2 < 120*120) return;
    const double scale = (dx*x + dy*y) / radius2;
    if (scale < 0.1 || scale > 5 || hypot(dx - scale*x, dy - scale*y) > 2) return;
    const double old = (double)n98_load(&p->zoom) / N98Unit;
    if (hypot(dx - old*x, dy - old*y) > 1.5)
        n98_store(&p->zoom, (uint32_t)lround(scale * N98Unit));
}
static inline int n98_push(N98Link *p, N98Input input) {
    uint32_t write = n98_load(&p->written);
    if (n98_load(&p->overflow)) return 0;
    const uint32_t used = write - n98_load(&p->read);
    // A stalled consumer must still have room for buttons and wheel events.
    if (input.kind == N98Hover && used >= N98Capacity - 8) return 0;
    if (used >= N98Capacity) {
        // Never leave the right button latched if delivery stalls.
        n98_store(&p->overflow, 1);
        return 0;
    }
    p->events[write % N98Capacity] = input;
    n98_store(&p->written, write + 1);
    return 1;
}
static inline int n98_pop(N98Link *p, N98Input *input) {
    if (n98_load(&p->overflow)) {
        n98_store(&p->read, n98_load(&p->written));
        n98_store(&p->overflow, 0);
        memset(input, 0, sizeof(*input));
        input->kind = N98Release;
        return 1;
    }
    uint32_t read = n98_load(&p->read);
    const uint32_t end = n98_load(&p->written);
    if (read == end) return 0;
    // Consume only published slots, up to this snapshot. Never collapse
    // across a button or wheel event, which carries its own coordinates.
    do {
        *input = p->events[read % N98Capacity];
        memset(&p->events[read % N98Capacity], 0, sizeof(*input));
        ++read;
    } while (input->kind == N98Hover && read != end && p->events[read % N98Capacity].kind == N98Hover);
    n98_store(&p->read, read);
    return 1;
}
