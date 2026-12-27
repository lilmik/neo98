// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise many small runs with nonuniform rights and real x86 reads.
#include <unicorn/unicorn.h>
#include <dlfcn.h>
#include <vector>
#include <cstdint>
#include <chrono>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <cstdlib>

constexpr unsigned Count = 384, Page = 4096, Program = 0x1000;
static unsigned Address(unsigned i) { return 0x180000 + i * 5 * Page; }
static unsigned Pages(unsigned i) { return 1 + i % 4; }

int main()
{
    using Batch = void (*)(uc_engine *, int);
    auto batch = reinterpret_cast<Batch>(dlsym(RTLD_DEFAULT, "uc_neo98_mirror"));
    assert(batch);
    auto okay = [](uc_err status) { assert(status == UC_ERR_OK); };
    auto *store = static_cast<uint8_t *>(aligned_alloc(Page, Count * 5 * Page));
    assert(store);
    std::vector<unsigned char> code;
    for (unsigned i = 0; i < Count; ++i) {
        // ADD EAX, [absolute guest address], once per block.
        unsigned address = Address(i) + Pages(i) * Page - 4;
        code.push_back(3); code.push_back(5);
        for (unsigned n = 0; n < 4; ++n) code.push_back(address >> (8 * n));
    }
    for (unsigned run : {0, 1, 1, 0}) {
        uc_engine *cpu = nullptr;
        okay(uc_open(UC_ARCH_X86, UC_MODE_32, &cpu));
        okay(uc_mem_map(cpu, Program, Page, UC_PROT_ALL));
        okay(uc_mem_write(cpu, Program, code.data(), code.size()));
        uint32_t expected = 0;
        auto map = [&](unsigned i, unsigned tag) {
            const unsigned bytes = Page * Pages(i);
            uint8_t *p = store + i * 5 * Page;
            uint32_t value = (i + 100) ^ tag;
            memcpy(p + bytes - 4, &value, 4);
            okay(uc_mem_map_ptr(cpu, Address(i), bytes, i % 2 ? UC_PROT_READ : UC_PROT_ALL, p));
            expected += value;
        };
        auto verify = [&] {
            uint32_t value = 0;
            okay(uc_reg_write(cpu, UC_X86_REG_EAX, &value));
            okay(uc_emu_start(cpu, Program, Program + code.size(), 0, Count + 10));
            okay(uc_reg_read(cpu, UC_X86_REG_EAX, &value));
            assert(value == expected);
            for (unsigned i = 0; i < Count; ++i) {
                okay(uc_mem_read(cpu, Address(i) + Pages(i) * Page - 4, &value, 4));
                assert(uc_mem_read(cpu, Address(i) + Pages(i) * Page, &value, 4) == UC_ERR_READ_UNMAPPED);
            }
        };
        using Clock = std::chrono::steady_clock;
        auto start = Clock::now();
        if (run) batch(cpu, 1);
        for (unsigned i = 0; i < Count; ++i) map(i, 0);
        assert(uc_mem_map_ptr(cpu, Address(0), Page, UC_PROT_READ, store) == UC_ERR_MAP);
        if (run) batch(cpu, 0);
        double initial = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        verify();
        for (unsigned i = 0; i < Count; i += 13) {
            okay(uc_mem_unmap(cpu, Address(i), Pages(i) * Page));
            expected -= i + 100;
        }
        start = Clock::now();
        if (run) batch(cpu, 1);
        for (unsigned i = 0; i < Count; i += 13) map(i, 0x31415926);
        if (run) batch(cpu, 0);
        double repeat = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        verify();
        uc_mem_region *regions = nullptr;
        uint32_t n = 0;
        okay(uc_mem_regions(cpu, &regions, &n));
        assert(n == Count + 1);
        for (unsigned i = 0; i < Count; ++i) {
            assert(regions[i+1].begin == Address(i));
            assert(regions[i+1].perms == (i % 2 ? UC_PROT_READ : UC_PROT_ALL));
        }
        okay(uc_free(regions));
        okay(uc_close(cpu));
        printf("BATCH %u OK, initial %.3f ms, remap %.3f ms\n", run, initial, repeat);
    }
    free(store);
}
