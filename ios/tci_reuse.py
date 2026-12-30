# SPDX-License-Identifier: GPL-2.0-or-later
"""Reduce per-block storage without retaining invalid blocks or growing the arena."""
from tci_variants import once


def entry(code):
    # Keep the full guest PC, including segment base. The common x86 path
    # has no delay slot. The generic delay-slot fallback is unchanged.
    start = code.index('        TCGLabel *run = gen_new_label(tcg_ctx);')
    end = code.index('        return;', start)
    if 'gen_helper_neo98_tb_slow(tcg_ctx, puc, pc);' not in code[start:end]:
        raise ValueError('Unexpected slow budget helper')
    return code[:start] + '        tcg_gen_op1i(tcg_ctx, INDEX_op_neo98_check, tb->pc);\n' + code[end:]


def encoder(code):
    # This operand used to be a relocation to the code after the slow
    # helper call. It is now an immediate and has no TCGLabel reference.
    return once(code, '    case INDEX_op_neo98_check:\n    case INDEX_op_br:',
                '    case INDEX_op_neo98_check:\n        tcg_out64(s, args[0]);\n        break;\n'
                '    case INDEX_op_br:')


def interpreter(code):
    # A single call site in the precompiled interpreter replaces the
    # variable-length bytecode setting up this call in every translated block.
    # Restore GETPC at the check itself, before the first guest instruction.
    return once(code, '''            label = tci_read_label(&tb_ptr);
            tci_assert(tb_ptr == old_code_ptr + op_size);
            if (!((neg->icount_decr.u32 | budget) & 0x80000000u)) {
                tb_ptr = (uint8_t *)label;
            }''', '''            if (unlikely((neg->icount_decr.u32 | budget) & 0x80000000u)) {
                uint64_t pc;
                memcpy(&pc, tb_ptr, sizeof(pc));
                tci_tb_ptr = (uintptr_t)(tb_ptr - 2);
                HELPER(neo98_tb_slow)(env->uc, pc);
            }
            tb_ptr += sizeof(uint64_t);''')
