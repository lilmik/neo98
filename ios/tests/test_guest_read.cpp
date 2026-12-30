// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise the mobile native API readers with a real Unicorn address space.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
// Set up a process without loading a guest executable or starting USER.
#define private public
#include "x86_app.h"
#undef private

using namespace X86;
constexpr unsigned Page = 4096, First = 0x20000, Second = First + Page;
constexpr unsigned Last = 0xfffff000u;

int main()
{
    auto app = std::make_unique<Application>(nullptr);
    assert(CreateCpu(CpuBackend::Unicorn, app->cpu) == CpuError::Ok);
    app->state = Application::Running;
    assert(app->Map(First, Page, Prot::Read | Prot::Write));
    assert(app->Map(Second, Page, Prot::Read | Prot::Write));
    const char payload[] = "edge";
    assert(app->Store(Second - sizeof payload, payload, sizeof payload));
    assert(app->Protect(Second, Page, Prot::None));
    assert(app->cpu->ReadSpan(Second - sizeof payload, sizeof payload));
    assert(!app->cpu->ReadSpan(Second, 1));
    // A NUL in the final byte ends the string without reading the next page.
    assert(std::strcmp(app->ReadString(Second - sizeof payload), payload) == 0);
    assert(app->state == Application::Running);
    char out[sizeof payload]{};
    assert(app->ReadChecked(Second - sizeof payload, out, sizeof out));
    assert(std::memcmp(out, payload, sizeof out) == 0);

    assert(app->Protect(Second, Page, Prot::Read | Prot::Write));
    assert(app->Store(Second - 2, payload, sizeof payload));
    assert(app->Protect(Second, Page, Prot::Read));
    assert(!app->cpu->ReadSpan(Second - 2, sizeof payload));
    assert(std::strcmp(app->ReadString(Second - 2), payload) == 0);
    assert(app->ReadChecked(Second - 2, out, sizeof out));
    assert(std::memcmp(out, payload, sizeof out) == 0);

    // An active hook disables spans, including on a guest read-only page.
    assert(app->cpu->WatchWrites([](Cpu &, unsigned, unsigned, void *) {}, nullptr) == CpuError::Ok);
    assert(!app->cpu->ReadSpan(Second, sizeof payload - 2));
    assert(std::strcmp(app->ReadString(Second), payload + 2) == 0);
    assert(app->ReadChecked(Second, out, sizeof payload - 2));
    assert(std::memcmp(out, payload + 2, sizeof payload - 2) == 0);
    app->cpu->UnwatchWrites();
    assert(app->state == Application::Running);

    assert(app->Protect(Second, Page, Prot::None));
    std::memset(out, 0x55, sizeof out);
    const char unchanged[] = {0x55, 0x55, 0x55, 0x55, 0x55};
    assert(!app->ReadChecked(Second - 2, out, sizeof out));
    assert(std::memcmp(out, unchanged, sizeof out) == 0);
    assert(app->state == Application::Failed);
    app->state = Application::Running;
    assert(std::strcmp(app->ReadString(Second - 2), "ed") == 0);
    assert(app->state == Application::Failed);
    app->state = Application::Running;
    assert(*app->ReadString(Second) == 0);
    assert(app->state == Application::Failed);

    // Build real storage on both sides of the 32-bit address boundary.
    app->state = Application::Running;
    assert(app->Map(Last, Page, Prot::Read | Prot::Write));
    assert(app->Map(0, Page, Prot::Read | Prot::Write));
    assert(app->Store(0, payload, sizeof payload));
    assert(app->Store(0xffffffffu, "X", 1));
    assert(!app->ReadChecked(0xffffffffu, out, sizeof out));
    assert(std::memcmp(out, unchanged, sizeof out) == 0);
    assert(app->state == Application::Failed);
    app->state = Application::Running;
    assert(std::strcmp(app->ReadString(0xffffffffu), "X") == 0);
    assert(app->state == Application::Failed);
    assert(std::strstr(app->Error(), "overflow"));
    std::puts("mobile guest reads: page boundaries, fallback, permissions and overflow passed");
}
