# SPDX-License-Identifier: GPL-2.0-or-later
"""Lab-only variants derived from Neo98's already patched ARM64 TCI sources."""
import re


def once(code, old, new):
    if code.count(old) != 1:
        raise ValueError(f'Unexpected Unicorn source around {old!r}')
    return code.replace(old, new)


def emitter(code):
    # Keep all relocations, PC restoration data and atomic jump slots intact.
    marker = '    /* flush instruction cache */'
    return once(code, marker, '''    extern void neo98_prepare_block(uint8_t *, uint8_t *);
    neo98_prepare_block(s->code_buf, s->code_ptr);
''' + marker)


# Match only fixed encodings with proven register dependencies. These loads
# address host CPU state / spills, never guest RAM. Later headers are still
# valid branch targets, even if another pattern starts in the same sequence.
_FUSION = r'''
enum {
    INDEX_op_n98_add_ext = NB_OPS,
    INDEX_op_n98_load_addi_ext,
    INDEX_op_n98_movi_store
};
_Static_assert(INDEX_op_n98_movi_store < 256, "out of TCI opcode space");

static bool n98_ext(const uint8_t *q, const uint8_t *end, unsigned input)
{
    return end - q >= 4 && q[0] == INDEX_op_ext32u_i64 && q[1] == 4 && q[3] == input;
}

static unsigned n98_fuse(const uint8_t *p, const uint8_t *end)
{
    const uint8_t *q = p + p[1];
    if (p[0] == INDEX_op_ld_i64 && p[1] == 8 && end - q >= 13 &&
        q[0] == INDEX_op_add_i64 && q[1] == 13 && q[3] == p[2] &&
        q[4] == TCG_CONST && n98_ext(q + 13, end, q[2])) {
        return INDEX_op_n98_load_addi_ext;
    }
    if (p[0] == INDEX_op_add_i64 && p[1] >= 5 && n98_ext(q, end, p[2])) {
        return INDEX_op_n98_add_ext;
    }
    if (p[0] == INDEX_op_movi_i32 && p[1] == 7 && end - q >= 8 &&
        q[0] == INDEX_op_st_i32 && q[1] == 8 && q[2] == p[2]) {
        return INDEX_op_n98_movi_store;
    }
    return p[0];
}
'''

# Preserve intermediate writes, including aliasing between register operands.
# Skip headers of consumed instructions, never a helper, guest memory access,
# hook, exit poll, or branch. Rejoin the existing predicted store path.
_HANDLERS = r'''
        case INDEX_op_n98_load_addi_ext:
        neo98_n98_load_addi_ext:
            t0 = *tb_ptr++;
            t1 = tci_read_r(regs, &tb_ptr);
            t2 = tci_read_s32(&tb_ptr);
            tmp64 = *(uint64_t *)(t1 + t2);
            tci_write_reg64(regs, t0, tmp64);
            t0 = tb_ptr[2];
            tb_ptr += 5;
            tmp64 += tci_read_i64(&tb_ptr);
            goto n98_write_ext;
        case INDEX_op_n98_add_ext:
        neo98_n98_add_ext:
            t0 = *tb_ptr++;
            t1 = tci_read_ri64(regs, &tb_ptr);
            t2 = tci_read_ri64(regs, &tb_ptr);
            tmp64 = t1 + t2;
        n98_write_ext:
            tci_write_reg64(regs, t0, tmp64);
            tci_write_reg64(regs, tb_ptr[2], (uint32_t)tmp64);
            tb_ptr += 4;
            if (*tb_ptr == INDEX_op_st_i64) { tb_ptr += 2; goto neo98_st_i64; }
            break;
        case INDEX_op_n98_movi_store:
            t0 = *tb_ptr++;
            tmp32 = tci_read_i32(&tb_ptr);
            tci_write_reg32(regs, t0, tmp32);
            tb_ptr += 3;
            t1 = tci_read_r(regs, &tb_ptr);
            t2 = tci_read_s32(&tb_ptr);
            *(uint32_t *)(t1 + t2) = tmp32;
            break;
'''

# Direct threading with compact signed, process-local displacements. No
# executable buffer, persistent pointers, side cache, or per-thread setup.
_THREAD = r'''
static inline int16_t n98_offset(const uint8_t *p)
{
    int16_t offset;
    memcpy(&offset, p, sizeof(offset));
    return offset;
}

#define N98_NEXT() do { \
    int16_t delta = n98_offset(tb_ptr); \
    tb_ptr += 2; \
    goto *(void *)((uintptr_t)&&n98_op_exit_tb + delta); \
} while (0)
'''

_PREPARE = r'''
void neo98_prepare_block(uint8_t *p, uint8_t *end)
{
#if N98_THREAD
    const void *const *handlers = (const void *const *)tcg_qemu_tb_exec(NULL, NULL);
#endif
    while (p < end) {
        if (end - p < 2 || p[1] < 2 || p[1] > end - p) {
            tcg_abort();
        }
        unsigned size = p[1];
#if N98_FUSE
        p[0] = n98_fuse(p, end);
#endif
#if N98_THREAD
        const void *target = handlers[p[0]];
        intptr_t delta = (intptr_t)target - (intptr_t)handlers[INDEX_op_exit_tb];
        if (!target || delta < INT16_MIN || delta > INT16_MAX) {
            tcg_abort();
        }
        int16_t offset = (int16_t)delta;
        memcpy(p, &offset, sizeof(offset));
#endif
        p += size;
    }
}
'''


def threaded(code):
    start = code.index('        /* Skip opcode and size entry. */')
    first = code.index('        case INDEX_op_neo98_mem_exit:', start)
    last = code.index('        default:\n            TODO();', first)
    tail = code.index('    }\nexit:\n', last)
    body = code[first:last]
    # Mirror the existing per-target feature guards. Only change top-level
    # switch exits. The inner load/store switches must retain their breaks.
    case = r'^        case INDEX_op_(\w+):'
    table = ['    static const void *const handlers[256] = {']
    for line in body.splitlines():
        match = re.match(case, line)
        if match:
            op = match[1]
            table.append(f'        [INDEX_op_{op}] = &&n98_op_{op},')
        elif line.startswith('#'):
            table.append(line)
    table += ['    };', '    if (!env) return (uintptr_t)handlers;\n']
    body = re.sub(case, r'        n98_op_\1:', body, flags=re.M)
    body = re.sub(r'^            break;$', '            N98_NEXT();', body, flags=re.M)
    body = body.replace('continue;', 'N98_NEXT();')
    body = re.sub(r'\*tb_ptr == INDEX_op_(\w+)',
                  r'n98_offset(tb_ptr) == (intptr_t)&&n98_op_\1 - (intptr_t)&&n98_op_exit_tb', body)
    if 'case INDEX_op_' in body or '*tb_ptr == INDEX_op_' in body:
        raise ValueError('Unconverted TCI handler')
    code = code[:start] + '        N98_NEXT();\n' + body + code[tail:]
    regs = '    tcg_target_ulong regs[TCG_TARGET_NB_REGS];'
    code = once(code, regs, '\n'.join(table) + regs)
    return once(code, '        TCGOpcode opc = tb_ptr[0];', '')


def interpreter(code, fuse, thread):
    if not (fuse or thread):
        return code
    head = f'#define N98_FUSE {int(fuse)}\n#define N98_THREAD {int(thread)}\n'
    head += '''#if TCG_TARGET_REG_BITS != 64 || !defined(NDEBUG)
#error Neo98 TCI experiments require a release ARM64 build
#endif
'''
    if fuse:
        head += _FUSION
        case = '        case INDEX_op_ld_i64:'
        code = once(code, case, _HANDLERS + case)
        # An existing predicted successor may itself have been fused.
        for old, new in [('ld_i64', 'n98_load_addi_ext'), ('add_i64', 'n98_add_ext')]:
            jump = '            if (*tb_ptr == INDEX_op_%s) { tb_ptr += 2; goto neo98_%s; }'
            branch = jump % (old, old)
            if branch not in code:
                raise ValueError('Missing TCI prediction for ' + old)
            code = code.replace(branch, jump % (new, new) + '\n' + branch)
    if thread:
        head += _THREAD + '__attribute__((noinline))\n'
        code = threaded(code)
    else:
        code = once(code, 'TCGOpcode opc = tb_ptr[0];', 'unsigned opc = tb_ptr[0];')
    marker = '/* Interpret pseudo code in tb. */'
    return once(code, marker, head + marker) + _PREPARE


VARIANTS = ('tci', 'super', 'tcti', 'combined')
ARM_VARIANTS = ('combined', 'asm', 'regs', 'asm-regs')
PATH_VARIANTS = ('asm-regs', 'rep', 'indirect', 'paths')
TUNED_VARIANTS = ('paths', 'ram', 'fusion', 'tuned')
FUSED_LENGTHS = {'n98_load_addi_ext': 3, 'n98_add_ext': 2, 'n98_movi_store': 2}


def rep_translate(code):
    code = once(code, 'GEN_REPZ(movs)', '#include "tci_rep.h"\nGEN_REPZ(movs)')
    for op, copy in [('movs', 'true'), ('stos', 'false')]:
        call = f'            gen_repz_{op}(s, ot, pc_start - s->cs_base, s->pc - s->cs_base);'
        code = once(code, call, f'            gen_neo98_rep(s, ot, {copy}, pc_start);\n' + call)
    return code


def archives(out, inputs, objects, profile, arm64=False, paths=False, tuned=False,
             cc='/usr/bin/clang'):
    """Keep the original archive intact. Replace only matching objects in copies."""
    from dependencies import HERE, write
    rules = []

    def compile_lab(name, source, contents, extra=''):
        flags = inputs[source][2]
        src = f'tci-lab/{name}.c'
        write(out / src, contents)
        rules.extend([f'build {src}.o: compile {src}', f'  cc = {cc}', f'  flags = {extra}{flags}'])
        return src + '.o'

    tci, old_tci, _ = inputs['tci.c']
    tcg, old_tcg, _ = inputs['tcg.c']
    def archive(name, replace):
        library = f'tci-lab/libNeo98-{name}.a'
        rules.extend([f'build {library}: archive ' + ' '.join(replace.get(obj, obj) for obj in objects),
                      f'default {library}'])

    original = tci.read_text()
    emit = compile_lab('emit', 'tcg.c', emitter(tcg.read_text()))
    sources = {name: interpreter(original, name != 'tcti', name != 'super') for name in VARIANTS[1:]}
    if paths:
        from tci_arm64 import specialize
        from tci_indirect import indirect, mark_indirect
        base = specialize(sources['combined'], True, True)
        chained = indirect(specialize(sources['combined'], True, True, chain=True))
        translate, old_translate, _ = inputs['translate.c']
        op, old_op, _ = inputs['tcg-op.c']
        # Only the REP translator and emitter see this extra helper. All
        # other translation units and the normal TCI archive stay unchanged.
        write(out / 'tci-lab/rep-include/helper.h',
              (translate.parent / 'helper.h').read_text() +
              '\nDEF_HELPER_4(neo98_rep, void, env, i32, i32, i64)\n')
        write(out / 'tci-lab/rep-include/tci_rep.h',
              (HERE / 'runtime/tci_rep.h').read_text())
        extra = '-Itci-lab/rep-include '
        rep_emit = compile_lab('rep-emit', 'tcg.c', emitter(tcg.read_text()), extra)
        translator = rep_translate(translate.read_text())
        rep = compile_lab('rep-translate', 'translate.c', translator, extra)
        jump = compile_lab('jump', 'tcg-op.c', mark_indirect(op.read_text()))
        baseline = {old_tci: compile_lab('asm-regs', 'tci.c', base), old_tcg: emit}
        strings = {old_translate: rep, old_tcg: rep_emit}
        jumps = {old_tci: compile_lab('indirect', 'tci.c', chained), old_op: jump}
        archive('paths', {**strings, **jumps})
        if tuned:
            from tci_ram import ram
            from tci_tuned import compact_cache, dispatch, permissions
            fused = indirect(specialize(sources['combined'], True, True, chain=True, fuse=True))
            tuned_core = ram(fused)
            maps = {}
            for name, patch in [('exec.c', dispatch), ('memory.c', permissions)]:
                src, obj, _ = inputs[name]
                maps[obj] = compile_lab('mapped-' + src.stem, name, patch(src.read_text()))
            common = {**strings, **jumps}
            archive('ram', {**common, **maps, old_tci: compile_lab('ram', 'tci.c', ram(chained))})
            archive('fusion', {**common, old_tci: compile_lab('fusion', 'tci.c', fused)})
            tuned_objects = {**common, **maps, old_tci: compile_lab('tuned', 'tci.c', tuned_core)}
            archive('tuned', tuned_objects)
            cache, old_cache, _ = inputs['cacheinfo.c']
            compact = compile_lab('compact-cache', 'cacheinfo.c', compact_cache(cache.read_text()))
            archive('compact', {**tuned_objects, old_cache: compact})
            import tci_reuse
            translator_c, old_loop, _ = inputs['translator.c']
            includes = out / 'tci-lab/reuse-include'
            header = out / 'unicorn/qemu/include/exec/gen-icount.h'
            write(includes / 'exec/gen-icount.h', tci_reuse.entry(header.read_text()))
            target = out / 'include/tcg-target.inc.c'
            write(includes / 'tcg-target.inc.c', tci_reuse.encoder(target.read_text()))
            options = '-Itci-lab/reuse-include ' + extra
            emit_code = once(emitter(tcg.read_text()), '    case INDEX_op_neo98_check:\n', '')
            archive('reuse', {**tuned_objects, old_cache: compact,
                old_tci: compile_lab('reuse', 'tci.c', tci_reuse.interpreter(tuned_core)),
                old_loop: compile_lab('reuse-loop', 'translator.c', translator_c.read_text(), options),
                old_tcg: compile_lab('reuse-emit', 'tcg.c', emit_code, options)})
            if profile:
                from tci_hot_profile import instrument
                for name, source, extra in [('paths-hot', chained, {}), ('tuned-hot', tuned_core, maps)]:
                    archive(name, {**common, **extra, old_tci: compile_lab(name, 'tci.c', instrument(source))})
            return rules
        archive('asm-regs', baseline)
        archive('rep', {**baseline, **strings})
        archive('indirect', {**baseline, **jumps})
        if profile:
            from tci_profile import instrument_paths
            archive('paths-profile', {
                old_tcg: rep_emit, old_op: jump,
                old_tci: compile_lab('paths-profile', 'tci.c', instrument_paths(chained)),
                old_translate: compile_lab('rep-profile', 'translate.c', translator, extra + '-DN98_PATH_PROFILE ')})
        return rules
    elif arm64:
        from tci_arm64 import specialize
        base = sources['combined']
        sources = {'combined': base, 'asm': specialize(base, True, False),
                   'regs': specialize(base, False, True), 'asm-regs': specialize(base, True, True)}
    elif profile:
        from tci_profile import instrument
        sources['profile'] = instrument(original)
        sources['fusion-profile'] = instrument(sources['super'], FUSED_LENGTHS)
    for name, contents in sources.items():
        replace = {old_tci: compile_lab(name, 'tci.c', contents)}
        if name != 'profile':
            replace[old_tcg] = emit
        archive(name, replace)
    return rules
