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
constexpr unsigned Code = 0x10000, Data = 0x20000;
using Page = std::array<unsigned short, 2048>;
static_assert(sizeof(Page) == 4096);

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

struct Work {
    const char *name;
    const unsigned char *program;
    unsigned bytes, iterations;
};
constexpr Work workloads[] = {
    {"branch", branch, sizeof branch, 1000000},
    {"memory", memory, sizeof memory, 600000},
    {"alu", alu, sizeof alu, 750000},
    {"pixels", pixels, sizeof pixels, 400000},
    {"x87", x87, sizeof x87, 450000},
};

void check(unsigned status) {
    if (status != CpuError::Ok) {
        std::fprintf(stderr, "CPU failure %u\n", status);
        std::exit(1);
    }
}

void run(Cpu &cpu, const Work &work, unsigned pc, unsigned count, bool timed) {
    Page expected{};
    if (work.program == pixels) {
        // 16-bit source with transparent gaps, followed by the destination.
        expected.fill(0xffff);
        for (unsigned i = 0; i < 1024; ++i)
            expected[i] = i % 5 ? static_cast<unsigned short>(i * 173 + 31) : 0;
    }
    check(cpu.Write(Data, expected.data(), sizeof expected));
    check(cpu.Set(Reg::Eax, 0));
    check(cpu.Set(Reg::Ebx, 0));
    check(cpu.Set(Reg::Ecx, count));
    check(cpu.Set(Reg::Edx, Data));
    cpu.Budget(3 * count + 16);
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
    Page actual;
    check(cpu.Read(Data, actual.data(), sizeof actual));
    if (actual != expected || reg(Reg::Eip) != pc + work.bytes || reg(Reg::Ecx) ||
        reg(Reg::Eax) != a || reg(Reg::Ebx) != b || !(reg(Reg::Eflags) & 0x40)) {
        std::fprintf(stderr, "%s result mismatch after %u iterations\n", work.name, count);
        std::exit(1);
    }
    if (timed) {
        unsigned checksum = a ^ b;
        for (unsigned word : actual) checksum = checksum * 31u + word;
        std::printf("{\"name\":\"%s\",\"iterations\":%u,\"cpu_ns\":%llu,\"wall_ns\":%llu,\"checksum\":%u}\n",
                    work.name, count, static_cast<unsigned long long>(threadNs),
                    static_cast<unsigned long long>(wallNs), checksum);
    }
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
    check(cpu->Map(Data, 4096, Prot::Read | Prot::Write));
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
        run(*cpu, work, pc, 4096, false);
        run(*cpu, work, pc, work.iterations * scale, true);
        pc += 64;
    }
}
