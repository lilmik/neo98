// SPDX-License-Identifier: GPL-2.0-or-later
// Warm each translated loop once, then time one Run. The caller alternates
// executables to keep instrumented and uninstrumented results separate.
#include "x86_cpu.h"
#include <array>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>

using namespace X86;
namespace {
constexpr unsigned Code = 0x10000, Data = 0x20000, Page = 4096;
constexpr unsigned Span = 2 * Page; // REP source, then equally sized destination
using Image = std::array<unsigned short, Span>;
static_assert(sizeof(Image) == 2 * Span);

// inc eax / dec ecx / jnz
constexpr unsigned char branch[] = {0x40, 0x49, 0x75, 0xfc};
// mov eax, [edx] / inc eax / mov [edx], eax / dec ecx / jnz
constexpr unsigned char memory[] = {0x8b, 0x02, 0x40, 0x89, 0x02, 0x49, 0x75, 0xf8};
constexpr unsigned char alu[] = {
    0x01, 0xc8,             // add eax, ecx
    0x83, 0xd3, 0x00,       // adc ebx, 0
    0xc1, 0xc0, 0x05,       // rol eax, 5
    0x31, 0xd8,             // xor eax, ebx
    0x49, 0x75, 0xf3,       // dec ecx / jnz
};
constexpr unsigned char pixels[] = {
    0x89, 0xce,                         // mov esi, ecx
    0x81, 0xe6, 0xff, 0x03, 0, 0,       // and esi, 1023
    0x0f, 0xb7, 0x3c, 0x72,             // movzx edi, word [edx + esi*2]
    0x85, 0xff, 0x74, 0x0a,             // test edi, edi / jz skip
    0x01, 0xf8,                         // add eax, edi
    0x66, 0x89, 0x84, 0x72, 0, 8, 0, 0, // mov [edx + esi*2 + 2048], ax
    0x49, 0x75, 0xe3,                   // skip: dec ecx / jnz
};
constexpr unsigned char x87[] = {
    0xdb, 0xe3, 0xd9, 0xee, // fninit / fldz
    0xd9, 0xe8, 0xde, 0xc1, // fld1 / faddp st(1), st(0)
    0x49, 0x75, 0xf9,       // dec ecx / jnz
    0xdb, 0x1a,             // fistp dword [edx]
};

// Reset the string registers for every transfer. The byte operations copy
// or fill a short row, the dword operations span two complete guest pages.
template<unsigned char Op>
constexpr unsigned char repeated[] = {
    0xfc,                           // cld
    0x89, 0xd6,                     // loop: mov esi, edx
    0x8d, 0xba, 0, 0x20, 0, 0,      // lea edi, [edx + 8192]
    0x89, 0xe9,                     // mov ecx, ebp
    0x40,                           // inc eax (vary fill data)
    0xf3, Op,                       // rep movsb/movsd/stosb/stosd
    0x4b, 0x75, 0xf0,               // dec ebx / jnz loop
};
static_assert(Span == 8192);
constexpr unsigned char callRet[] = {
    0xe8, 5, 0, 0, 0,               // loop: call outer
    0x49, 0x75, 0xf8,               // dec ecx / jnz loop
    0xeb, 10,                       // jmp end
    0xe8, 2, 0, 0, 0,               // outer: call inner
    0x43, 0xc3,                     // inc ebx / ret
    0x01, 0xc8, 0xc3,               // inner: add eax, ecx / ret
};
constexpr unsigned char indirect[] = {
    0x87, 0xfe, 0xff, 0xe6,         // loop: xchg esi, edi / jmp esi
    0x01, 0xc8, 0xeb, 1,            // first: add eax, ecx / jmp next
    0x43,                           // second: inc ebx
    0x49, 0x75, 0xf4,               // next: dec ecx / jnz loop
};
constexpr unsigned char subtract[] = {
    0x29, 0xc8,                     // sub eax, ecx
    0x83, 0xd3, 0,                  // adc ebx, 0 (count borrows)
    0x83, 0xe8, 7,                  // sub eax, 7
    0x83, 0xd3, 0,                  // adc ebx, 0
    0x49, 0x75, 0xf2,               // dec ecx / jnz
};

struct Work {
    const char *name;
    const unsigned char *program;
    unsigned bytes, iterations;
    unsigned elements = 0;
};
constexpr Work workloads[] = {
    {"branch", branch, sizeof branch, 1000000},
    {"memory", memory, sizeof memory, 600000},
    {"alu", alu, sizeof alu, 750000},
    {"pixels", pixels, sizeof pixels, 400000},
    {"x87", x87, sizeof x87, 450000},
    {"movsb", repeated<0xa4>, sizeof repeated<0xa4>, 16384, 64},
    {"movsd", repeated<0xa5>, sizeof repeated<0xa5>, 512, Span / 4},
    {"stosb", repeated<0xaa>, sizeof repeated<0xaa>, 16384, 64},
    {"stosd", repeated<0xab>, sizeof repeated<0xab>, 512, Span / 4},
    {"call_ret", callRet, sizeof callRet, 100000},
    {"indirect", indirect, sizeof indirect, 300000},
    {"subtract", subtract, sizeof subtract, 400000},
};

void check(unsigned status) {
    if (status != CpuError::Ok) {
        std::fprintf(stderr, "CPU failure %u\n", status);
        std::exit(1);
    }
}

void run(Cpu &cpu, const Work &work, unsigned pc, unsigned count, bool timed) {
    Image expected{};
    const unsigned bytes = work.elements ? sizeof expected : Page;
    if (work.elements) {
        expected.fill(0xdead);
        for (unsigned i = 0; i < Span / 2; ++i)
            expected[i] = static_cast<unsigned short>(i * 173 + 31);
        check(cpu.Set(Reg::Ebp, work.elements));
    }
    if (work.program == callRet) check(cpu.Set(Reg::Esp, Data + Page));
    if (work.program == indirect) {
        check(cpu.Set(Reg::Esi, pc + 8));
        check(cpu.Set(Reg::Edi, pc + 4));
    }
    if (work.program == pixels) {
        // 16-bit source with transparent gaps, followed by the destination.
        expected.fill(0xffff);
        for (unsigned i = 0; i < 1024; ++i)
            expected[i] = i % 5 ? static_cast<unsigned short>(i * 173 + 31) : 0;
    }
    check(cpu.Write(Data, expected.data(), bytes));
    constexpr unsigned fillSeed = 0x12345678;
    check(cpu.Set(Reg::Eax, work.elements ? fillSeed : 0));
    check(cpu.Set(Reg::Ebx, work.elements ? count : 0));
    check(cpu.Set(Reg::Ecx, count));
    check(cpu.Set(Reg::Edx, Data));
    // Also allow the scalar interpreter to consume one block per element.
    const unsigned blocks = work.elements || work.program == callRet ? work.elements + 8 : 3;
    cpu.Budget(blocks * count + 16);
    const auto wall = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    const auto start = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
    const auto result = cpu.Run(pc, pc + work.bytes);
    const auto threadNs = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - start;
    const auto wallNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - wall;
    check(result);

    // Reference computations and all checks are outside the timed interval.
    unsigned a = 0, b = 0;
    if (work.program == branch || work.program == memory) a = count;
    if (work.program == memory || work.program == x87)
        std::memcpy(expected.data(), &count, sizeof count);
    if (work.program == alu) {
        for (unsigned i = count; i; --i) {
            a += i;
            b += a < i;
            a = ((a << 5) | (a >> 27)) ^ b;
        }
    }
    if (work.program == subtract) {
        for (unsigned i = count; i; --i) {
            b += a < i;
            a -= i;
            b += a < 7;
            a -= 7;
        }
    }
    if (work.program == pixels) {
        for (unsigned i = count; i; --i) {
            const unsigned index = i & 1023;
            if (expected[index]) {
                a += expected[index];
                expected[1024 + index] = static_cast<unsigned short>(a);
            }
        }
    }
    auto reg = [&](int id) {
        unsigned value;
        check(cpu.Get(id, value));
        return value;
    };
    bool registers = true;
    if (work.elements) {
        const bool fill = work.program == repeated<0xaa> || work.program == repeated<0xab>;
        const bool dwords = work.program == repeated<0xa5> || work.program == repeated<0xab>;
        const unsigned length = work.elements * (dwords ? 4 : 1);
        auto dest = expected.data() + Span / 2;
        a = fillSeed + count;
        if (!fill) std::memcpy(dest, expected.data(), length);
        else if (!dwords) std::memset(dest, a & 255, length);
        else {
            for (unsigned i = 0; i < work.elements; ++i)
                std::memcpy(dest + i * 2, &a, 4);
        }
        registers = reg(Reg::Esi) == Data + (fill ? 0 : length) &&
                    reg(Reg::Edi) == Data + Span + length;
    }
    if (work.program == callRet) {
        a = static_cast<unsigned>((count + 1ULL) * count / 2);
        b = count;
        const unsigned returns[] = {pc + 15, pc + 5};
        auto stack = reinterpret_cast<unsigned char *>(expected.data()) + Page;
        std::memcpy(stack - sizeof returns, returns, sizeof returns);
        registers = reg(Reg::Esp) == Data + Page;
    }
    if (work.program == indirect) {
        // ECX counts down, so the first target adds count, count-2, ...
        a = ((count + 1) / 2) * (count / 2 + 1);
        b = count / 2;
        registers = reg(Reg::Esi) == pc + (count % 2 ? 4 : 8) &&
                    reg(Reg::Edi) == pc + (count % 2 ? 8 : 4);
    }
    Image actual;
    check(cpu.Read(Data, actual.data(), bytes));
    if (!registers || std::memcmp(actual.data(), expected.data(), bytes) ||
        reg(Reg::Eip) != pc + work.bytes || reg(Reg::Ecx) ||
        reg(Reg::Eax) != a || reg(Reg::Ebx) != b || !(reg(Reg::Eflags) & 0x40)) {
        std::fprintf(stderr, "%s result mismatch after %u iterations\n", work.name, count);
        std::exit(1);
    }
    if (timed) {
        unsigned checksum = a ^ b;
        for (unsigned i = 0; i < bytes / 2; ++i) checksum = checksum * 31u + actual[i];
        std::printf("{\"name\":\"%s\",\"iterations\":%u,\"cpu_ns\":%llu,\"wall_ns\":%llu,\"checksum\":%u}\n",
                    work.name, count, static_cast<unsigned long long>(threadNs),
                    static_cast<unsigned long long>(wallNs), checksum);
    }
}

// The PE loader uses host writes for import addresses on read-only pages.
// Keep this separate from guest instruction throughput and the loop means.
void importSlots(Cpu &cpu, unsigned scale) {
    constexpr unsigned Base = 0x100000, Regions = 96, Slots = Page / 4;
    static_assert(sizeof(unsigned) == 4);
    for (unsigned i = 0; i < Regions; ++i)
        check(cpu.Map(Base + 2 * Page * i, Page, Prot::Read));
    const unsigned address = Base + Page * Regions;
    const unsigned iterations = Slots * scale;
    unsigned value = 0;
    check(cpu.Write(address, &value, sizeof value));
    const auto wall = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    const auto start = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
    for (unsigned i = 0; i < iterations; ++i) {
        value = 0x400000 + i * 16;
        check(cpu.Write(address + 4 * (i % Slots), &value, sizeof value));
    }
    const auto threadNs = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - start;
    const auto wallNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - wall;
    std::array<unsigned, Slots> actual;
    check(cpu.Read(address, actual.data(), Page));
    unsigned checksum = 0;
    for (unsigned i = 0; i < Slots; ++i) {
        if (actual[i] != 0x400000 + (iterations - Slots + i) * 16) {
            std::fprintf(stderr, "Import slot %u mismatch\n", i);
            std::exit(1);
        }
        checksum = 31 * checksum + actual[i];
    }
    std::printf("{\"name\":\"imports\",\"iterations\":%u,\"cpu_ns\":%llu,\"wall_ns\":%llu,\"checksum\":%u}\n",
                iterations, static_cast<unsigned long long>(threadNs),
                static_cast<unsigned long long>(wallNs), checksum);
}
} // namespace

int main(int argc, char **argv) {
    unsigned scale = 1;
    if (argc > 1) {
        const auto end = argv[1] + std::strlen(argv[1]);
        const auto parsed = std::from_chars(argv[1], end, scale);
        if (argc != 2 || parsed.ec != std::errc{} || parsed.ptr != end || !scale || scale > 100) {
            std::fprintf(stderr, "usage: %s [scale 1..100]\n", argv[0]);
            return 2;
        }
    }
    Cpu *engine = nullptr;
    check(CreateCpu(CpuBackend::Unicorn, engine));
    std::unique_ptr<Cpu> cpu(engine);
    check(cpu->Map(Code, 4096, Prot::All));
    check(cpu->Map(Data, sizeof(Image), Prot::Read | Prot::Write));
    bool counted = true;
    check(cpu->SetBudgetHook([](Cpu &, unsigned pc, void *) {
        std::fprintf(stderr, "Unexpected block budget stop at %x\n", pc);
        std::exit(1);
    }, nullptr, counted));
    if (!counted) {
        std::fprintf(stderr, "A counting CPU is required\n");
        return 1;
    }
    unsigned pc = Code;
    for (const auto &work : workloads) {
        check(cpu->Write(pc, work.program, work.bytes));
        run(*cpu, work, pc, work.elements ? 16 : 4096, false);
        run(*cpu, work, pc, work.iterations * scale, true);
        pc += 64;
    }
    importSlots(*cpu, scale);
}
