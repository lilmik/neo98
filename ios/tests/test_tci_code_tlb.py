# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare the two virtual dirty-bit walks without a Win98 image or an iOS build."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'ios'), str(ROOT / 'tools')]
from dependencies import indexed_code_tlb


def function(source, signature):
    start = source.index(signature)
    return source[start:source.index('\n}', start) + 2]


class CodeTLB(unittest.TestCase):
    def test_indexed_walk(self):
        qemu = ROOT / 'third_party/unicorn/qemu'
        code = (qemu / 'accel/tcg/cputlb.c').read_text()
        access = (qemu / 'include/exec/cpu_ldst.h').read_text()
        walk = 'void tlb_reset_dirty_by_vaddr('
        source = '\n'.join([
            TYPES, function(access, 'static inline uintptr_t tlb_index('),
            function(access, 'static inline CPUTLBEntry *tlb_entry('),
            function(code, 'static inline size_t tlb_n_entries('),
            function(code, 'static void tlb_reset_dirty_range_by_vaddr_locked(')
                .replace('uintptr_t addr =', 'visits++; uintptr_t addr ='),
            function(code, walk).replace(walk, 'void reference('),
            function(indexed_code_tlb(code), walk), CHECK])
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'compare'
            subprocess.run(['cc', '-std=c11', '-O2', '-x', 'c', '-', '-o', binary],
                           input=source, text=True, check=True)
            subprocess.run([binary], check=True)


TYPES = """
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#include <string.h>
typedef uint64_t target_ulong;
enum { TARGET_PAGE_BITS=12, TARGET_PAGE_SIZE=4096, CPU_TLB_ENTRY_BITS=3,
       CPU_VTLB_SIZE=8, NB_MMU_MODES=3, TLB_INVALID_MASK=2048,
       TLB_MMIO=512, TLB_DISCARD_WRITE=64, TLB_NOTDIRTY=1024 };
#define TARGET_PAGE_MASK (~(target_ulong)4095)
#define env_tlb(env) (env)
typedef struct { target_ulong addr_write; } CPUTLBEntry;
typedef struct { uintptr_t mask; CPUTLBEntry table[256]; } CPUTLBDescFast;
typedef struct {
    CPUTLBDescFast f[NB_MMU_MODES];
    struct { CPUTLBEntry vtable[CPU_VTLB_SIZE]; } d[NB_MMU_MODES];
} CPUArchState;
typedef struct { struct uc_struct *uc; CPUArchState *env_ptr; } CPUState;
static unsigned visits;
"""

CHECK = """
int main(void) {
    const unsigned lengths[] = {0, 1, 4096, 4097, 8192, 8193, 65536};
    for (unsigned trial = 0; trial < 1024; ++trial) {
        CPUArchState initial = {0};
        target_ulong base = (target_ulong)(0xffff0 + trial % 16) << TARGET_PAGE_BITS;
        unsigned full = 0;
        for (int m = 0; m < NB_MMU_MODES; ++m) {
            unsigned n = 16u << (2*m);
            initial.f[m].mask = (n - 1) << CPU_TLB_ENTRY_BITS;
            full += n + CPU_VTLB_SIZE;
            for (unsigned i = 0; i < n; ++i) {
                target_ulong page = base + i * 4096;
                unsigned flags = ((trial / 16 + i) % 64) << 6;
                target_ulong alias = page + n * 4096;
                if (i < 8) initial.d[m].vtable[i].addr_write = (trial & 1 ? page : alias) | flags;
                tlb_entry(&initial, m, page)->addr_write = (trial & 1 ? alias : page) | flags;
            }
        }
        for (unsigned i = 0; i < sizeof lengths / sizeof *lengths; ++i)
        for (unsigned off = 0; off <= 1; ++off) {
            CPUArchState a = initial, b = initial;
            unsigned len = lengths[i];
            reference(&(CPUState){0, &a}, base + off, len);
            visits = 0;
            tlb_reset_dirty_by_vaddr(&(CPUState){0, &b}, base + off, len);
            assert(!memcmp(&a, &b, sizeof a));
            unsigned expected = !off && len && len <= 8192
                ? NB_MMU_MODES * (CPU_VTLB_SIZE + 1 + (len > 4096)) : full;
            assert(visits == expected);
        }
    }
}
"""


if __name__ == '__main__':
    unittest.main()
