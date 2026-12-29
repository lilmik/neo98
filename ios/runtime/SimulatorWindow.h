// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Local, opt-in debug view only. One arm64 Mac process and its iPad
// simulator share a single frame and a bounded SPSC queue. No listener,
// screen recording, system event tap, or access to the mounted C drive.
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum {
    N98Move = 1, N98Wheel, N98Key, N98Win, N98Release,
    N98MaxSide = 4096, N98Capacity = 512,
    N98Protocol = 0x4e390002
};
typedef struct {
    int32_t kind, x, y, buttons;
} N98Input;
typedef struct {
    uint32_t version, read, written, overflow;
    uint64_t windowTime, guestTime;
    uint32_t enabled, busy, serial, width, height;
    // Followed by N98Capacity input entries and packed BGRA pixels.
} N98Link;
// The Darwin shared memory size is rounded up to a full arm64 page.
#define N98_LINK_SIZE (16384u + N98MaxSide * N98MaxSide * 4u)
#if defined(__cplusplus)
static_assert(sizeof(N98Link) + sizeof(N98Input) * N98Capacity <= 16384u);
#endif
#define n98_load(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define n98_store(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)

static inline N98Input *n98_events(N98Link *p) { return (N98Input *)(p + 1); }
static inline void *n98_pixels(N98Link *p) { return n98_events(p) + N98Capacity; }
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
        n98_store(&p->windowTime, n98_now());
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
        n98_store(&p->windowTime, 0);
        if (!n98_load(&p->guestTime) && n98_valid_name(name)) shm_unlink(name);
    } else {
        n98_store(&p->enabled, 0);
        n98_store(&p->guestTime, 0);
    }
    munmap(p, N98_LINK_SIZE);
}
static inline int n98_tick(N98Link *p, int enabled) {
    uint64_t other = n98_load(&p->windowTime), now = n98_now();
    n98_store(&p->guestTime, now);
    n98_store(&p->enabled, enabled != 0);
    return other && (now < other || now - other < 3000000000ull);
}
static inline int n98_push(N98Link *p, N98Input input) {
    uint32_t write = n98_load(&p->written);
    if (write - n98_load(&p->read) >= N98Capacity || n98_load(&p->overflow)) {
        // Never leave a button or modifier latched if delivery stalls.
        n98_store(&p->overflow, 1);
        return 0;
    }
    n98_events(p)[write % N98Capacity] = input;
    n98_store(&p->written, write + 1);
    return 1;
}
static inline int n98_pop(N98Link *p, N98Input *input) {
    if (n98_load(&p->overflow)) {
        n98_store(&p->read, n98_load(&p->written));
        n98_store(&p->overflow, 0);
        input->kind = N98Release;
        return 1;
    }
    uint32_t read = n98_load(&p->read);
    if (read == n98_load(&p->written)) return 0;
    *input = n98_events(p)[read % N98Capacity];
    n98_store(&p->read, read + 1);
    return 1;
}
static inline int n98_lock(N98Link *p) {
    return !__atomic_exchange_n(&p->busy, 1, __ATOMIC_ACQUIRE);
}
static inline void n98_unlock(N98Link *p) { n98_store(&p->busy, 0); }
static inline int n98_frame(N98Link *p, const void *src, size_t stride, size_t width, size_t height) {
    if (!src || !width || !height || width > N98MaxSide || height > N98MaxSide ||
        stride < width * 4 || !n98_lock(p)) return 0;
    p->width = (uint32_t)width;
    p->height = (uint32_t)height;
    uint8_t *dest = (uint8_t *)n98_pixels(p);
    for (size_t i = 0; i < height; ++i)
        memcpy(dest + i * width * 4, (const uint8_t *)src + i * stride, width * 4);
    n98_store(&p->serial, p->serial + 1);
    n98_unlock(p);
    return 1;
}
