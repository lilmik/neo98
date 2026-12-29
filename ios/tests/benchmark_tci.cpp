// SPDX-License-Identifier: GPL-2.0-or-later
// Timings for the mobile x86 interpreter, independent of the desktop or Metal.
// Run on the same host and build configuration when comparing changes.
#include "x86_cpu.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <memory>

using namespace X86;
constexpr unsigned Code = 0x10000, Data = Code + 4096;
static void check(unsigned status) { assert(status == CpuError::Ok); }

static void exercise(Cpu &cpu, const char *name, const unsigned char *code, unsigned length, bool memory) {
    constexpr unsigned count = 2000000;
    check(cpu.Write(Code, code, length));
    double times[7] = {};
    for (double &elapsed : times) {
        unsigned value = 0;
        check(cpu.Write(Data, &value, 4));
        check(cpu.Set(Reg::Eax, 0));
        check(cpu.Set(Reg::Ecx, count));
        check(cpu.Set(Reg::Edx, Data));
        cpu.Budget(count + 10);
        const auto start = std::chrono::steady_clock::now();
        check(cpu.Run(Code, Code + length));
        elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        check(cpu.Get(Reg::Eax, value));
        assert(value == count);
        if (memory) {
            check(cpu.Read(Data, &value, 4));
            assert(value == count);
        }
    }
    std::sort(times, times + 7);
    std::printf("%s %.2f M iterations/s (median of 7)\n", name, count / times[3] / 1e6);
}

int main() {
    Cpu *engine = nullptr;
    check(CreateCpu(CpuBackend::Unicorn, engine));
    std::unique_ptr<Cpu> cpu(engine);
    check(cpu->Map(Code, 4096, Prot::All));
    check(cpu->Map(Data, 4096, Prot::Read | Prot::Write));
    bool counted = true;
    check(cpu->SetBudgetHook([](Cpu &, unsigned, void *) { assert(false); }, nullptr, counted));
    assert(counted);
    // inc eax / dec ecx / jnz
    const unsigned char branch[] = {0x40, 0x49, 0x75, 0xfc};
    // mov eax, [edx] / inc eax / mov [edx], eax / dec ecx / jnz
    const unsigned char memory[] = {0x8b,0x02,0x40,0x89,0x02,0x49,0x75,0xf8};
    exercise(*cpu, "branch", branch, sizeof branch, false);
    exercise(*cpu, "memory", memory, sizeof memory, true);
}
