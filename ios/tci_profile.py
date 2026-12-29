# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional dynamic opcode counts for the mobile TCI diagnostic object only."""
import re


def instrument_paths(code):
    from tci_variants import once
    marker = '#include "exec/tb-hash.h"'
    return once(code, marker, marker + _PATH_COUNTERS)


_PATH_COUNTERS = r'''
#define N98_PATH_PROFILE
static uint64_t n98_attempts, n98_chained;
uint64_t n98_skipped, n98_copied, n98_filled;

static void __attribute__((destructor)) n98_write_paths(void)
{
    const char *path = getenv("NEO98_TCI_PROFILE");
    if (!path || !*path) return;
    FILE *out = fopen(path, "w");
    if (!out) return;
#define N98_COUNT(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
    fprintf(out, "{\"lookups\":%" PRIu64 ",\"chained\":%" PRIu64
            ",\"skipped_blocks\":%" PRIu64 ",\"copied_bytes\":%" PRIu64
            ",\"filled_bytes\":%" PRIu64 "}\n", N98_COUNT(n98_attempts),
            N98_COUNT(n98_chained), N98_COUNT(n98_skipped),
            N98_COUNT(n98_copied), N98_COUNT(n98_filled));
    fclose(out);
}
'''


def instrument(code: str, extra_ops=()) -> str:
    """Profile the patched interpreter, including its predicted successors."""
    counters = _COUNTERS
    if extra_ops:
        # Only the standalone fusion probe uses extra indices beyond NB_OPS.
        names = ''.join(f'    [INDEX_op_{op}] = "{op}",\n' for op in extra_ops)
        counters = counters.replace('NB_OPS', f'(NB_OPS + {len(extra_ops)})')
        counters = counters.replace('#undef DEF\n', '#undef DEF\n' + names)
    for marker, prefix in (
        ('/* Interpret pseudo code in tb. */', counters),
        ('    uintptr_t ret = 0;', '    unsigned history = 0;\n'),
        ('        switch (opc) {', '        history = n98_count(history, opc, false);\n'),
    ):
        if code.count(marker) != 1:
            raise ValueError(f'Unexpected TCI source around {marker!r}')
        code = code.replace(marker, prefix + marker)
    # A predicted successor skips the switch. Count at the jump, not at
    # the label shared with the regular case (including ext32u aliases).
    jumps = r'tb_ptr \+= 2; goto neo98_\w+;'
    code, count = re.subn(jumps, r'history = n98_count(history, *tb_ptr, true); \g<0>', code)
    if count < 10 or count != code.count('goto neo98_'):
        raise ValueError('Unrecognized direct TCI dispatch')
    return code


_COUNTERS = r'''
#include <stdio.h>
#include <stdlib.h>

// Generate the same opcode names as the exact Unicorn headers being built.
static const char *const n98_names[NB_OPS] = {
#define DEF(name, ...) [INDEX_op_##name] = #name,
#include "tcg/tcg-opc.h"
#undef DEF
};

// Only the diagnostic build pays for this. History is local to a single
// invocation of tcg_qemu_tb_exec so reentry cannot splice two sequences.
// Process-wide counters are atomic even if two CPUs run concurrently.
static uint64_t n98_ops[NB_OPS], n98_pairs[NB_OPS][NB_OPS], n98_direct, n98_missing;
enum { N98_SLOTS = 32768 };
static struct { unsigned key; uint64_t hits; } n98_triples[N98_SLOTS];
#define N98_INC(x) __atomic_fetch_add(&(x), 1, __ATOMIC_RELAXED)
#define N98_GET(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)

static inline void n98_triple(unsigned key)
{
    unsigned slot = (key * 2654435761u) >> 17;
    for (unsigned i = 0; i < 16; ++i, slot = (slot + 1) % N98_SLOTS) {
        unsigned seen = N98_GET(n98_triples[slot].key);
        if (!seen && __atomic_compare_exchange_n(&n98_triples[slot].key, &seen, key,
                                                 false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            seen = key;
        if (seen == key) {
            N98_INC(n98_triples[slot].hits);
            return;
        }
    }
    N98_INC(n98_missing);
}

static inline unsigned n98_count(unsigned history, unsigned op, bool direct)
{
    _Static_assert(INDEX_op_discard == 0 && NB_OPS <= 256, "zero marks empty history");
    N98_INC(n98_ops[op]);
    if (direct) N98_INC(n98_direct);
    // Count these operations individually, but exclude them from fusion
    // candidates. Even a not-taken branch ends the sequence.
    switch (op) {
    case INDEX_op_call: case INDEX_op_br: case INDEX_op_brcond_i32:
    case INDEX_op_brcond2_i32: case INDEX_op_brcond_i64:
    case INDEX_op_exit_tb: case INDEX_op_goto_tb: case INDEX_op_goto_ptr:
    case INDEX_op_neo98_check: case INDEX_op_neo98_mem_exit: case INDEX_op_mb:
    case INDEX_op_qemu_ld_i32: case INDEX_op_qemu_ld_i64:
    case INDEX_op_qemu_st_i32: case INDEX_op_qemu_st_i64:
        return 0;
    }
    if (history) N98_INC(n98_pairs[history & 255][op]);
    unsigned next = (history << 8) | op;
    if (history >> 8) n98_triple(next);
    return next & 0xffff;
}

static void __attribute__((destructor)) n98_write_counts(void)
{
    const char *path = getenv("NEO98_TCI_PROFILE");
    if (!path || !*path) return;
    FILE *out = fopen(path, "w");
    if (!out) return;
    uint64_t total = 0;
    fputs("{\"ops\":{", out);
    for (unsigned i = 0; i < NB_OPS; ++i) {
        uint64_t n = N98_GET(n98_ops[i]);
        if (n) fprintf(out, "%s\"%s\":%" PRIu64, total ? "," : "", n98_names[i], n);
        total += n;
    }
    fprintf(out, "},\"total\":%" PRIu64 ",\"direct\":%" PRIu64 ",\"pairs\":{",
            total, N98_GET(n98_direct));
    const char *separator = "";
    for (unsigned i = 0; i < NB_OPS; ++i) {
        for (unsigned j = 0; j < NB_OPS; ++j) {
            uint64_t n = N98_GET(n98_pairs[i][j]);
            if (!n) continue;
            fprintf(out, "%s\"%s %s\":%" PRIu64, separator, n98_names[i], n98_names[j], n);
            separator = ",";
        }
    }
    fputs("},\"triples\":{", out);
    separator = "";
    for (unsigned i = 0; i < N98_SLOTS; ++i) {
        unsigned key = N98_GET(n98_triples[i].key);
        uint64_t n = N98_GET(n98_triples[i].hits);
        if (!n) continue;
        fprintf(out, "%s\"%s %s %s\":%" PRIu64, separator, n98_names[key >> 16],
                n98_names[(key >> 8) & 255], n98_names[key & 255], n);
        separator = ",";
    }
    fprintf(out, "},\"missing_triples\":%" PRIu64 "}\n", N98_GET(n98_missing));
    fclose(out);
}
#undef N98_GET
#undef N98_INC
'''
