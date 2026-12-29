# SPDX-License-Identifier: GPL-2.0-or-later
"""Predecode guarded mobile RAM transfers on the register-cached interpreter."""
from pathlib import Path

from tci_variants import once


def ram(code):
    # Keep the signed 16-bit threaded displacement small. The desktop profile
    # strongly favors unsigned dword operations, so give them more shapes.
    # d is a load result or store input, s holds the guest address.
    marker = '#include "tci_memory.h"'
    header = Path(__file__).resolve().parent / 'runtime/tci_ram_fast.h'
    code = once(code, marker, marker + '\n' + header.read_text())
    table, handlers, select = [], [], []
    for store in (False, True):
        op = 'qemu_st_i64' if store else 'qemu_ld_i64'
        common = [(0, 1), (1, 0), (2, 0)] if store else [(0, 0)]
        wide = [(0, 2), (1, 2), (2, 1), (3, 0)] if store else [(0, 1), (1, 0), (1, 1), (2, 0), (2, 2)]
        for mode, width in [('MO_LEUL', 4), ('MO_UB', 1), ('MO_LEUW', 2)]:
            oi = f'make_memop_idx({mode}, MMU_KNOSMAP_IDX)'
            select.append(f'        if (op == INDEX_op_{op} && oi == {oi}) {{')
            for d, s in common + (wide if width == 4 else []):
                slot = f'N98_SLOTS + {len(table)}'
                label = f'n98_ram_{len(table)}'
                select.append(f'            if (d == {d} && s == {s}) return {slot};')
                table.append(f'        [{slot}] = &&{label},')
                if store:
                    action = f'n98_store((uintptr_t)ptr, h{d}, {width});'
                else:
                    action = f'uint{8 * width}_t value; memcpy(&value, ptr, {width}); h{d} = value;'
                # On a miss tb_ptr still identifies the original operands.
                # On a hit, the exit poll uses the original two-byte poll PC.
                handlers.append(f"""        {label}: {{
            void *ptr = n98_ram_hit(env, h{s}, {width}, {'true' if store else 'false'});
            if (unlikely(!ptr)) goto n98_op_{op};
            {action}
            tb_ptr += 12;
            if (unlikely(cpu_loop_exit_requested(env->uc->cpu))) goto n98_op_neo98_mem_exit;
            N98_NEXT();
        }}""")
            select.append('        }')
    marker = '    unsigned d = p[2], s = p[3];'
    code = once(code, marker, marker + '''
    if (size == 12 && end - p >= 14 && p[12] == INDEX_op_neo98_mem_exit && p[13] == 2) {
        uint64_t oi = n98_u64(p + 4);
''' + '\n'.join(select) + '''
    }''')
    code = once(code, 'handlers[N98_SLOTS] = {',
                f'handlers[N98_SLOTS + {len(table)}] = {{\n' + '\n'.join(table))
    marker = '        n98_op_neo98_mem_exit:'
    return once(code, marker, '\n'.join(handlers) + '\n' + marker)
