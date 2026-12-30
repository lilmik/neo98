// SPDX-License-Identifier: GPL-2.0-or-later
// The DirectDraw heap is a shared 64 MiB file-backed block. A FEX CPU
// needs both its guest window and direct view of these same bytes.
#include "cpu_check_android.h"
#include "../../../src/linux_shared_memory.h"
#include <cassert>
#include <cstring>
#include <vector>

using namespace X86;

static constexpr unsigned Page = 4096;
static constexpr unsigned HeapBytes = 64u << 20; // DirectDrawHal::HeapBytes
static constexpr unsigned Code = 0x10000, First = 0x10000000, Second = 0x20000000, Mixed = 0x30000000;
static constexpr unsigned RW = Prot::Read | Prot::Write;

static void Okay(unsigned error) { assert(error == CpuError::Ok); }

static size_t MapCount()
{
    FILE *file = fopen("/proc/self/maps", "r");
    if (!file)
    {
        perror("CPU VIDEO MAPPING: /proc/self/maps");
        abort();
    }
    size_t count = 0;
    for (int c; (c = fgetc(file)) != EOF;)
        if (c == '\n') ++count;
    assert(!ferror(file) && count);
    fclose(file);
    return count;
}

static void CheckGrowth(size_t baseline, const char *phase)
{
    const size_t count = MapCount();
    printf("CPU VIDEO MAPPING %s maps=%zu baseline=%zu\n", phase, count, baseline);
    fflush(stdout);
    assert(count < baseline + 256);
}

struct Region
{
    unsigned address, size, prot;
    void *host;
    bool operator==(const Region &) const = default;
};

static void CheckRegions(Cpu &cpu, unsigned base, unsigned size, const std::vector<Region> &expected)
{
    struct Collection
    {
        unsigned begin, end;
        std::vector<Region> regions;
    } result{base, base + size, {}};
    assert(cpu.Regions([](void *context, unsigned address, unsigned bytes, unsigned prot, void *host) {
        auto &out = *static_cast<Collection *>(context);
        if (address < out.end && address + bytes > out.begin)
            out.regions.push_back({address, bytes, prot, host});
    }, &result));
    assert(result.regions == expected);
}

struct SeenFault
{
    unsigned kind = 0, address = 0, count = 0;
};

static bool Fault(Cpu &, unsigned kind, unsigned address, unsigned, void *context)
{
    auto &seen = *static_cast<SeenFault *>(context);
    seen.kind = kind;
    seen.address = address;
    ++seen.count;
    return false;
}

// Run a guest MOV EAX,[address] or MOV [address],EAX. Cpu::Read and Write
// alone only test the direct host view and intentionally ignore guest rights.
static unsigned Access(Cpu &cpu, bool write, unsigned address, unsigned &eax)
{
    unsigned char instruction[5] = {static_cast<unsigned char>(write ? 0xa3 : 0xa1)};
    memcpy(instruction + 1, &address, 4);
    Okay(cpu.Write(Code, instruction, sizeof instruction));
    Okay(cpu.InvalidateCode(Code, Page));
    Okay(cpu.Set(Reg::Eax, eax));
    const unsigned error = cpu.Run(Code, Code + sizeof instruction, 100);
    Okay(cpu.Get(Reg::Eax, eax));
    return error;
}

static void GuestRead(Cpu &cpu, unsigned address, unsigned expected)
{
    unsigned value = 0;
    Okay(Access(cpu, false, address, value));
    assert(value == expected);
}

static void Refused(Cpu &cpu, SeenFault &seen, bool write, unsigned address, unsigned kind)
{
    seen = {};
    unsigned value = 0xdeadbeef;
    assert(CpuMemoryError(Access(cpu, write, address, value)));
    assert(seen.count == 1 && seen.kind == kind && seen.address == address);
}

static unsigned HostRead(const unsigned char *host)
{
    unsigned value;
    memcpy(&value, host, sizeof value);
    return value;
}

int main()
{
    Cpu *cpu = nullptr;
    Okay(CreateCpu(ProcessCpuBackend(), cpu));
    const unsigned native = getpagesize();
    assert(native == 4096 || native == 16384);
    SeenFault seen;
    Okay(cpu->SetFaultHook(Fault, &seen));
    Okay(cpu->Map(Code, Page, Prot::All));

    auto *host = static_cast<unsigned char *>(LinuxSharedMemory::Allocate(HeapBytes));
    assert(host && !(reinterpret_cast<uintptr_t>(host) % native));
    const size_t baseline = MapCount();
    Okay(cpu->MapHost(First, HeapBytes, RW, host));
    CheckGrowth(baseline, "first heap");
    Okay(cpu->MapHost(Second, HeapBytes, RW, host));
    CheckGrowth(baseline, "second heap");
    CheckRegions(*cpu, First, HeapBytes, {{First, HeapBytes, RW, host}});
    CheckRegions(*cpu, Second, HeapBytes, {{Second, HeapBytes, RW, host}});

    // Check both ends and an interior native-page boundary of the lease.
    for (unsigned offset : {0u, native, HeapBytes / 2, HeapBytes - 4})
    {
        const unsigned mark = 0x12345678 ^ offset;
        memcpy(host + offset, &mark, 4);
        GuestRead(*cpu, First + offset, mark);
        GuestRead(*cpu, Second + offset, mark);
        unsigned replacement = ~mark;
        Okay(Access(*cpu, true, First + offset, replacement));
        assert(HostRead(host + offset) == replacement);
        GuestRead(*cpu, Second + offset, replacement);
        unsigned direct = 0;
        Okay(cpu->Read(Second + offset, &direct, 4));
        assert(direct == replacement);
    }

    const unsigned ro = First + Page, none = ro + Page, gap = none + Page;
    Okay(cpu->Protect(ro, Page, Prot::Read));
    Okay(cpu->Protect(none, Page, Prot::None));
    CheckRegions(*cpu, First, HeapBytes, {{First, Page, RW, host}, {ro, Page, Prot::Read, host + Page},
                 {none, Page, Prot::None, host + 2 * Page}, {gap, HeapBytes - 3 * Page, RW, host + 3 * Page}});
    const unsigned ro_before = HostRead(host + Page), none_before = HostRead(host + 2 * Page);
    GuestRead(*cpu, ro, ro_before);
    Refused(*cpu, seen, true, ro, CpuFault::WriteProtected);
    Refused(*cpu, seen, false, none, CpuFault::ReadProtected);
    Refused(*cpu, seen, true, none, CpuFault::WriteProtected);
    assert(HostRead(host + Page) == ro_before && HostRead(host + 2 * Page) == none_before);
    unsigned mark = 0x76543210;
    Okay(Access(*cpu, true, gap, mark));
    assert(HostRead(host + 3 * Page) == mark);
    GuestRead(*cpu, Second + 3 * Page, mark);
    Okay(cpu->Protect(ro, 2 * Page, RW));

    // Unmapping one 4 KiB page may keep the neighbouring host-page aliases.
    Okay(cpu->Unmap(gap, Page));
    CheckRegions(*cpu, First, HeapBytes, {{First, 3 * Page, RW, host},
                 {gap + Page, HeapBytes - 4 * Page, RW, host + 4 * Page}});
    Refused(*cpu, seen, false, gap, CpuFault::ReadUnmapped);
    GuestRead(*cpu, Second + 3 * Page, mark);
    Okay(cpu->MapHost(gap, Page, RW, host + 3 * Page));
    GuestRead(*cpu, gap, mark);
    CheckRegions(*cpu, First, HeapBytes, {{First, HeapBytes, RW, host}});

    // A shared run with partial native pages at either end and private
    // neighbours must retain side-page contents across aliasing and removal.
    const unsigned tail = Mixed + Page + 2 * native;
    const unsigned private_mark = 0x87654321;
    const unsigned head_before = HostRead(host), tail_before = HostRead(host + Page + 2 * native);
    Okay(cpu->Map(Mixed, Page, RW));
    Okay(cpu->Write(Mixed, &private_mark, 4));
    Okay(cpu->MapHost(Mixed + Page, 2 * native, RW, host + Page));
    Okay(cpu->Map(tail, Page, RW));
    Okay(cpu->Write(tail, &private_mark, 4));
    CheckRegions(*cpu, Mixed, tail + Page - Mixed, {{Mixed, Page, RW, nullptr},
                 {Mixed + Page, 2 * native, RW, host + Page}, {tail, Page, RW, nullptr}});
    GuestRead(*cpu, Mixed, private_mark);
    GuestRead(*cpu, tail, private_mark);
    GuestRead(*cpu, Mixed + Page, HostRead(host + Page));
    assert(HostRead(host) == head_before && HostRead(host + Page + 2 * native) == tail_before);
    Okay(cpu->Unmap(Mixed + Page, 2 * native));
    GuestRead(*cpu, Mixed, private_mark);
    GuestRead(*cpu, tail, private_mark);
    Okay(cpu->MapHost(Mixed + Page, 2 * native, RW, host + Page));
    GuestRead(*cpu, Mixed, private_mark);
    GuestRead(*cpu, tail, private_mark);
    Okay(cpu->Unmap(Mixed, tail + Page - Mixed));
    CheckGrowth(baseline, "partial remaps");

    Okay(cpu->Unmap(Second, HeapBytes));
    GuestRead(*cpu, gap, mark);
    Refused(*cpu, seen, false, Second + 3 * Page, CpuFault::ReadUnmapped);
    Okay(cpu->Unmap(First, HeapBytes));
    CheckRegions(*cpu, First, HeapBytes, {});
    CheckRegions(*cpu, Second, HeapBytes, {});
    CheckGrowth(baseline, "released heaps");
    delete cpu;
    assert(LinuxSharedMemory::Free(host));
    printf("CPU VIDEO MAPPING PASS engine=fex page=%u heap=%u bytes\n", native, HeapBytes);
}
