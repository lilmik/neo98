// SPDX-License-Identifier: GPL-2.0-or-later
// A TCI RAM hit must never lose hooks, cross into an unrelated mapping,
// ignore changed permissions, or keep an old addend after an unmap.
#include "x86_cpu.h"
#include <cassert>
#include <cstdio>
#include <memory>

using namespace X86;
constexpr unsigned Code = 0x10000, Data = 0x20000, Second = Data + 4096;
static void check(unsigned status) { assert(status == CpuError::Ok); }
static void written(Cpu &, unsigned where, unsigned size, void *context) {
    assert(where == Data + 5 && size == 4);
    ++*static_cast<unsigned *>(context);
}
static bool fault(Cpu &, unsigned kind, unsigned, unsigned, void *context) {
    *static_cast<unsigned *>(context) = kind;
    return false;
}

int main() {
    Cpu *engine = nullptr;
    check(CreateCpu(CpuBackend::Unicorn, engine));
    std::unique_ptr<Cpu> cpu(engine);
    check(cpu->Map(Code, 4096, Prot::All));
    check(cpu->Map(Data, 4096, Prot::Read | Prot::Write));
    check(cpu->Map(Second, 4096, Prot::Read | Prot::Write));
    // API-side direct reads cannot span a page or outlive mapping/rights changes.
    assert(cpu->ReadSpan(Data, 4096));
    assert(!cpu->ReadSpan(Data, 0) && !cpu->ReadSpan(Second - 1, 2));
    assert(!cpu->ReadSpan(0xfffffff0, 32));
    // mov eax,[edx] / inc eax / mov [edx],eax
    const unsigned char program[] = {0x8b,0x02,0x40,0x89,0x02};
    check(cpu->Write(Code, program, sizeof program));
    auto run = [&](unsigned address) {
        check(cpu->Set(Reg::Edx, address));
        return cpu->Run(Code, Code + sizeof program);
    };
    auto increment = [&](unsigned address) {
        unsigned before, after, reg;
        check(cpu->Read(address, &before, 4));
        check(run(address));
        check(cpu->Get(Reg::Eax, reg));
        check(cpu->Read(address, &after, 4));
        assert(after == before + 1 && reg == after);
    };
    for (unsigned i = 0; i < 32; ++i) increment(Data + 5);
    unsigned writes = 0, lastFault = 0;
    check(cpu->WatchWrites(written, &writes));
    assert(!cpu->ReadSpan(Data, 1));
    for (unsigned i = 0; i < 16; ++i) increment(Data + 5);
    cpu->UnwatchWrites();
    increment(Data + 5);
    assert(writes == 16);
    for (unsigned i = 1; i <= 8; ++i) increment(Second - i);
    check(cpu->SetFaultHook(fault, &lastFault));
    check(cpu->Protect(Second, 4096, Prot::Read));
    assert(run(Second) != CpuError::Ok && lastFault == CpuFault::WriteProtected);
    assert(cpu->ReadSpan(Second, 1));
    check(cpu->Protect(Second, 4096, 0));
    assert(!cpu->ReadSpan(Second, 1));
    lastFault = 0;
    assert(run(Second - 1) != CpuError::Ok && lastFault == CpuFault::ReadProtected);
    lastFault = 0;
    assert(run(Second + 10) != CpuError::Ok && lastFault == CpuFault::ReadProtected);
    check(cpu->Unmap(Second, 4096));
    assert(!cpu->ReadSpan(Second, 1));
    check(cpu->Map(Second, 4096, Prot::Read | Prot::Write));
    unsigned value = 0x7fff1234;
    check(cpu->Write(Second, &value, sizeof value));
    const auto *fresh = cpu->ReadSpan(Second, 4);
    assert(fresh && fresh[0] == 0x34 && fresh[1] == 0x12);
    increment(Second);
    increment(Second - 3);
    // Two physical pages alias the same 2048-entry mapping-cache slot.
    // The read-only page must not inherit write access from the first.
    constexpr unsigned Alias = Data + 2048 * 4096;
    check(cpu->Map(Alias, 4096, Prot::Read | Prot::Write));
    for (unsigned i = 0; i < 32; ++i) {
        increment(Data);
        increment(Alias);
    }
    check(cpu->Protect(Alias, 4096, Prot::Read));
    increment(Data);
    lastFault = 0;
    assert(run(Alias) != CpuError::Ok && lastFault == CpuFault::WriteProtected);
    increment(Data);
    std::puts("TCI RAM PASS: hook changes, unaligned, cross-page, remapping and rights");
}
