// SPDX-License-Identifier: GPL-2.0-or-later
// Verify CPUID on every logical Linux CPU available to this process.
#include "../src/x86_cpu.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <sched.h>

using namespace X86;
static void checked(unsigned result) { assert(result == CpuError::Ok); }

int main()
{
    cpu_set_t allowed;
    assert(sched_getaffinity(0, sizeof allowed, &allowed) == 0);
    Cpu *cpu = nullptr;
    checked(CreateCpu(CpuBackend::Fex, cpu));
    constexpr unsigned code = 0x10000;
    const unsigned char insn[] = {0x0f, 0xa2}; // cpuid
    checked(cpu->Map(code, 4096, Prot::All));
    checked(cpu->Write(code, insn, sizeof insn));
    unsigned tested = 0;
    for (int i = 0; i < CPU_SETSIZE; ++i)
    {
        if (!CPU_ISSET(i, &allowed)) continue;
        cpu_set_t only;
        CPU_ZERO(&only);
        CPU_SET(i, &only);
        assert(sched_setaffinity(0, sizeof only, &only) == 0 && sched_getcpu() == i);
        char name[49] = {};
        char *out = name;
        for (unsigned leaf : {0x80000002u, 0x80000003u, 0x80000004u})
        {
            checked(cpu->Set(Reg::Eax, leaf));
            checked(cpu->Set(Reg::Ecx, 0));
            checked(cpu->Run(code, code + sizeof insn, 0));
            for (auto reg : {Reg::Eax, Reg::Ebx, Reg::Ecx, Reg::Edx})
            {
                unsigned part;
                checked(cpu->Get(reg, part));
                std::memcpy(out, &part, 4);
                out += 4;
            }
        }
        assert(name[0]);
        for (auto p = name; *p; ++p) assert(*p >= 32 && *p < 127);
        ++tested;
    }
    assert(sched_setaffinity(0, sizeof allowed, &allowed) == 0);
    delete cpu;
    assert(tested);
    std::printf("CPUID brand string PASS on %u logical CPUs\n", tested);
}
