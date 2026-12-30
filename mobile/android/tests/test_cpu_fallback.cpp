// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise FEX's registration-time capability checks in separate processes.
#include "../../../src/x86_cpu.h"

#include <asm/hwcap.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <unistd.h>

namespace X86 { bool ConfigureAndroidFex(bool enabled); }

namespace
{
// Constant initialization matters: the FEX registration constructor invokes
// these wrappers before main. Stop injecting failures before opening Unicorn.
bool startup = true;
unsigned capability_queries = 0;
unsigned executable_probes = 0;
unsigned denials = 0;

bool Deny(const char *mode)
{
    const char *wanted = std::getenv("NEO98_TEST_FEX_DENY");
    return wanted && std::strcmp(wanted, mode) == 0;
}
}

extern "C" unsigned long __real_getauxval(unsigned long type);
extern "C" void *__real_mmap(void *, size_t, int, int, int, off_t);

extern "C" unsigned long __wrap_getauxval(unsigned long type)
{
    const unsigned long caps = __real_getauxval(type);
    if (startup && type == AT_HWCAP)
    {
        ++capability_queries;
        // Other library constructors can query AT_HWCAP before registration.
        // A CPU without CRC32 reports that consistently across all queries.
        if (Deny("crc"))
        {
            ++denials;
            return caps & ~static_cast<unsigned long>(HWCAP_CRC32);
        }
    }
    return caps;
}

extern "C" void *__wrap_mmap(void *address, size_t bytes, int prot, int flags, int fd, off_t offset)
{
    // Match only the single anonymous executable host-page capability probe.
    if (startup && capability_queries && address == nullptr && fd == -1 && offset == 0 &&
        prot == (PROT_READ | PROT_WRITE | PROT_EXEC) && flags == (MAP_PRIVATE | MAP_ANON) &&
        bytes == static_cast<size_t>(getpagesize()))
    {
        ++executable_probes;
        if (Deny("exec") && !denials)
        {
            ++denials;
            errno = EACCES;
            return MAP_FAILED;
        }
    }
    return __real_mmap(address, bytes, prot, flags, fd, offset);
}

int main()
{
    startup = false;
    if (!Deny("crc") && !Deny("exec"))
    {
        std::fprintf(stderr, "FAIL set NEO98_TEST_FEX_DENY to crc or exec before launch\n");
        return 2;
    }
    const char *mode = std::getenv("NEO98_TEST_FEX_DENY");
    const char *requested = std::getenv("NEO98_CPU");
    if (requested && *requested)
    {
        std::fprintf(stderr, "FAIL unset NEO98_CPU to test automatic backend selection\n");
        return 3;
    }
    const unsigned expected_probes = Deny("exec") ? 1 : 0;
    const unsigned expected_denials = Deny("crc") ? capability_queries : 1;
    if (!capability_queries || denials != expected_denials || executable_probes != expected_probes)
    {
        std::fprintf(stderr, "FAIL denial=%s capability_queries=%u executable_probes=%u denials=%u\n",
                     mode, capability_queries, executable_probes, denials);
        return 4;
    }
    if (X86::ProcessCpuBackend() != X86::CpuBackend::Unicorn)
    {
        std::fprintf(stderr, "FAIL default backend is not Unicorn\n");
        return 5;
    }
    if (X86::ConfigureAndroidFex(true) || X86::ProcessCpuBackend() != X86::CpuBackend::Unicorn)
    {
        std::fprintf(stderr, "FAIL unavailable FEX could be enabled\n");
        return 6;
    }
    X86::Cpu *cpu = nullptr;
    const unsigned error = X86::CreateCpu(X86::ProcessCpuBackend(), cpu, "android-fallback");
    if (error != X86::CpuError::Ok || !cpu || cpu->Backend() != X86::CpuBackend::Unicorn)
    {
        delete cpu;
        std::fprintf(stderr, "FAIL opening fallback Unicorn engine (error=%u)\n", error);
        return 7;
    }
    delete cpu;
    std::printf("PASS CPU fallback denial=%s engine=unicorn page=%d capability_queries=%u executable_probes=%u denials=%u\n",
                mode, getpagesize(), capability_queries, executable_probes, denials);
}
