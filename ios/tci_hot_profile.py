# SPDX-License-Identifier: GPL-2.0-or-later
"""Diagnostic-only handler and RAM counters for the actual threaded ARM64 loop."""
import re
from tci_variants import once


def instrument(code):
    start = code.index('    static const void *const handlers[N98_SLOTS')
    end = code.index('    };', start) + 6
    names = ['unknown']

    def entry(m):
        name = m[2]
        if name.startswith('ram_'):
            name = 'ram_predecoded'
        elif name.startswith('hot_'):
            name, index = name.rsplit('_', 1)
            if name in ('hot_ld', 'hot_st') and int(index) >= 4:
                name += '_spill'
        else:
            name = name[3:]
        if name not in names:
            names.append(name)
        return f'{m[1]} = {names.index(name)},'

    # Resolve labels to handler families once when preparing each block.
    table = re.sub(r'(\[\w+(?: \+ \d+)?\]) = &&n98_(\w+),', entry, code[start:end])
    if '&&' in table or len(names) > 255:
        raise ValueError('Unexpected ARM64 dispatcher')
    table = table.replace('const void *const handlers', 'const uint8_t family')
    code = once(code, '        int16_t offset = (int16_t)delta;', table + '''
        int16_t offset = (int16_t)delta;
        __atomic_store_n(&n98_id[(uint16_t)offset], family[n98_select(p, end)], __ATOMIC_RELAXED);''')
    code = once(code, '    if (!env) return (uintptr_t)handlers;',
                '    if (!env) return (uintptr_t)handlers;\n    unsigned previous = 0;')
    code = once(code, '    N98_PIN();', '    previous = n98_trace(previous, tb_ptr); N98_PIN();')
    code, n = re.subn(r'tb_ptr \+= 2; goto neo98_', 'tb_ptr += 2; previous = n98_trace(previous, tb_ptr); goto neo98_', code)
    if n < 10:
        raise ValueError('Missing predicted branches')
    code = re.sub(r'(if \(unlikely\(!ptr\)\) goto n98_op_qemu_(ld|st)_i64;)',
                  lambda m: m[1] + '\n            n98_access(n98_u64(tb_ptr + 2), ' +
                  ('true' if m[2] == 'st' else 'false') +
                  ', ptr); N98_HIT(n98_predecoded);', code)
    for store in ('true', 'false'):
        marker = f'ram = neo98_tci_ram(env, taddr, oi, {store});'
        if code.count(marker) != 2:
            raise ValueError('Unexpected guest memory layout')
        code = code.replace(marker, marker + f'\n            n98_access(oi, {store}, ram);')
    labels = ', '.join(f'"{s}"' for s in names)
    marker = '#define N98_FETCH(skip)'
    return once(code, marker, PROFILE.replace('@labels@', labels) + marker)


PROFILE = r'''
static const char *const n98_names[] = { @labels@ };
static uint8_t n98_id[65536];
static uint64_t n98_counts[256][256], n98_mem[2][256][2], n98_predecoded;
#define N98_HIT(x) __atomic_fetch_add(&(x), 1, __ATOMIC_RELAXED)
#define N98_TOTAL(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)

static __attribute__((noinline)) unsigned n98_trace(unsigned prev, const uint8_t *p)
{
    unsigned id = N98_TOTAL(n98_id[(uint16_t)n98_offset(p - 2)]);
    N98_HIT(n98_counts[prev][id]);
    return id;
}

static void n98_access(TCGMemOpIdx oi, bool store, void *ram)
{
    N98_HIT(n98_mem[store][oi < 255 ? oi : 255][ram != NULL]);
}

static void __attribute__((destructor)) n98_dump_hot(void)
{
    const char *path = getenv("NEO98_TCI_PROFILE");
    if (!path || !*path) return;
    FILE *out = fopen(path, "w");
    if (!out) return;
    uint64_t total = 0;
    const char *sep = "";
    fputs("{\"ops\":{", out);
    for (unsigned i = 0; i < ARRAY_SIZE(n98_names); i++) {
        uint64_t count = 0;
        for (unsigned j = 0; j < ARRAY_SIZE(n98_names); j++) count += N98_TOTAL(n98_counts[j][i]);
        if (!count) continue;
        fprintf(out, "%s\"%s\":%" PRIu64, sep, n98_names[i], count);
        sep = ",";
        total += count;
    }
    fprintf(out, "},\"total\":%" PRIu64 ",\"pairs\":{", total);
    sep = "";
    for (unsigned i = 1; i < ARRAY_SIZE(n98_names); i++) {
        for (unsigned j = 1; j < ARRAY_SIZE(n98_names); j++) {
            uint64_t count = N98_TOTAL(n98_counts[i][j]);
            if (!count) continue;
            fprintf(out, "%s\"%s %s\":%" PRIu64, sep, n98_names[i], n98_names[j], count);
            sep = ",";
        }
    }
    fprintf(out, "},\"predecoded\":%" PRIu64 ",\"ram\":[", N98_TOTAL(n98_predecoded));
    sep = "";
    for (unsigned w = 0; w < 2; ++w) {
        for (unsigned i = 0; i < 256; ++i) {
            uint64_t hit = N98_TOTAL(n98_mem[w][i][1]), slow = N98_TOTAL(n98_mem[w][i][0]);
            if (!hit && !slow) continue;
            fprintf(out, "%s{\"store\":%u,\"oi\":%u,\"hit\":%" PRIu64 ",\"slow\":%" PRIu64 "}",
                    sep, w, i, hit, slow);
            sep = ",";
        }
    }
    fputs("]}\n", out);
    fclose(out);
}
'''
