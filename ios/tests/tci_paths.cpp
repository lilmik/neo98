// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise the boundaries where REP batching and indirect chaining must stop.
#include <unicorn/unicorn.h>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" void uc_neo98_budget(uc_engine *, int32_t);
extern "C" void uc_neo98_budget_hook(uc_engine *, uc_cb_hookcode_t, void *);

namespace {
constexpr unsigned Page = 4096, Code = 0x10000, Src = 0x20000, Dst = 0x30000;
constexpr unsigned Stack = Dst + 2 * Page, RW = UC_PROT_READ | UC_PROT_WRITE;
constexpr unsigned Move = Code, Fill = Code + 16, Copy = Code + 32;
constexpr unsigned Call = Code + 48, Prefix = 128, Target = Code + Page + Prefix;

void check(uc_err result) {
    if (result != UC_ERR_OK) {
        std::fprintf(stderr, "Unicorn error %s\n", uc_strerror(result));
        std::abort();
    }
}

void set(uc_engine *uc, int id, unsigned value) { check(uc_reg_write(uc, id, &value)); }
unsigned reg(uc_engine *uc, int id) {
    unsigned value;
    check(uc_reg_read(uc, id, &value));
    return value;
}
void setup(uc_engine *uc, unsigned src, unsigned dst, unsigned count) {
    set(uc, UC_X86_REG_ESI, src);
    set(uc, UC_X86_REG_EDI, dst);
    set(uc, UC_X86_REG_ECX, count);
}
void progress(uc_engine *uc, unsigned src, unsigned dst, unsigned remaining) {
    assert(reg(uc, UC_X86_REG_ESI) == src && reg(uc, UC_X86_REG_EDI) == dst);
    assert(reg(uc, UC_X86_REG_ECX) == remaining);
}
void run(uc_engine *uc, unsigned start, unsigned end) {
    check(uc_emu_start(uc, start, end, 0, 0));
    assert(reg(uc, UC_X86_REG_EIP) == end);
}

void fault(uc_engine *uc, unsigned pc, bool read) {
    // Only complete elements preceding the first protected page may commit.
    constexpr unsigned before = 79, count = 127;
    constexpr unsigned src = Src + Page - 4 * before, dst = Dst + Page - 4 * before;
    const unsigned page = (read ? Src : Dst) + Page;
    std::array<unsigned, count> input, output{};
    for (unsigned i = 0; i < count; ++i) input[i] = 0x13572468u + i;
    check(uc_mem_write(uc, src, input.data(), sizeof input));
    check(uc_mem_write(uc, dst, output.data(), sizeof output));
    check(uc_mem_protect(uc, page, Page, read ? UC_PROT_NONE : UC_PROT_READ));
    set(uc, UC_X86_REG_EAX, 0xabcdf012);
    if (pc == Fill) input.fill(0xabcdf012);
    setup(uc, src, dst, count);
    const auto result = uc_emu_start(uc, pc, pc + 2, 0, 0);
    assert(result == (read ? UC_ERR_READ_PROT : UC_ERR_WRITE_PROT));
    assert(reg(uc, UC_X86_REG_EIP) == pc);
    progress(uc, pc == Fill ? src : src + 4 * before, dst + 4 * before, count - before);
    check(uc_mem_read(uc, dst, output.data(), sizeof output));
    for (unsigned i = 0; i < count; ++i) assert(output[i] == (i < before ? input[i] : 0));
    check(uc_mem_protect(uc, page, Page, RW));
    run(uc, pc, pc + 2);
    progress(uc, pc == Fill ? src : src + 4 * count, dst + 4 * count, 0);
    check(uc_mem_read(uc, dst, output.data(), sizeof output));
    assert(input == output);
}

void unaligned(uc_engine *uc) {
    // Source and destination cross pages on different iterations, both
    // inside a dword. Check both guard bytes around the complete span.
    constexpr unsigned count = 263, src = Src + Page - 365, dst = Dst + Page - 178;
    std::array<unsigned char, count * 4 + 2> input{}, expected{}, actual{};
    for (unsigned i = 0; i < input.size(); ++i) input[i] = (i * 131u) ^ (i >> 3);
    check(uc_mem_write(uc, src - 1, input.data(), input.size()));
    for (auto op : {Move, Fill}) {
        actual.fill(0xcd);
        check(uc_mem_write(uc, dst - 1, actual.data(), actual.size()));
        expected = actual;
        const unsigned value = 0xf3927e05;
        set(uc, UC_X86_REG_EAX, value);
        if (op == Move) std::memcpy(expected.data() + 1, input.data() + 1, count * 4);
        else for (unsigned i = 0; i < count; ++i)
            std::memcpy(expected.data() + 1 + 4 * i, &value, 4);
        setup(uc, src, dst, count);
        run(uc, op, op + 2);
        progress(uc, op == Move ? src + count * 4 : src, dst + count * 4, 0);
        check(uc_mem_read(uc, dst - 1, actual.data(), actual.size()));
        assert(actual == expected);
    }
}

void overlap(uc_engine *uc) {
    // MOVS propagates earlier stores through an overlapping range. Neither
    // memcpy nor memmove implements this in general, in either direction.
    constexpr unsigned count = 191;
    std::array<unsigned char, count + 1> bytes;
    for (bool reverse : {false, true}) {
        for (unsigned i = 0; i <= count; ++i) bytes[i] = i;
        check(uc_mem_write(uc, Src, bytes.data(), bytes.size()));
        set(uc, UC_X86_REG_EFLAGS, reverse ? 0x447 : 0x47);
        setup(uc, reverse ? Src + count : Src, reverse ? Src + count - 1 : Src + 1, count);
        run(uc, Copy, Copy + 2);
        progress(uc, reverse ? Src : Src + count, reverse ? Src - 1 : Src + count + 1, 0);
        assert((reg(uc, UC_X86_REG_EFLAGS) & 0x445) == (reverse ? 0x445 : 0x45));
        check(uc_mem_read(uc, Src, bytes.data(), bytes.size()));
        for (auto value : bytes) assert(value == (reverse ? count : 0));
    }
    set(uc, UC_X86_REG_EFLAGS, 2);
    setup(uc, 0, 0, 0); // No access, even with unmapped addresses.
    run(uc, Copy, Copy + 2);
    progress(uc, 0, 0, 0);
}

void observe(uc_engine *, uc_mem_type type, uint64_t address, int size, int64_t, void *data) {
    auto &n = *static_cast<unsigned *>(data);
    assert(size == 1 && address == (type == UC_MEM_WRITE ? Dst : Src) + n);
    ++n;
}
void hooks(uc_engine *uc) {
    // Add each hook independently after translation and warming the TLB.
    constexpr unsigned count = 137;
    setup(uc, Src, Dst, count);
    run(uc, Copy, Copy + 2);
    for (auto what : {UC_HOOK_MEM_READ, UC_HOOK_MEM_READ_AFTER, UC_HOOK_MEM_WRITE}) {
        unsigned n = 0;
        uc_hook id;
        check(uc_hook_add(uc, &id, what, reinterpret_cast<void *>(observe), &n, Src, Dst + count));
        setup(uc, Src, Dst, count);
        run(uc, Copy, Copy + 2);
        assert(n == count);
        check(uc_hook_del(uc, id));
    }
    // The Unicorn instruction count uses a code hook, independently of the
    // Neo98 block budget. Translate a new site with that hook installed.
    constexpr unsigned site = Code + 64;
    const unsigned char program[] = {0xf3, 0xa4};
    check(uc_mem_write(uc, site, program, sizeof program));
    setup(uc, Src, Dst, count);
    check(uc_emu_start(uc, site, site + 2, 0, 35));
    assert(reg(uc, UC_X86_REG_EIP) == site);
    progress(uc, Src + 35, Dst + 35, count - 35);
    run(uc, site, site + 2);
    progress(uc, Src + count, Dst + count, 0);
}

void stop(uc_engine *uc, uint64_t pc, uint32_t, void *data) {
    *static_cast<unsigned *>(data) = pc;
    check(uc_emu_stop(uc));
}
void yield(uc_engine *uc, unsigned pc, unsigned end, unsigned budget, unsigned resume) {
    unsigned stopped = 0;
    uc_neo98_budget_hook(uc, stop, &stopped);
    uc_neo98_budget(uc, budget);
    check(uc_emu_start(uc, pc, end, 0, 0));
    assert(stopped == resume && reg(uc, UC_X86_REG_EIP) == resume);
    uc_neo98_budget_hook(uc, nullptr, nullptr);
    uc_neo98_budget(uc, 10000);
}

void protection(uc_engine *uc) {
    // Mirror the loader filling individual PE import slots in read-only
    // memory. Every host write must leave guest access rights unchanged.
    constexpr unsigned load = Code + 96, store = load + 16, base = 0x40000;
    const unsigned char read[] = {0x8b, 0x02}, write[] = {0x89, 0x02};
    check(uc_mem_write(uc, load, read, sizeof read));
    check(uc_mem_write(uc, store, write, sizeof write));
    check(uc_mem_map(uc, base, Page * 3, UC_PROT_READ));
    for (unsigned phase = 0; phase < 3; ++phase) {
        if (phase == 1) check(uc_mem_protect(uc, base + Page, Page, RW));
        if (phase == 2) {
            check(uc_mem_unmap(uc, base + Page, Page));
            check(uc_mem_map(uc, base + Page, Page, UC_PROT_READ));
        }
        for (unsigned i = 0; i < 96; ++i) {
            unsigned addr = base + (i % 3) * Page + 4 * i;
            unsigned value = 0x45001000 + 4 * i + phase;
            check(uc_mem_write(uc, addr, &value, sizeof value));
            set(uc, UC_X86_REG_EDX, addr);
            run(uc, load, load + sizeof read);
            assert(reg(uc, UC_X86_REG_EAX) == value);
            set(uc, UC_X86_REG_EAX, ~value);
            if (phase == 1 && i % 3 == 1) {
                run(uc, store, store + sizeof write);
                value = ~value;
            } else {
                assert(uc_emu_start(uc, store, store + sizeof write, 0, 0) == UC_ERR_WRITE_PROT);
                assert(reg(uc, UC_X86_REG_EIP) == store);
            }
            unsigned actual;
            check(uc_mem_read(uc, addr, &actual, sizeof actual));
            assert(actual == value);
        }
    }
    check(uc_mem_unmap(uc, base, Page * 3));
}

void calls(uc_engine *uc) {
    // Warm the indirect CALL and RET destinations. The return site then
    // jumps through EBX to the emulation exit, without executing past it.
    constexpr unsigned end = Call + 5;
    set(uc, UC_X86_REG_ESP, Stack);
    set(uc, UC_X86_REG_EBX, end);
    set(uc, UC_X86_REG_EAX, 40);
    set(uc, UC_X86_REG_ECX, 0);
    for (unsigned target : {Target, Target + Page, Target}) {
        set(uc, UC_X86_REG_EDX, target);
        run(uc, Call, end);
    }
    assert(reg(uc, UC_X86_REG_EAX) == 41 && reg(uc, UC_X86_REG_ECX) == 3);
    yield(uc, Call, end, 1, Target);
    assert(reg(uc, UC_X86_REG_ESP) == Stack - 4);
    yield(uc, Target, end, 1, Call + 2);
    assert(reg(uc, UC_X86_REG_ESP) == Stack && reg(uc, UC_X86_REG_EAX) == 42);
    run(uc, Call + 2, end);
    assert(reg(uc, UC_X86_REG_ECX) == 4);

    // Patch the already translated callee via guest MOVSB. The next CALL
    // must see DEC, even if the indirect destination was a cache hit. Start
    // well before the code, so the first scalar write won't invalidate it.
    std::array<unsigned char, 256> patch{};
    patch[Prefix] = 0x48;
    patch[Prefix + 1] = 0xc3;
    check(uc_mem_write(uc, Src, patch.data(), patch.size()));
    setup(uc, Src, Target - Prefix, patch.size());
    run(uc, Copy, Copy + 2);
    run(uc, Call, end);
    assert(reg(uc, UC_X86_REG_EAX) == 41 && reg(uc, UC_X86_REG_ESP) == Stack);

    // The call completes before the first instruction fetch faults. A
    // previously cached target must neither execute nor hide that fault.
    check(uc_mem_unmap(uc, Target - Prefix, Page));
    const auto result = uc_emu_start(uc, Call, end, 0, 0);
    assert(result == UC_ERR_FETCH_UNMAPPED);
    assert(reg(uc, UC_X86_REG_EIP) == Target && reg(uc, UC_X86_REG_ESP) == Stack - 4);
    assert(reg(uc, UC_X86_REG_EAX) == 41);
}
} // namespace

int main() {
    uc_engine *uc = nullptr;
    check(uc_open(UC_ARCH_X86, UC_MODE_32, &uc));
    check(uc_mem_map(uc, Code, 3 * Page, UC_PROT_ALL));
    check(uc_mem_map(uc, Src, 2 * Page, RW));
    check(uc_mem_map(uc, Dst, 2 * Page, RW));
    const unsigned char movs[] = {0xf3, 0xa5}, stos[] = {0xf3, 0xab}, copy[] = {0xf3, 0xa4};
    const unsigned char call[] = {0xff, 0xd2, 0x41, 0xff, 0xe3}; // call edx, inc ecx, jmp ebx
    const unsigned char inc[] = {0x40, 0xc3}, dec[] = {0x48, 0xc3};
    check(uc_mem_write(uc, Move, movs, sizeof movs));
    check(uc_mem_write(uc, Fill, stos, sizeof stos));
    check(uc_mem_write(uc, Copy, copy, sizeof copy));
    check(uc_mem_write(uc, Call, call, sizeof call));
    check(uc_mem_write(uc, Target, inc, sizeof inc));
    check(uc_mem_write(uc, Target + Page, dec, sizeof dec));
    fault(uc, Move, true);
    fault(uc, Move, false);
    fault(uc, Fill, false);
    unaligned(uc);
    overlap(uc);
    hooks(uc);
    setup(uc, Src, Dst, 137);
    yield(uc, Copy, Copy + 2, 59, Copy);
    progress(uc, Src + 59, Dst + 59, 137 - 59);
    run(uc, Copy, Copy + 2);
    progress(uc, Src + 137, Dst + 137, 0);
    protection(uc);
    calls(uc);
    check(uc_close(uc));
    std::puts("TCI REP and indirect path checks passed");
}
