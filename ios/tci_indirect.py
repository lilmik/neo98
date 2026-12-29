# SPDX-License-Identifier: GPL-2.0-or-later
"""Follow cached indirect x86 destinations without leaving the TCI loop."""
from tci_variants import once


def mark_indirect(code):
    # Only lookup_and_goto_ptr may chain. Generic exit_tb(NULL, 0) also
    # ends instructions that deliberately return to the CPU loop. Retain
    # the normal exit op so TCG still synchronizes all globals (incl. EIP).
    # NULL + IDX1 is unambiguous: a null TB normally has index 0, and a
    # non-null TB is aligned and uses the low bits for its exit index.
    return once(code, '''        tcg_gen_exit_tb(tcg_ctx, NULL, 0);
#endif
}''', '''        tcg_gen_op1i(tcg_ctx, INDEX_op_exit_tb, TB_EXIT_IDX1);
#endif
}''')


_LOOKUP = r'''
#include "exec/tb-hash.h"

static inline uint8_t *n98_indirect(CPUArchState *env)
{
    CPUState *cpu = env_cpu(env);
#ifdef N98_PATH_PROFILE
    __atomic_fetch_add(&n98_attempts, 1, __ATOMIC_RELAXED);
#endif
    // Start the dependent cache load before checking pending requests.
    target_ulong pc, cs_base;
    uint32_t flags;
    cpu_get_tb_cpu_state(env, &pc, &cs_base, &flags);
    TranslationBlock *tb = cpu->tb_jmp_cache[tb_jmp_cache_hash_func(env->uc, pc)];
    // Leave interrupts, special next-block requests, and last_tb tracking
    // for generated-edge callbacks to the original cpu_exec loop.
    if (unlikely(!tb || cpu_loop_exit_requested(cpu) || cpu->exit_request ||
                 cpu->interrupt_request || cpu->cflags_next_tb != UINT32_MAX ||
                 cpu->singlestep_enabled || HOOK_EXISTS(env->uc, UC_HOOK_EDGE_GENERATED))) {
        return NULL;
    }

    // Mirror only the non-faulting first probe of tb_lookup__cpu_state.
    // Use Unicorn's own slot on every jump, so page flushes and code
    // invalidation never need to update a second cache. A miss goes back
    // to the dispatcher for translation, MMU faults, hooks and linking.
    uint32_t mask = (curr_cflags() & ~CF_CLUSTER_MASK) |
                    ((uint32_t)cpu->cluster_index << CF_CLUSTER_SHIFT);
    if (likely(tb->pc == pc && tb->cs_base == cs_base && tb->flags == flags &&
               tb->trace_vcpu_dstate == *cpu->trace_dstate &&
               (tb_cflags(tb) & (CF_HASH_MASK | CF_INVALID | CF_NOCACHE)) == mask)) {
#ifdef N98_PATH_PROFILE
        __atomic_fetch_add(&n98_chained, 1, __ATOMIC_RELAXED);
#endif
        cpu->can_do_io = 1;
        return tb->tc.ptr;
    }
    return NULL;
}
'''


def indirect(code):
    # Re-enter at byte zero, including the normal per-block budget check
    # and any hooks. The current frame is also used by direct goto_tb.
    marker = '#include "exec/helper-proto.h"'
    code = once(code, marker, marker + _LOOKUP)
    return once(code, '''            ret = *(uint64_t *)tb_ptr;
            goto exit;''', '''            memcpy(&ret, tb_ptr, sizeof(ret));
            if (ret == TB_EXIT_IDX1) {
            n98_chain:
                tb_ptr = n98_indirect(env);
                if (tb_ptr) {
                    N98_NEXT();
                }
                ret = 0;
            }
            goto exit;''')


# Match the common tail of register jumps and returns before replacing
# opcode headers. All original headers remain legal entry points. Never
# fuse over a memory access, helper or budget check.
SELECT_EXIT = r'''
    if (op == INDEX_op_st_i64 && size == 8 && s == TCG_AREG0 &&
        n98_u32(p + 4) == offsetof(CPUArchState, eip)) {
        const uint8_t *q = p + 8;
        unsigned target = N98_exit;
        if (end - q >= 15 && q[0] == INDEX_op_movi_i32 && q[1] == 7 && q[2] == d &&
            q[7] == INDEX_op_st_i32 && q[8] == 8 && q[9] == d && q[10] == TCG_AREG0 &&
            n98_u32(q + 11) == offsetof(CPUArchState, cc_op)) {
            target = N98_cc_exit;
            q += 15;
        }
        if (end - q >= 10 && q[0] == INDEX_op_exit_tb && q[1] == 10 &&
            n98_u64(q + 2) == TB_EXIT_IDX1) return target + d;
    }
'''
