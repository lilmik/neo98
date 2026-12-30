// SPDX-License-Identifier: GPL-2.0-or-later
// Adapt the standalone CPU fixtures to the Android FEX configuration.
#pragma once
#include "../../../src/x86_cpu.h"
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace X86
{
inline unsigned CreateVerifiedCpu(CpuBackend backend, Cpu *&cpu, const char *purpose = nullptr)
{
    if (backend != CpuBackend::Fex)
    {
        fprintf(stderr, "CPU CHECK FAILED: FEX was not selected\n");
        abort();
    }
    const unsigned error = CreateCpu(backend, cpu, purpose);
    if (error != CpuError::Ok || !cpu || cpu->Backend() != CpuBackend::Fex)
    {
        fprintf(stderr, "CPU CHECK FAILED: cannot create FEX (error=%u)\n", error);
        abort();
    }
    const unsigned page = getpagesize();
    if (page != 4096 && page != 16384)
    {
        fprintf(stderr, "CPU CHECK FAILED: unexpected host page size %u\n", page);
        abort();
    }
    printf("CPU CHECK engine=fex page=%u\n", page);
    fflush(stdout);
#ifdef NEO98_CPU_CHECK_IMAGE_DATA
    // This fixture exercises the PE data relaxation specific to 16 KiB
    // pages. Regular page protection is checked separately at both sizes.
    if (page == 4096)
    {
        delete cpu;
        printf("CPU IMAGE DATA SKIP: requires 16 KiB host pages\n");
        exit(77);
    }
#endif
    return error;
}
}

#define CreateCpu CreateVerifiedCpu

#ifdef NEO98_CPU_CHECK_IMAGE_DATA
// The image fixture uses an allocator-backed shared page on macOS.
// Android, like Linux AArch64, aliases file-backed HostSharedMemory.
#include "../../../src/host_shared_memory.h"
#include "../../../src/pe32.h"
#include "../../../src/virtual_memory.h"
#include <cassert>
#include <cerrno>
#include <cstring>
#include <memory>
#include <vector>

inline int AllocateImageShared(void **result, size_t alignment, size_t bytes)
{
    if (alignment != HostSharedMemory::PageBytes())
        return EINVAL;
    *result = HostSharedMemory::Allocate(bytes);
    return *result ? 0 : ENOMEM;
}

#define posix_memalign AllocateImageShared
#define free HostSharedMemory::Free
#endif
