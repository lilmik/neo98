# SPDX-License-Identifier: GPL-2.0-or-later
"""Read-only upstream sources. Only the build directory receives patches."""
from pathlib import Path
import hashlib
import re
import shutil
import subprocess
import tempfile

import build_unicorn_host

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DOWNLOADS = ROOT/'build/ios/downloads'
QEMU = 'https://raw.githubusercontent.com/qemu/qemu/v5.0.1/tcg/'
INPUTS = {
    'zlib-1.3.1.tar.gz': ('https://codeload.github.com/madler/zlib/tar.gz/refs/tags/v1.3.1',
                          '17e88863f3600672ab49182f217281b6fc4d3c762bde361935e436a95214d05c'),
    'tci.c': (QEMU+'tci.c', '35796a4f3ee883fdfb7ea25ced049544bf87fa1c42c6c4f99f2cf179d0a1bb39'),
    'tcg-target.h': (QEMU+'tci/tcg-target.h', '9440020dbbef4b25dbfc8e6aef4fd1e6b6fbe301994af432bafe7da579fb5638'),
    'tcg-target.inc.c': (QEMU+'tci/tcg-target.inc.c', '4c63d656f87b8a15f2b7828b24530c0b5f31f9d6fde932e4a6364a4a666296eb'),
    'freetype-2.14.1.tar.gz': ('https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/VER-2-14-1',
                              '44bd69d1f0750603410cfd4f26f1c5523c5a3a087a2dfa8639b757dc7c6677be'),
}


def fetch():
    DOWNLOADS.mkdir(exist_ok=True, parents=True)
    for name, (url, digest) in INPUTS.items():
        target = DOWNLOADS/name
        if target.is_file() and hashlib.sha256(target.read_bytes()).hexdigest() == digest:
            continue
        with tempfile.NamedTemporaryFile(dir=DOWNLOADS, delete=False) as tmp:
            path = Path(tmp.name)
        try:
            subprocess.run(['curl', '--fail', '--location', '--retry', '3', '--max-time', '120',
                            '--silent', '--show-error', url, '-o', str(path)], check=True)
            if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
                raise RuntimeError('Bad download checksum for ' + name)
            path.replace(target)
        finally:
            path.unlink(missing_ok=True)


def write(path, data):
    if not path.exists() or path.read_text() != data:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(data)


def group(src, name):
    return re.findall(r'^\s*([\w/.-]+\.c)\s*$', src.split(name, 1)[1].split(')', 1)[0], re.M)


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Unexpected mobile runtime source around ' + old[:48])
    return text.replace(old, new)


def fast_memory(code):
    # Pair TCI's existing width/endian conversions with its original MMU
    # helpers. The header returns a host pointer only on an ordinary RAM hit.
    begin = code.index('# define qemu_ld_ub ')
    end = code.index('#else', begin)
    direct = dict(re.findall(r'^# define (qemu_(?:ld|st)_\w+(?:\(X\))?) +(.+)$',
                             code[end:code.index('#endif', end)], re.M))
    if len(direct) != 14:
        raise ValueError('Unexpected TCI memory operations')
    macros = '#include "tci_memory.h"\n'
    for name, expr in direct.items():
        marker = '# define ' + name + ' \\\n    '
        at = code.index(marker, begin, end) + len(marker)
        slow = code[at:code.index('\n', at)]
        fast = replace_once(expr, 'g2h(taddr)', 'ram')
        macros += f'# define {name} (ram ? {fast} : {slow})\n'
    code = code[:begin] + macros + code[end:]
    code = replace_once(code, '        TCGMemOpIdx oi;', '        TCGMemOpIdx oi;\n        void *ram;')
    for op in ('ld_i32', 'ld_i64', 'st_i32', 'st_i64'):
        case = code.index('case INDEX_op_qemu_' + op + ':')
        at = code.index('\n', code.index('oi = tci_read_i(&tb_ptr);', case))
        write = 'true' if op.startswith('st') else 'false'
        code = code[:at] + f'\n            ram = neo98_tci_ram(env, taddr, oi, {write});' + code[at:]
    return code


def predict_fallthrough(code):
    # On 32-bit x86 a 64-bit TCI register load and add often end in a
    # zero-extension and store. Dispatch these common successors directly.
    # Only non-terminating instructions are listed. Every successor still
    # executes its original handler, with its own PC, hooks and exit checks.
    # The bytecode, labels, block boundaries and register allocator are intact.
    successors = {
        'ld_i64': ('add_i64', 'ext32u_i64'),
        'add_i64': ('ext32u_i64',),
        'ext32u_i64': ('st_i64',),
        'st_i64': ('ld_i64',),
        'qemu_ld_i64': ('neo98_mem_exit',),
        'qemu_st_i64': ('neo98_mem_exit',),
        'neo98_mem_exit': ('ld_i64', 'ld32s_i64'),
        'ld32s_i64': ('shl_i64',),
    }
    # The debug interpreter verifies instruction lengths in the outer loop.
    guard = '#if !defined(CONFIG_DEBUG_TCG) || defined(NDEBUG)\n'
    for op in sorted({op for values in successors.values() for op in values}):
        # ext32u_i64 shares the following case's implementation.
        handler = 'extu_i32_i64' if op == 'ext32u_i64' else op
        case = f'        case INDEX_op_{handler}:\n'
        code = replace_once(code, case, case + guard + f'        neo98_{op}:\n#endif\n')
    for op, targets in successors.items():
        start = code.index(f'        case INDEX_op_{op}:\n')
        end = code.index('\n            break;', start)
        if '\n        case INDEX_op_' in code[start:end] and op != 'ext32u_i64':
            raise ValueError('Unexpected TCI fallthrough in ' + op)
        branches = ''.join(
            f'            if (*tb_ptr == INDEX_op_{target}) {{ tb_ptr += 2; goto neo98_{target}; }}\n'
            for target in targets)
        code = code[:end] + '\n' + guard + branches + '#endif' + code[end:]
    return code


def interpreter_source():
    # Unicorn's qemu-common.h doesn't include exec-all.h. Without GETPC the
    # interpreter silently omits the bytecode PC write and, on a budget stop,
    # the next guest run can repeat an already executed CALL or PUSH.
    code = (DOWNLOADS/'tci.c').read_text().replace('#include "qemu-common.h"',
        '#include "qemu-common.h"\n#include "exec/exec-all.h"\n'
        '#ifndef GETPC\n#error Missing interpreter PC tracking\n#endif\n'
        '_Thread_local uintptr_t tci_tb_ptr;')
    # Only a helper call or guest memory access can unwind to the guest.
    # Keep their exact bytecode PCs, including on nested interpreter runs,
    # without touching thread-local storage for every register operation.
    code = replace_once(code, '#if defined(GETPC)\n        tci_tb_ptr = (uintptr_t)tb_ptr;\n#endif\n', '')
    for op in ('call', 'qemu_ld_i32', 'qemu_ld_i64', 'qemu_st_i32', 'qemu_st_i64'):
        case = 'case INDEX_op_' + op + ':'
        code = replace_once(code, case, case + '\n            tci_tb_ptr = (uintptr_t)(tb_ptr - 2);')
    code = replace_once(code, '#include "tcg/tcg-op.h"',
                        '#include "tcg/tcg-op.h"\n#include "exec/helper-proto.h"')
    # Poll after every memory op, including chained blocks and RAM hits.
    # The original helper still handles PC restoration and nested exits.
    code = replace_once(code, '        case INDEX_op_call:', '''        case INDEX_op_neo98_mem_exit:
            if (unlikely(cpu_loop_exit_requested(env->uc->cpu))) {
                tci_tb_ptr = (uintptr_t)(tb_ptr - 2);
                HELPER(check_exit_request)(env->uc, 0);
            }
            break;
        case INDEX_op_call:''')
    # Equivalent to the generated load/sub/store/or/brcond group. Do the
    # decrement unsigned so INT32_MIN wraps exactly like a TCG i32.
    code = replace_once(code, '        case INDEX_op_br:', '''        case INDEX_op_neo98_check: {
            CPUNegativeOffsetState *neg = env_neg(env);
            uint32_t budget = (uint32_t)neg->neo98_budget - 1u;
            neg->neo98_budget = (int32_t)budget;
            label = tci_read_label(&tb_ptr);
            tci_assert(tb_ptr == old_code_ptr + op_size);
            if (!((neg->icount_decr.u32 | budget) & 0x80000000u)) {
                tb_ptr = (uint8_t *)label;
            }
            continue;
        }
        case INDEX_op_br:''')
    # The QEMU 5.0 TCI emitter advertises these host loads, but its interpreter
    # aborts when it encounters them. Decode the register and signed offset
    # just like ld8u_i32. memcpy also handles unaligned halfwords.
    for bits, width, sign in ((32, 8, 's'), (32, 16, 's'), (32, 16, 'u'),
                              (64, 8, 's'), (64, 16, 's')):
        op = f'case INDEX_op_ld{width}{sign}_i{bits}:'
        stub = op + '\n            TODO();\n            break;'
        if code.count(stub) != 1:
            raise ValueError('Unexpected upstream TCI implementation of ' + op)
        value_type = ('u' if sign == 'u' else '') + f'int{width}_t'
        code = code.replace(stub, op + f""" {{
            {value_type} value;
            t0 = *tb_ptr++;
            t1 = tci_read_r(regs, &tb_ptr);
            t2 = tci_read_s32(&tb_ptr);
            memcpy(&value, (const void *)(t1 + t2), sizeof(value));
            tci_write_reg{bits}(regs, t0, (uint{bits}_t)value);
            break;
        }}""")
    # The interpreter has fewer registers than a native arm64 emitter.
    # Long unrolled blocks can spill more than QEMU's 128 default slots.
    # Each temporary owns at most one slot. Keep the emitter and the actual
    # interpreter stack in lockstep without changing the CPU state layout.
    return predict_fallthrough(fast_memory(spill_slots(code)))


def spill_slots(code):
    if code.count('CPU_TEMP_BUF_NLONGS') != 2:
        raise ValueError('Unexpected interpreter stack layout')
    return code.replace('CPU_TEMP_BUF_NLONGS', 'TCG_MAX_TEMPS')


def memory_exit_bytecode(code):
    # Specialize only check_exit_request(current_engine, 0) at emission.
    # Keeping the full call in the IR preserves global synchronization
    # around a fault or a memory hook that changes guest registers.
    flags = '    flags = op->args[nb_oargs + nb_iargs + 1];'
    return replace_once(code, flags, flags + '''
    if (func_addr == (tcg_insn_unit *)HELPER(check_exit_request) &&
        nb_oargs == 0 && nb_iargs == 2 &&
        arg_temp(op->args[0])->val_type == TEMP_VAL_CONST &&
        arg_temp(op->args[0])->val == (uintptr_t)s->uc &&
        arg_temp(op->args[1])->val_type == TEMP_VAL_CONST &&
        arg_temp(op->args[1])->val == 0) {
        /* No argument moves or local register spills. The interpreter
           returns to this block only if the helper was not needed. */
        for (i = 0; i < nb_iargs; ++i) {
            if (IS_DEAD_ARG(i)) {
                temp_dead(s, arg_temp(op->args[i]));
            }
        }
        save_globals(s, s->reserved_regs);
        tcg_out8(s, INDEX_op_neo98_mem_exit);
        tcg_out8(s, 2);
        return;
    }''')


def ordered_ram_blocks(source):
    """Keep TCI's RAM blocks ordered by internal offset, independent of guest addresses.

    After one unmap Unicorn searches the size-ordered list twice per block
    for every allocation. Win98 heaps commit pages incrementally. A single
    first-fit walk can choose both the offset and the insertion point, while
    retaining the constant-time append path until the first free. Blocks
    keep their original backing, lengths, protections and unmap lifetimes.
    """
    start = source.index('static ram_addr_t find_ram_offset_last(')
    end = source.index('void *qemu_ram_get_host_addr(', start)
    source = source[:start] + '''static ram_addr_t neo98_ram_offset(struct uc_struct *uc,
                                      ram_addr_t size, RAMBlock **before, RAMBlock **tail)
{
    RAMBlock *block;
    ram_addr_t start = 0;
    *before = NULL;
    if (!uc->ram_list.freed && uc->ram_list.last_block) {
        *tail = block = uc->ram_list.last_block;
        start = block->offset + block->max_length;
    } else {
        RAMBLOCK_FOREACH(block) {
            assert(start <= block->offset);
            if (block->offset - start >= size) {
                *before = block;
                return start;
            }
            start = block->offset + block->max_length;
            *tail = block;
        }
    }
    if (size > RAM_ADDR_MAX - start) abort();
    return start;
}

''' + source[end:]
    source = replace_once(source,
        'new_block->offset = find_ram_offset(uc, new_block->max_length);',
        'new_block->offset = neo98_ram_offset(uc, new_block->max_length, &block, &last_block);')
    start = source.index('    /* Keep the list sorted from biggest to smallest block.')
    end = source.index('    if (block) {', start)
    return source[:start] + source[end:]


def incremental_ram_views(source):
    """Insert an independent page-aligned RAM range into the live address map.

    Only the mobile x86 CPU's commit listener is expected here. Leave the
    original rebuild path for snapshots, overlays, MMIO, unmaps and listeners
    requiring a topology diff. The commit callback still flushes the TLB.
    """
    # Incremental insertions need every dispatch level, including those
    # with only one occupied slot. Do not collapse them between additions.
    for view in ('view', 'dst', 'fv'):
        source = replace_once(source, f'    address_space_dispatch_compact({view}->dispatch);', '')
    marker = 'static bool flatview_update(FlatView *fv, MemoryRegion *mr)'
    source = replace_once(source, marker, '''static bool neo98_insert_ram(FlatView *fv, MemoryRegion *mr, AddrRange range)
{
    struct uc_struct *uc = mr->uc;
    MemoryRegion *root = uc->system_memory;
    MemoryListener *listener;
    unsigned low = 0, high = fv->nr;
    if (!root || fv->root != root || mr->container != root || uc->snapshot_level ||
        !root->enabled || root->terminates || root->addr || !mr->enabled || !mr->ram_block ||
        !mr->terminates || (mr->addr & ~TARGET_PAGE_MASK) || !int128_nz(range.size) ||
        (int128_getlo(range.size) & ~TARGET_PAGE_MASK) || int128_gt(addrrange_end(range), root->size))
        return false;
    QTAILQ_FOREACH(listener, &uc->address_space_memory.listeners, link_as)
        if (listener->region_add || listener->region_del || listener->region_nop) return false;
    while (low < high) {
        unsigned mid = low + (high - low) / 2;
        if (int128_lt(fv->ranges[mid].addr.start, range.start)) low = mid + 1;
        else high = mid;
    }
    if ((low && addrrange_intersects(range, fv->ranges[low-1].addr)) ||
        (low < fv->nr && addrrange_intersects(range, fv->ranges[low].addr)))
        return false;

    FlatRange added = { mr, 0, range, root->readonly || mr->readonly };
    flatview_insert(fv, low, &added);
    MemoryRegionSection section = section_from_flat_range(&added, fv);
    flatview_add_to_dispatch(uc, fv, &section);
    return true;
}

''' + marker)
    marker = '    if (!mr->container || !QTAILQ_EMPTY(&mr->subregions))\n        return false;'
    return replace_once(source, marker, marker + '\n    if (neo98_insert_ram(fv, mr, r)) return true;')


def indexed_code_tlb(source):
    """Restrict the main TLB walk for tb_gen_code's virtual page range."""
    # tlb_set_page_with_attrs places each virtual page at tlb_entry(...).
    # Keep the tag/flags check on collisions and scan every victim slot.
    # Physical ranges can have aliases and must retain their original walk.
    return replace_once(source, '''        for (i = 0; i < n; i++) {
            tlb_reset_dirty_range_by_vaddr_locked(uc, &env_tlb(env)->f[mmu_idx].table[i],
                                                  start1, length);
        }''', '''        if (!(start1 & ~TARGET_PAGE_MASK) && length && length <= 2 * TARGET_PAGE_SIZE) {
            tlb_reset_dirty_range_by_vaddr_locked(uc, tlb_entry(env, mmu_idx, start1),
                                                  start1, length);
            if (length > TARGET_PAGE_SIZE) {
                tlb_reset_dirty_range_by_vaddr_locked(
                    uc, tlb_entry(env, mmu_idx, start1 + TARGET_PAGE_SIZE), start1, length);
            }
        } else {
            for (i = 0; i < n; i++) {
                tlb_reset_dirty_range_by_vaddr_locked(uc, &env_tlb(env)->f[mmu_idx].table[i],
                                                      start1, length);
            }
        }''')


def prepare_unicorn(compile_one, out):
    source = build_unicorn_host.SOURCE
    dest = out/'unicorn'
    config = out/'include'
    # Keep the optimized block counter, exit check, direct register views,
    # mapping cache and instruction-page tracking. Only the native JIT's
    # write-protection patch is inapplicable to read/write TCI data.
    patched = build_unicorn_host.patched_sources(without=('writeprotect',))
    patched['uc.c'] += '\n' + (HERE/'runtime/guest_read.h').read_text()
    path = 'qemu/exec.c'
    patched[path] = ordered_ram_blocks(patched.get(path, (source/path).read_text()))
    path = 'qemu/softmmu/memory.c'
    # phys_section_add can grow and relocate the array behind mru_section.
    dispatch = 'qemu/exec.c'
    marker = '    MemoryRegionSection remain = *section;'
    patched[dispatch] = replace_once(patched[dispatch], marker,
        marker + '\n    flatview_to_dispatch(fv)->mru_section = NULL;')
    patched[path] = incremental_ram_views(patched.get(path, (source/path).read_text()))
    # A split load must check read permissions on both pages. Only the
    # instrumentation callback is suppressed for recursive sub-reads.
    path = 'qemu/accel/tcg/cputlb.c'
    patched[path] = indexed_code_tlb(patched[path])
    # For a successful instruction fetch the paired IOTLB entry already
    # holds (RAM block offset + translated offset - guest page). tlb_fill
    # recomputes the index and victim hits swap both entries. Keep the
    # original MMU, execute-rights and MMIO checks and host pointer, then
    # use the same RAM address as notdirty_write for code invalidation.
    patched[path] = replace_once(patched[path],
        '    return qemu_ram_addr_from_host_nofail(env->uc, p);',
        '    return addr + env_tlb(env)->d[mmu_idx].iotlb[index].addr;')
    patched[path] = replace_once(patched[path], '        // callback on non-readable memory\n',
        '    }\n    if (!code_read) {\n        // callback on non-readable memory\n')
    # Use one conditional bytecode at block entry. The original slow helper
    # remains responsible for hooks, yields, the guest PC and pending exits.
    path = 'qemu/include/exec/gen-icount.h'
    start = patched[path].index('        TCGv_i32 count = tcg_temp_new_i32(tcg_ctx);')
    end = patched[path].index('        tcg_temp_free_i32(tcg_ctx, count);', start)
    end = patched[path].index('\n', end)
    if 'neg.neo98_budget' not in patched[path][start:end] or 'TCG_COND_GE' not in patched[path][start:end]:
        raise ValueError('Unexpected block budget check')
    patched[path] = (patched[path][:start] + '        run->refs++;\n'
                     '        tcg_gen_op1(tcg_ctx, INDEX_op_neo98_check, label_arg(run));' + patched[path][end:])
    path = 'qemu/include/tcg/tcg-opc.h'
    # Unicorn normally includes target opcodes only for vector backends.
    patched[path] = replace_once((source/path).read_text(),
        '#if TCG_TARGET_MAYBE_vec\n#include "tcg-target.opc.h"\n#endif', '#include "tcg-target.opc.h"')
    path = 'qemu/tcg/tcg.c'
    patched[path] = replace_once(patched.get(path, (source/path).read_text()),
        '    case INDEX_op_br:\n        label = arg_label(op->args[0]);',
        '    case INDEX_op_neo98_check:\n    case INDEX_op_br:\n        label = arg_label(op->args[0]);')
    patched[path] = memory_exit_bytecode(patched[path])
    path = 'qemu/accel/tcg/translate-all.c'
    patched[path] = patched[path].replace('PROT_WRITE | PROT_READ | PROT_EXEC', 'PROT_WRITE | PROT_READ')
    patched[path] = patched[path].replace('flags |= MAP_JIT;', '#error MAP_JIT must stay disabled for TCI')
    osdep = 'qemu/util/osdep.c'
    patched[osdep] = (source/osdep).read_text().replace('PROT_READ | PROT_WRITE | PROT_EXEC', 'PROT_READ | PROT_WRITE')
    if 'PROT_EXEC' in patched[path] or 'PROT_EXEC' in patched[osdep]:
        raise ValueError('Unexpected executable memory in the mobile bytecode backend')
    # The bytecode interpreter never flushes a host instruction cache.
    # Use the POSIX fallback when Darwin doesn't expose a cache line size.
    path = 'qemu/util/cacheinfo.c'
    patched[path] = (source/path).read_text().replace('    arch_cache_info(&isize, &dsize);', '')
    # Helpers use the bytecode PC to unwind precise guest exceptions.
    path = 'qemu/include/exec/exec-all.h'
    begin = patched[path].index('#ifdef _MSC_VER', patched[path].index('/* GETPC is'))
    end = patched[path].index('/* The true return address', begin)
    patched[path] = (patched[path][:begin] + 'extern _Thread_local uintptr_t tci_tb_ptr;\n'
                     '#define GETPC() (tci_tb_ptr + 2)\n\n' + patched[path][end:])
    for path in source.rglob('*'):
        if not path.is_file() or path.suffix not in ('.c', '.h', '.inc'):
            continue
        rel = str(path.relative_to(source))
        if rel in patched:
            write(dest/rel, patched[rel])
        elif not (dest/rel).exists() or (dest/rel).stat().st_mtime_ns != path.stat().st_mtime_ns:
            (dest/rel).parent.mkdir(exist_ok=True, parents=True)
            shutil.copy2(path, dest/rel)
    write(config/'config-host.h', (HERE/'runtime/config-host.h').read_text())
    write(config/'config-target.h', (HERE/'runtime/config-target.h').read_text())
    write(config/'tci_memory.h', (HERE/'runtime/tci_memory.h').read_text())
    write(config/'tcg-target.h', (DOWNLOADS/'tcg-target.h').read_text())
    write(config/'tcg-target.opc.h',
          'DEF(neo98_check, 0, 0, 1, TCG_OPF_BB_END | TCG_OPF_SIDE_EFFECTS)\n'
          'DEF(neo98_mem_exit, 0, 0, 0, TCG_OPF_SIDE_EFFECTS)\n')
    backend = (DOWNLOADS/'tcg-target.inc.c').read_text().replace('tcg_op_defs_max', 'NB_OPS')
    backend = replace_once(backend, '    { INDEX_op_br, { NULL } },',
        '    { INDEX_op_br, { NULL } },\n    { INDEX_op_neo98_check, { NULL } },\n'
        '    { INDEX_op_neo98_mem_exit, { NULL } },')
    backend = replace_once(backend, '    case INDEX_op_br:', '    case INDEX_op_neo98_check:\n    case INDEX_op_br:')
    for field in ('tcg_target_available_regs', 'tcg_target_call_clobber_regs'):
        backend = backend.replace(field, 's->' + field)
    write(config/'tcg-target.inc.c', spill_slots(backend))
    write(dest/'qemu/tcg/tci.c', interpreter_source())
    cmake = (source/'CMakeLists.txt').read_text()
    includes = [config, dest/'glib_compat', dest/'qemu', dest/'qemu/include', dest/'include', dest/'qemu/tcg']
    flags = ['-std=gnu11', '-fno-strict-aliasing', '-D_GNU_SOURCE', '-D_FILE_OFFSET_BITS=64',
             '-D_LARGEFILE_SOURCE', '-DUNICORN_HAS_X86'] + ['-I'+str(d) for d in includes]
    for name in (group(cmake, 'set(UNICORN_COMMON_SRCS\n') + group(cmake, 'set(UNICORN_SRCS\n') +
                 ['qemu/util/oslib-posix.c', 'qemu/util/qemu-thread-posix.c']):
        compile_one(dest/name, 'uc', flags)
    for name in (group(cmake, 'set(UNICORN_ARCH_COMMON\n') + group(cmake, 'add_library(x86_64-softmmu STATIC\n') +
                 ['qemu/tcg/tci.c']):
        compile_one(dest/name, 'x86', [*flags, '-DNEED_CPU_H', '-include', 'x86_64.h',
                                      '-I'+str(dest/'qemu/target/i386')])


def prepare_dos(compile_one, cpp, out):
    """Use the host's DOS patches and a single, statically linked normal core."""
    from unicorn_dependencies import ensure
    import build_dosbox_pure as dos
    ensure('dosbox-pure')
    target = out/'dosbox-pure'
    patches = dos.patched_sources()
    for origin in dos.SOURCE.rglob('*'):
        if not origin.is_file():
            continue
        name = str(origin.relative_to(dos.SOURCE))
        dest = target/name
        if name in patches:
            write(dest, patches[name])
        elif not dest.is_file() or dest.stat().st_mtime_ns != origin.stat().st_mtime_ns:
            dest.parent.mkdir(exist_ok=True, parents=True)
            shutil.copy2(origin, dest)
    for name, origin in {'neo98_dbp.h': dos.INTERFACE, **dos.EXTRA}.items():
        write(target/name, origin.read_text())
    flags = [f for f in dos.FLAGS if f not in ('-flto', '-fomit-frame-pointer')]
    flags += ['-DDISABLE_DYNAREC', '-I'+str(target/'include'), '-I'+str(target)]
    for name in dos.sources():
        compile_one(target/name, 'dos', flags)
    compile_one(ROOT/'tools/host_dos_vm.cpp', 'mobile', [*cpp, '-DNEO98_STATIC_DOS'])


def prepare(compile_one, cpp, out, sdk):
    fetch()
    prepare_unicorn(compile_one, out)
    prepare_dos(compile_one, cpp, out)
    if sdk != 'android':
        compile_one(ROOT/'tools/host_metal.mm', 'mobile', [*cpp, '-fobjc-arc'])
        compile_one(HERE/'runtime/MetalDisplay.mm', 'mobile', [*cpp, '-fobjc-arc'])
        compile_one(ROOT/'src/d3d_shader_msl.cpp', 'mobile', cpp)
    if sdk in ('iphoneos', 'iphonesimulator'):
        compile_one(HERE/'runtime/Audio.mm', 'mobile', [*cpp, '-fobjc-arc'])
    ft = out/'freetype-VER-2-14-1'
    if not ft.is_dir():
        subprocess.run(['tar', '-xzf', DOWNLOADS/'freetype-2.14.1.tar.gz', '-C', out], check=True)
    includes = ['-I'+str(ft/'include')]
    for src in group((ft/'CMakeLists.txt').read_text(), 'set(BASE_SRCS\n') + ['src/base/ftsystem.c', 'src/base/ftdebug.c']:
        compile_one(ft/src, 'ft', ['-DFT2_BUILD_LIBRARY', '-std=gnu11', *includes])
    mini = out/'zlib-1.3.1/contrib/minizip'
    if not mini.is_dir():
        subprocess.run(['tar', '-xzf', DOWNLOADS/'zlib-1.3.1.tar.gz', '-C', out,
                        'zlib-1.3.1/contrib/minizip'], check=True)
    for name in ('ioapi.c', 'unzip.c'):
        compile_one(mini/name, 'zlib', ['-DMINIZIP_FOPEN_NO_64', '-DNOUNCRYPT', '-std=gnu11'])
    for source in sorted((ROOT/'mobile/core').glob('*.cpp')):
        compile_one(source, 'shared', ['-std=c++17', '-DNEO98_RUNTIME_CONTENT', '-I'+str(mini)])
    compile_one(ROOT/'mobile/runtime/Video.cpp', 'shared', cpp)
    for source in sorted((HERE/'runtime').glob('*.cpp')):
        if sdk == 'android' and source.name != 'Mobile.cpp':
            continue
        compile_one(source, 'mobile', cpp + includes + ['-DNEO98_WITH_CHS_FONTS', '-I'+str(mini)])
