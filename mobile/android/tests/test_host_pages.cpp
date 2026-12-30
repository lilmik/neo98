// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone Android test of the FEXCore allocations used by Neo98.
#include <FEXCore/Debug/InternalThreadState.h>
#include <FEXCore/Utils/AllocatorHooks.h>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

namespace {
// Check this process's own reservation without faulting a thread or
// temporarily changing the permissions of the protected page.
bool inaccessible(uintptr_t address, size_t page) {
    FILE *maps = std::fopen("/proc/self/maps", "r");
    if (!maps) return false;
    char line[1024], mode[5];
    bool found = false;
    while (std::fgets(line, sizeof line, maps)) {
        unsigned long start, end;
        if (std::sscanf(line, "%lx-%lx %4s", &start, &end, mode) == 3 &&
            start <= address && end >= address + page) {
            found = !std::strncmp(mode, "---", 3);
            break;
        }
    }
    std::fclose(maps);
    return found;
}

bool unmapped(uintptr_t address, size_t page) {
    unsigned char result;
    return mincore(reinterpret_cast<void *>(address), page, &result) == -1 && errno == ENOMEM;
}

bool check(size_t bytes, size_t page, bool executable) {
    using namespace FEXCore::Allocator;
    auto *data = static_cast<uint8_t *>(VirtualAllocWithTailGuard(bytes, executable));
    if (!data) return false;
    const auto first = reinterpret_cast<uintptr_t>(data) & ~(page - 1);
    const auto tail = reinterpret_cast<uintptr_t>(data) + bytes - 4096;
    bool ok = tail % page == 0 && inaccessible(tail, page);
    if (ok) {
        data[0] = 17;
        data[bytes - 4097] = 23;
        ok = data[0] == 17 && data[bytes - 4097] == 23;
    }
    VirtualFreeWithTailGuard(data, bytes);
    return ok && unmapped(first, page) && unmapped(tail, page);
}
}

int main() {
    const auto page = static_cast<size_t>(getpagesize());
    using State = FEXCore::Core::InternalThreadState;
    if ((page != 4096 && page != 16384) || alignof(State) < page ||
        offsetof(State, InterruptFaultPage) % page || sizeof(State::InterruptFaultPage) < page) {
        std::fprintf(stderr, "FEX thread interrupt storage misaligned for %zu-byte pages\n", page);
        return 1;
    }
    // Include a non-multiple of 16 KiB and the actual 128 MiB JIT size.
    for (size_t bytes : {8192u, 16384u, 36864u, 128u << 20}) {
        for (bool executable : {false, true}) {
            if (!check(bytes, page, executable)) {
                std::fprintf(stderr, "Guard test failed: size=%zu page=%zu exec=%d\n", bytes, page, executable);
                return 1;
            }
        }
    }
    std::printf("PASS FEX native page size=%zu: 8 tail guards, release and interrupt storage\n", page);
}
