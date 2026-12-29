// SPDX-License-Identifier: GPL-2.0-or-later
// A write observer can update a register, stop the CPU or redirect EIP.
// The post-memory TCI check must see all three, even on a cached block.
#include "x86_cpu.h"
#include <cassert>
#include <cstdio>
#include <memory>

using namespace X86;
namespace {
constexpr unsigned Code = 0x10000, Data = 0x20000;
enum Action { Continue, Stop, Redirect };
struct Observer { Action action; unsigned calls = 0; };
void check(unsigned r) { assert(r == CpuError::Ok); }
unsigned reg(Cpu &cpu, int id) {
    unsigned value;
    check(cpu.Get(id, value));
    return value;
}
void written(Cpu &cpu, unsigned where, unsigned size, void *context) {
    auto &observer = *static_cast<Observer *>(context);
    ++observer.calls;
    assert(where == Data && size == 4);
    assert(reg(cpu, Reg::Eax) == 32 && reg(cpu, Reg::Ebx) == 91);
    assert(reg(cpu, Reg::Eip) == Code + 2);
    check(cpu.Set(Reg::Ebx, 12345));
    if (observer.action == Stop) cpu.Stop();
    if (observer.action == Redirect) check(cpu.Set(Reg::Eip, Code + 6));
}
} // namespace

int main() {
    Cpu *engine = nullptr;
    check(CreateCpu(CpuBackend::Unicorn, engine));
    std::unique_ptr<Cpu> cpu(engine);
    check(cpu->Map(Code, 4096, Prot::All));
    check(cpu->Map(Data, 4096, Prot::Read | Prot::Write));
    // inc eax / inc ebx / mov [edx],eax / inc eax / inc eax / inc ebx
    const unsigned char program[] = {0x40, 0x43, 0x89, 0x02, 0x40, 0x40, 0x43};
    check(cpu->Write(Code, program, sizeof program));
    Observer observer{};
    check(cpu->WatchWrites(written, &observer));
    for (unsigned i = 0; i < 96; ++i) {
        observer.action = static_cast<Action>(i % 3);
        unsigned word = 0;
        check(cpu->Write(Data, &word, 4));
        check(cpu->Set(Reg::Eax, 31));
        check(cpu->Set(Reg::Ebx, 90));
        check(cpu->Set(Reg::Edx, Data));
        check(cpu->Run(Code, Code + sizeof program));
        check(cpu->Read(Data, &word, 4));
        assert(observer.calls == i + 1 && word == 32);
        assert(reg(*cpu, Reg::Eax) == (observer.action == Continue ? 34 : 32));
        assert(reg(*cpu, Reg::Ebx) == (observer.action == Stop ? 12345 : 12346));
        assert(reg(*cpu, Reg::Eip) == Code + (observer.action == Stop ? 2 : sizeof program));
    }
    cpu->UnwatchWrites();
    std::puts("TCI memory exits passed 96 register changes, stops and redirects");
}
