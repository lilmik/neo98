// SPDX-License-Identifier: GPL-2.0-or-later
// Grow, split, recycle and execute disjoint mappings in the mobile CPU.
// Each code page has a different result, including after reuse. Check the
// guest translation and the host-backed bytes independently.
#include "x86_cpu.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>

using namespace X86;
namespace {
constexpr unsigned page = 4096, slots = 96, stride = 64 * 1024;
unsigned address(unsigned i) { return 0x1000000 + i * stride; }
unsigned size(unsigned i) { return (3 + i % 9) * page; }
void check(unsigned status) { assert(status == CpuError::Ok); }
void install(Cpu &cpu, unsigned at, unsigned value) {
    unsigned char bytes[] = {0xb8, 0, 0, 0, 0}; // MOV EAX, imm32
    std::memcpy(bytes + 1, &value, 4);
    check(cpu.Write(at, bytes, sizeof bytes));
}
void verify(Cpu &cpu, unsigned at, unsigned value) {
    check(cpu.Set(Reg::Eax, 0));
    check(cpu.Run(at, at + 5));
    unsigned out = 0;
    check(cpu.Get(Reg::Eax, out));
    assert(out == value);
}
}

int main() {
    alignas(16384) unsigned char shared[4 * page] = {};
    Cpu *engine = nullptr;
    check(CreateCpu(CpuBackend::Unicorn, engine));
    std::unique_ptr<Cpu> cpu(engine);
    const unsigned mapped = 0x100000;
    check(cpu->MapHost(mapped, sizeof shared, Prot::All, shared));
    install(*cpu, mapped, 0x12345678);
    assert(shared[1] == 0x78);
    for (unsigned n = 0; n < slots; ++n) {
        const unsigned i = n * 37 % slots;
        check(cpu->Map(address(i), size(i), Prot::All));
        install(*cpu, address(i), 100 + i);
        install(*cpu, address(i) + page, 200 + i);
        install(*cpu, address(i) + size(i) - page, 300 + i);
    }
    for (unsigned round = 0; round < 4; ++round) {
        for (unsigned n = 0; n < slots; ++n) {
            const unsigned i = n * 53 % slots;
            verify(*cpu, address(i), 100 + i);
            verify(*cpu, address(i) + page, 200 + round * 1000 + i);
            verify(*cpu, address(i) + size(i) - page, 300 + i);
        }
        verify(*cpu, mapped, 0x12345678);
        for (unsigned i = 0; i < slots; ++i)
            check(cpu->Unmap(address(i) + page, page));
        for (unsigned n = 0; n < slots; ++n) {
            const unsigned i = n * 71 % slots;
            const unsigned at = address(i) + page;
            check(cpu->Map(at, page, Prot::All));
            unsigned initial = ~0u;
            check(cpu->Read(at, &initial, sizeof initial));
            assert(initial == 0);
            install(*cpu, at, 200 + (round + 1) * 1000 + i);
            check(cpu->Protect(at, page, Prot::Read | Prot::Exec));
            verify(*cpu, at, 200 + (round + 1) * 1000 + i);
        }
    }
    for (unsigned i = 0; i < slots; ++i)
        check(cpu->Unmap(address(i), size(i)));
    verify(*cpu, mapped, 0x12345678);
    check(cpu->Unmap(mapped, sizeof shared));
    check(cpu->Map(mapped, page, Prot::All));
    install(*cpu, mapped, 0x87654321);
    verify(*cpu, mapped, 0x87654321);
    assert(shared[1] == 0x78);
    std::puts("TCI region reuse PASS: 96 disjoint ranges, split mappings, host RAM and instruction fetch");
}
