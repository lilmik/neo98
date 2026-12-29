// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise 32-bit truncation in the interpreter with cached guest code.
#include "x86_cpu.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <memory>

using namespace X86;
namespace {
constexpr unsigned Code = 0x10000, Data = 0x20000;
void check(unsigned result) { assert(result == CpuError::Ok); }
}

int main() {
    Cpu *engine = nullptr;
    check(CreateCpu(CpuBackend::Unicorn, engine));
    std::unique_ptr<Cpu> cpu(engine);
    check(cpu->Map(Code, 4096, Prot::All));
    check(cpu->Map(Data, 8192, Prot::Read | Prot::Write));
    const unsigned char code[] = {
        0x8d, 0x44, 0x8b, 0xe0, // lea eax, [ebx + ecx*4 - 32]
        0x01, 0xd0,             // add eax, edx
        0x89, 0x04, 0xbe,       // mov [esi + edi*4], eax
        0x8b, 0x2c, 0xbe,       // mov ebp, [esi + edi*4]
        0x0f, 0x92, 0xc1,       // setc cl
        0x0f, 0x90, 0xc5,       // seto ch
    };
    check(cpu->Write(Code, code, sizeof code));
    auto read = [&](int reg) {
        unsigned value;
        check(cpu->Get(reg, value));
        return value;
    };
    const uint32_t edges[] = {0, 1, 31, 32, 33, 0x7fffffff, 0x80000000, 0xfffffffe, 0xffffffff};
    unsigned count = 0;
    for (uint32_t base : edges)
        for (uint32_t index : edges)
            for (uint32_t add : edges) {
                // The scaled index also wraps. Include a dword split across
                // the two pages so the same block takes both memory paths.
                const uint32_t address = Data + 4093 + (count & 7);
                check(cpu->Set(Reg::Ebx, base));
                check(cpu->Set(Reg::Ecx, index));
                check(cpu->Set(Reg::Edx, add));
                check(cpu->Set(Reg::Esi, address - 4u * add));
                check(cpu->Set(Reg::Edi, add));
                check(cpu->Run(Code, Code + sizeof code));
                const uint32_t a = base + 4u * index - 32;
                const uint32_t result = a + add;
                const uint32_t carry = result < a;
                const uint32_t overflow = (~(a ^ add) & (a ^ result)) >> 31;
                uint32_t stored;
                check(cpu->Read(address, &stored, sizeof stored));
                assert(stored == result && read(Reg::Eax) == result && read(Reg::Ebp) == result);
                assert(read(Reg::Ecx) == ((index & 0xffff0000u) | carry | (overflow << 8)));
                assert(read(Reg::Ebx) == base && read(Reg::Edx) == add);
                assert(read(Reg::Eip) == Code + sizeof code);
                ++count;
            }
    std::printf("TCI indexed addressing and arithmetic flags passed %u cases\n", count);
}
