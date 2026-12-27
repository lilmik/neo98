// SPDX-License-Identifier: GPL-2.0-or-later
// Several simultaneously live guest CPUs must always access their own
// memory and return through their own dispatcher, including after remaps.
#include "../src/x86_cpu.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>

using namespace X86;
constexpr unsigned Code = 0x10000, Stop = 0x20000, Data = 0x30000;
constexpr unsigned RX = Prot::Read | Prot::Exec;
static void checked(unsigned code) { assert(code == CpuError::Ok); }

static void set_code(Cpu &cpu, unsigned pc, unsigned add, unsigned protection)
{
    // mov eax,[Data] / add eax,imm32 / jmp Stop
    unsigned char guest[] = {0xa1, 0, 0, 3, 0, 0x05, 0, 0, 0, 0, 0xe9, 0, 0, 0, 0};
    const unsigned displacement = Stop - pc - sizeof guest;
    memcpy(guest + 6, &add, 4);
    memcpy(guest + 11, &displacement, 4);
    checked(cpu.Write(pc, guest, sizeof guest));
    checked(cpu.Protect(Code, 8192, protection));
}

static void run(Cpu &cpu, unsigned pc, unsigned input, unsigned add)
{
    checked(cpu.Write(Data, &input, 4));
    checked(cpu.Set(Reg::Eax, 0));
    checked(cpu.Run(pc, Stop));
    unsigned value = 0;
    checked(cpu.Get(Reg::Eax, value));
    assert(value == input + add);
}

int main(int argc, char **argv)
{
    const bool cross = argc > 1 && !strcmp(argv[1], "cross");
    const bool writable = argc > 1 && !strcmp(argv[1], "writable");
    const unsigned pc = cross ? Code + 4096 - 7 : Code + 32;
    const unsigned protection = writable ? Prot::All : RX;
    std::unique_ptr<Cpu> cpus[4];
    for (unsigned i = 0; i < 4; ++i)
    {
        Cpu *cpu = nullptr;
        checked(CreateCpu(CpuBackend::Fex, cpu));
        cpus[i].reset(cpu);
        checked(cpu->Map(Code, 8192, Prot::All));
        checked(cpu->Map(Data, 4096, Prot::Read | Prot::Write));
        checked(cpu->Map(Stop, 4096, RX));
        set_code(*cpu, pc, i < 2 ? 77 : 123, protection);
        run(*cpu, pc, 0x100 * i, i < 2 ? 77 : 123);
    }
    // Keep the other dispatchers live, and destroy the first owner.
    cpus[0].reset();
    for (unsigned round = 0; round < 8; ++round)
    {
        auto &cpu = *cpus[1];
        checked(cpu.Unmap(Code, 8192));
        checked(cpu.Map(Code, 8192, Prot::All));
        const unsigned number = 0x44880000 + (round & 1);
        set_code(cpu, pc, number, protection);
        run(cpu, pc, round, number);
        checked(cpu.FlushCode());
        run(cpu, pc, 0x200 + round, number);
        const unsigned changed = number + 2;
        checked(cpu.Write(pc + 6, &changed, 4));
        run(cpu, pc, 0x300 + round, changed);
        run(*cpus[2], pc, round + 10, 123);
        run(*cpus[3], pc, round + 20, 123);
    }
    printf("FEX translation reuse PASS %s\n", cross ? "cross-page" : writable ? "writable" : "read-only");
}
