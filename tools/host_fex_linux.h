// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../src/linux_shared_memory.h"
#include <sys/auxv.h>
#include <asm/hwcap.h>
#include <asm/sigcontext.h>
#include <sys/ucontext.h>
#include <cstdio>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/sharedmem.h>
#endif

namespace FexLinux {
// Kernel records in the signal frame are variable-sized and terminated by zero.
template<class T> T *Record(ucontext_t *uc, unsigned magic) {
    auto &area = uc->uc_mcontext.__reserved;
    for (size_t pos = 0; pos + sizeof(_aarch64_ctx) <= sizeof area;) {
        auto *head = reinterpret_cast<_aarch64_ctx *>(area + pos);
        if (head->size < sizeof(*head) || head->size > sizeof area - pos) break;
        if (head->magic == magic && head->size >= sizeof(T)) return reinterpret_cast<T *>(head);
        pos += head->size;
    }
    return nullptr;
}
inline bool Map(void *target, size_t bytes, int fd, off_t offset) {
    return mmap(target, bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, offset) == target;
}
// Two views of the same storage. Only the guest view receives page protections.
inline bool Private(void *window, void *direct, size_t bytes) {
#ifdef __ANDROID__
    // The public Android shared-memory API works with API 28's ashmem and
    // newer Android versions' memfd implementation.
    const int fd = ASharedMemory_create("neo98-fex", bytes);
    if (fd < 0) return false;
    const bool mapped_window = Map(window, bytes, fd, 0);
    const bool ok = mapped_window && Map(direct, bytes, fd, 0);
    if (mapped_window && !ok)
        mmap(window, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED | MAP_NORESERVE, -1, 0);
#else
    int fd = memfd_create("neo98-fex", MFD_CLOEXEC);
    if (fd < 0) return false;
    bool ok = !ftruncate(fd, bytes) && Map(window, bytes, fd, 0) && Map(direct, bytes, fd, 0);
#endif
    close(fd);
    return ok;
}
// FEX uses the Linux logical CPU number returned by getcpu(), even if
// this task has a restricted affinity mask. Cover offline and sparse IDs
// as well, so moving a thread cannot change the validity of CPUID leaves.
inline unsigned CpuSlots() {
    const long configured = sysconf(_SC_NPROCESSORS_CONF);
    unsigned slots = configured > 0 ? unsigned(configured) : 1;
    if (FILE *in = std::fopen("/sys/devices/system/cpu/possible", "r")) {
        unsigned id;
        while (std::fscanf(in, "%u", &id) == 1) {
            if (id >= slots) slots = id + 1;
            const int delimiter = std::fgetc(in);
            if (delimiter != '-' && delimiter != ',') break;
        }
        std::fclose(in);
    }
    return slots;
}
inline void Features(FEXCore::HostFeatures &f) {
    const auto caps = getauxval(AT_HWCAP);
    f.SupportsCRC = !!(caps & HWCAP_CRC32);
    f.SupportsAtomics = !!(caps & HWCAP_ATOMICS);
    f.SupportsRCPC = !!(caps & HWCAP_LRCPC);
    f.SupportsTSOImm9 = !!(caps & HWCAP_ILRCPC);
    f.SupportsAES = !!(caps & HWCAP_AES);
    f.SupportsSHA = !!(caps & HWCAP_SHA2);
    f.SupportsPMULL_128Bit = !!(caps & HWCAP_PMULL);
    f.SupportsFlagM = !!(caps & HWCAP_FLAGM);
    f.SupportsDotProd = !!(caps & HWCAP_ASIMDDP);
    f.SupportsFCMA = !!(caps & HWCAP_FCMA);
    uint64_t midr = 0;
    if (caps & HWCAP_CPUID) asm("mrs %0, midr_el1" : "=r"(midr));
    f.CPUMIDRs.resize(CpuSlots(), midr);
    for (unsigned i = 0; i < f.CPUMIDRs.size(); ++i) {
        char path[96];
        std::snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%u/regs/identification/midr_el1", i);
        if (FILE *in = std::fopen(path, "r")) {
            unsigned long long id = 0;
            if (std::fscanf(in, "%llx", &id) == 1 && id) f.CPUMIDRs[i] = id;
            std::fclose(in);
        }
    }
}
}
