# SPDX-License-Identifier: GPL-2.0-or-later
"""ARM64 experiments on the existing fused direct-threaded interpreter.

All handlers are compiled into the executable. Only the original two-byte
threaded displacement is stored in the translation block.
"""
import re
from tci_variants import once


# Clang owns the final indirect branch (and hence the actual label set). In
# fixed-width handlers schedule the displacement fetch before the payload.
_ASM_DISPATCH = r'''
#define N98_FETCH(skip) \
    uintptr_t n98_target; \
    __asm__ volatile ("ldursh %0, [%1, #" #skip "]\n\t" \
                      "add %0, %2, %0" \
                      : "=&r"(n98_target) \
                      : "r"(tb_ptr), "r"(&&n98_op_exit_tb) : "memory")
'''
_C_DISPATCH = r'''
#define N98_FETCH(skip) \
    uintptr_t n98_target = (uintptr_t)&&n98_op_exit_tb + n98_offset(tb_ptr + (skip))
'''
_DISPATCH = r'''
#define N98_JUMP(skip) do { \
    tb_ptr += (skip) + 2; \
    N98_PIN(); \
    goto *(void *)n98_target; \
} while (0)
#define N98_NEXT() do { N98_FETCH(0); N98_JUMP(0); } while (0)
'''

# The register variables have invocation-local lifetime, including during
# recursive CPU runs. Force the same callee-saved allocation at each branch.
_CACHE = r'''
_Static_assert(TCG_TARGET_NB_REGS == 16 && TCG_AREG0 == 14 && TCG_REG_CALL_STACK == 15,
               "changed TCI register layout");
#define N98_PIN() __asm__ volatile ("" : "+r"(h0), "+r"(h1), "+r"(h2), "+r"(h3))
#define N98_SPILL() do { \
    regs[0] = h0; regs[1] = h1; regs[2] = h2; regs[3] = h3; \
} while (0)
#define N98_RELOAD() do { \
    h0 = regs[0]; h1 = regs[1]; h2 = regs[2]; h3 = regs[3]; \
} while (0)
#define N98_RESUME() do { N98_RELOAD(); N98_NEXT(); } while (0)

static inline void n98_store(uintptr_t address, uint64_t value, size_t width)
{
    // ARM64 Apple targets are little endian. The byte count selects the
    // low bits even for unaligned CPU fields and stack spill slots.
    memcpy((void *)address, &value, width);
}

static inline uint32_t n98_u32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static inline uint64_t n98_u64(const uint8_t *p)
{
    uint64_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
'''

# Additional indices are compile-time table slots, never byte-sized opcodes.
# Match actual encoding lengths, without peeking past the translated block.
_SELECT = r'''
static unsigned n98_select(const uint8_t *p, const uint8_t *end)
{
    unsigned op = p[0], size = p[1];
    if (size < 4 || p[2] >= 4) return op;
    unsigned d = p[2], s = p[3];
    switch (op) {
    case INDEX_op_ld_i64:
    case INDEX_op_st_i64:
        if (size == 8 && (s == 14 || s == 15))
            return (op == INDEX_op_ld_i64 ? N98_ld : N98_st) + 4 * (s - 14) + d;
        break;
    case INDEX_op_ld_i32:
    case INDEX_op_st16_i32:
        if (size == 8 && s == 14)
            return (op == INDEX_op_ld_i32 ? N98_ld32 : N98_st16) + d;
        break;
    case INDEX_op_ext32u_i64:
    case INDEX_op_extu_i32_i64:
        if (size == 4 && d == s) return N98_ext + d;
        break;
    case INDEX_op_brcond_i64:
        // reg, immediate zero, condition, relocated label
        if (size == 21 && s == TCG_CONST && n98_u64(p + 4) == 0 &&
            (p[12] == TCG_COND_EQ || p[12] == TCG_COND_NE)) return N98_test + d;
        break;
    case INDEX_op_mov_i64:
        if (size == 4 && s == TCG_AREG0) return N98_env + d;
        if (size == 4 && s < 4) return N98_mov + 4 * d + s;
        break;
    case INDEX_op_rotl_i32:
        if (size == 9 && d == s && p[4] == TCG_CONST) return N98_rol + d;
        break;
    case INDEX_op_xor_i64:
    case INDEX_op_add_i64:
        if (size == 5 && s < 4 && p[4] < 4 && (s == d || p[4] == d))
            return (op == INDEX_op_add_i64 ? N98_add : N98_xor) + 4 * d + (s == d ? p[4] : s);
        break;
    case INDEX_op_movi_i32:
        if (size == 7) return N98_movi + d;
        break;
    case INDEX_op_n98_movi_store:
        if (size == 7 && end - p >= 15 && p[10] == 14) return N98_save + d;
        break;
    case INDEX_op_n98_load_addi_ext:
        if (size == 8 && end - p >= 25 && s == 14 && p[10] == d && p[23] < 4)
            return N98_inc + 4 * d + p[23];
        break;
    case INDEX_op_n98_add_ext:
        if (s >= 4 || end - p < size + 4 || p[size + 2] >= 4) break;
        if (size == 5 && p[4] < 4 && (s == d || p[4] == d)) {
            unsigned other = s == d ? p[4] : s;
            if (p[7] == d) return N98_sum + 4 * d + other;
            // Preserve the full-width intermediate when the result has a
            // different destination. Limit the larger family to R0.
            if (d == 0) return N98_wide + 4 * other + p[7];
        }
        if (size == 13 && s == d && p[4] == TCG_CONST)
            return N98_imm + 4 * d + p[size + 2];
        break;
    default:
        break;
    }
    return op;
}
'''


def hot_handlers(chain=False, fuse=False):
    # Each group is a complete small Cartesian product. The operand tuple
    # selects a precompiled routine, independent of the guest program and PC.
    groups = {}
    for i, base in enumerate(('(uintptr_t)env', 'sp_value')):
        address = f'({base} + (int32_t)n98_u32(tb_ptr + 2))'
        for d in range(4):
            groups.setdefault('ld', []).append((6, f'h{d} = n98_u64((const uint8_t *){address});'))
            groups.setdefault('st', []).append((6, f'n98_store({address}, h{d}, 8);'))
            if i:
                continue
            groups.setdefault('ld32', []).append((6, f'h{d} = n98_u32((const uint8_t *){address});'))
            groups.setdefault('st16', []).append((6, f'n98_store({address}, h{d}, 2);'))
            groups.setdefault('ext', []).append((2, f'h{d} = (uint32_t)h{d};'))
            groups.setdefault('movi', []).append((5, f'h{d} = n98_u32(tb_ptr + 1);'))
            groups.setdefault('save', []).append((13, f'h{d} = n98_u32(tb_ptr + 1); '
                f'n98_store((uintptr_t)env + (int32_t)n98_u32(tb_ptr + 9), h{d}, 4);'))
            groups.setdefault('env', []).append((2, f'h{d} = (uintptr_t)env;'))
            groups.setdefault('rol', []).append((7, f'h{d} = rol32(h{d}, n98_u32(tb_ptr + 3) & 31);'))
            groups.setdefault('test', []).append((None,
                f'if ((h{d} == 0) == (tb_ptr[10] == TCG_COND_EQ)) '
                'tb_ptr = (uint8_t *)n98_u64(tb_ptr + 11); else tb_ptr += 19;'))
            for e in range(4):
                groups.setdefault('mov', []).append((2, f'h{d} = h{e};'))
                groups.setdefault('add', []).append((3, f'h{d} += h{e};'))
                groups.setdefault('xor', []).append((3, f'h{d} ^= h{e};'))
                groups.setdefault('wide', []).append((7, f'h0 += h{d}; h{e} = (uint32_t)h0;'))
                groups.setdefault('inc', []).append((23,
                    f'h{d} = n98_u64((const uint8_t *){address}) + n98_u64(tb_ptr + 11); h{e} = (uint32_t)h{d};'))
                groups.setdefault('sum', []).append((7, f'h{d} = (uint32_t)(h{d} + h{e});'))
                groups.setdefault('imm', []).append((15,
                    f'h{d} += n98_u64(tb_ptr + 3); h{e} = (uint32_t)h{d};'))
    if chain:
        for d in range(4):
            groups.setdefault('exit', []).append(('chain', f'env->eip = h{d};'))
            groups.setdefault('cc_exit', []).append(('chain',
                f'env->eip = h{d}; h{d} = n98_u32(tb_ptr + 9); env->cc_op = h{d};'))
    if fuse:
        from tci_tuned import add_handlers
        add_handlers(groups)
    slots = 256
    enums, table, handlers = [], [], []
    for group, items in groups.items():
        enums.append(f'    N98_{group} = {slots},')
        slots += len(items)
        for index, (skip, body) in enumerate(items):
            label = f'n98_hot_{group}_{index}'
            table.append(f'        [N98_{group} + {index}] = &&{label},')
            if skip == 'chain':
                handlers.append(f'        {label}: {{ {body} goto n98_chain; }}')
            elif skip is None:
                handlers.append(f'        {label}: {{ {body} N98_NEXT(); }}')
            else:
                handlers.append(f'        {label}: {{ N98_FETCH({skip}); {body} N98_JUMP({skip}); }}')
    enum = 'enum {\n' + '\n'.join(enums) + f'\n    N98_SLOTS = {slots}\n}};\n'
    return enum, '\n'.join(table), '\n'.join(handlers)


def cache_registers(code, chain=False, fuse=False):
    enum, table, handlers = hot_handlers(chain, fuse)
    code = once(code, 'handlers[256] = {', 'handlers[N98_SLOTS] = {\n' + table)
    marker = '    tcg_target_ulong regs[TCG_TARGET_NB_REGS];'
    code = once(code, marker, marker + '\n' + '\n'.join(
        f'    register uint64_t h{i} __asm__("x{22+i}") = 0;' for i in range(4)))
    code = once(code, 'target = handlers[p[0]];', 'target = handlers[n98_select(p, end)];')
    # Cold handlers share the original register array. A predicted branch
    # jumps to the inner neo98_* label with the array already authoritative.
    start = code.index('        n98_op_neo98_mem_exit:')
    end = code.index('    }\nexit:\n', start)
    parts = re.split(r'(?=^        n98_op_\w+:)', code[start:end], flags=re.M)
    for i, part in enumerate(parts):
        if not part:
            continue
        label = re.match(r'        n98_op_(\w+):(?: \{)?\n', part)
        if not label:
            raise ValueError('Unexpected TCI handler layout')
        if label[1] in ('neo98_check', 'goto_tb', 'exit_tb', 'br', 'mb'):
            if 'regs' in part or 'goto neo98_' in part:
                raise ValueError('Control instruction now uses registers')
            continue
        parts[i] = label[0] + '            N98_SPILL();\n' + part[label.end():].replace('N98_NEXT();', 'N98_RESUME();')
    code = code[:start] + handlers + '\n' + ''.join(parts) + code[end:]
    select = _SELECT
    if chain:
        from tci_indirect import SELECT_EXIT
        select = once(select, '    switch (op) {', SELECT_EXIT + '    switch (op) {')
    if fuse:
        from tci_tuned import SELECT
        select = once(select, '    switch (op) {', SELECT + '    switch (op) {')
    return code, _CACHE + enum + select


def assembly_memory(code):
    # Indexed host-state loads/stores only. Guest qemu_ld/st always run the
    # original C fast RAM path, MMU helpers and exit checks. These two
    # routines also retain the existing direct successor branches.
    for op, instruction in [('ld_i64', 'ldr %2, [%2, %3]\\n\\tstr %2, [%5, %0, lsl #3]'),
                            ('st_i64', 'ldr %1, [%5, %0, lsl #3]\\n\\tstr %1, [%2, %3]')]:
        begin = code.index('            t0 = ', code.index(f'        neo98_{op}:'))
        end = code.index('#if !defined(CONFIG_DEBUG_TCG)', begin)
        if 'tci_read_s32' not in code[begin:end] or '*(uint64_t *)' not in code[begin:end]:
            raise ValueError('Unexpected host memory handler')
        code = code[:begin] + r'''            __asm__ volatile (
                "ldrb %w0, [%4]\n\tldrb %w1, [%4, #1]\n\tldursw %3, [%4, #2]\n\t"
                "ldr %2, [%5, %1, lsl #3]\n\t"
                "''' + instruction + r'''"
                : "=&r"(t0), "=&r"(t1), "=&r"(t2), "=&r"(tmp64)
                : "r"(tb_ptr), "r"(regs) : "memory");
            tb_ptr += 6;
''' + code[end:]
    return code


def specialize(code, assembly, registers, chain=False, fuse=False):
    start = code.index('#define N98_NEXT() do {')
    end = code.index('__attribute__((noinline))', start)
    code = code[:start] + '/* ARM64 dispatch */\n' + code[end:]
    if assembly:
        code = assembly_memory(code)
    if registers:
        code, cache = cache_registers(code, chain, fuse)
    else:
        cache = '#define N98_PIN() ((void)0)\n'
    dispatch = _ASM_DISPATCH if assembly else _C_DISPATCH
    return once(code, '/* ARM64 dispatch */', cache + dispatch + _DISPATCH)
