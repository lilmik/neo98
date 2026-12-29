// SPDX-License-Identifier: GPL-2.0-or-later
// A yield on entry to a callee must not execute the preceding CALL again.
#include "x86_cpu.h"
#include <cassert>
#include <cstdio>
#include <memory>

using namespace X86;
constexpr unsigned Code = 0x10000, Stack = 0x20f00, Callee = Code + 16;
static void check(unsigned status) { assert(status == CpuError::Ok); }
static void yield(Cpu &cpu, unsigned pc, void *context) {
    assert(pc == Callee);
    ++*static_cast<unsigned *>(context);
    cpu.Stop();
}

int main() {
    Cpu *engine = nullptr;
    check(CreateCpu(CpuBackend::Unicorn, engine));
    std::unique_ptr<Cpu> cpu(engine);
    check(cpu->Map(Code, 0x1000, Prot::All));
    check(cpu->Map(Stack & ~4095u, 0x1000, Prot::Read | Prot::Write));
    const unsigned char code[] = {
        0xe8, 11, 0, 0, 0, // CALL 10010h
        0x90, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0x40, 0xc3         // INC EAX, RET
    };
    check(cpu->Write(Code, code, sizeof code));
    unsigned yields = 0;
    bool counted = true;
    check(cpu->SetBudgetHook(yield, &yields, counted));
    assert(counted);
    for (unsigned i = 0; i != 64; ++i) {
        check(cpu->Set(Reg::Esp, Stack));
        check(cpu->Set(Reg::Eax, i));
        cpu->Budget(1);
        check(cpu->Run(Code, Code + 5));
        unsigned pc, sp, eax, ret;
        check(cpu->Get(Reg::Eip, pc));
        check(cpu->Get(Reg::Esp, sp));
        assert(yields == i + 1 && pc == Callee && sp == Stack - 4);
        check(cpu->Read(sp, &ret, 4));
        assert(ret == Code + 5);
        cpu->Budget(100);
        check(cpu->Run(pc, Code + 5));
        check(cpu->Get(Reg::Eip, pc));
        check(cpu->Get(Reg::Esp, sp));
        check(cpu->Get(Reg::Eax, eax));
        assert(pc == Code + 5 && sp == Stack && eax == i + 1);
    }
    std::puts("64 block-budget yields preserved the instruction and stack pointers");
}
