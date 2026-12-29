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
// Each segment is a separate allocation. Remove it whole, leaving a hole
// while checking the neighbouring pages and every page of the moved tail.
void recycleAdjacent(Cpu &cpu) {
    constexpr unsigned base = 0x3000000, rw = Prot::Read | Prot::Write;
    constexpr unsigned cuts[] = {0, 1, 5, 7, 8, 11, 18};
    constexpr unsigned segments = sizeof cuts / sizeof cuts[0] - 1, pages = cuts[segments];
    constexpr unsigned order[] = {2, 0, 4, 1, 5, 3, 5, 1, 0, 3, 2, 4};
    unsigned expected[pages] = {};
    for (unsigned i = 0; i < segments; ++i)
        check(cpu.Map(base + cuts[i] * page, (cuts[i + 1] - cuts[i]) * page, rw));
    auto exercise = [&](unsigned first, unsigned end) {
        for (unsigned p = 0; p < pages; ++p) {
            const unsigned at = base + p * page;
            unsigned value = ~0u;
            const unsigned status = cpu.Read(at, &value, sizeof value);
            if (p >= first && p < end) {
                assert(status == CpuError::ReadUnmapped);
                expected[p] = 0;
                continue;
            }
            check(status);
            assert(value == expected[p]);
            expected[p] += 0x100 + p;
            check(cpu.Write(at, &expected[p], sizeof value));
        }
    };
    exercise(0, 0);
    for (unsigned i : order) {
        const unsigned at = base + cuts[i] * page, bytes = (cuts[i + 1] - cuts[i]) * page;
        check(cpu.Unmap(at, bytes));
        exercise(cuts[i], cuts[i + 1]);
        check(cpu.Map(at, bytes, rw));
        exercise(0, 0);
    }
    check(cpu.Unmap(base, pages * page));
}

// A 2 MiB aligned section can be a single upper-level leaf. Dropping
// either it or a smaller section in front of it must allow later 4 KiB maps.
void recycleLargeLeaf(Cpu &cpu) {
    constexpr unsigned base = 0x4000000, large = 512 * page, guard = base - page;
    check(cpu.Map(guard, page, Prot::All));
    check(cpu.Map(base, large, Prot::All));
    install(cpu, base + large - page, 1234);
    check(cpu.Unmap(guard, page));
    verify(cpu, base + large - page, 1234);
    check(cpu.Unmap(base, large));
    check(cpu.Map(base + large - page, page * 2, Prot::All));
    unsigned value = ~0u;
    check(cpu.Read(base + large - page, &value, sizeof value));
    assert(value == 0);
    install(cpu, base + large, 5678);
    verify(cpu, base + large, 5678);
    check(cpu.Unmap(base + large - page, page * 2));
    assert(cpu.Read(base + large, &value, sizeof value) == CpuError::ReadUnmapped);
}
}

int main() {
    alignas(16384) unsigned char shared[4 * page] = {};
    Cpu *engine = nullptr;
    check(CreateCpu(CpuBackend::Unicorn, engine));
    std::unique_ptr<Cpu> cpu(engine);
    recycleAdjacent(*cpu);
    recycleLargeLeaf(*cpu);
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
