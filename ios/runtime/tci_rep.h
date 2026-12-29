// SPDX-License-Identifier: GPL-2.0-or-later
// Included in the i386 translator only in the REP experiment. A regular
// TCG helper call synchronizes guest registers on both sides of the call.
#include "tci_memory.h"

void HELPER(neo98_rep)(CPUX86State *env, uint32_t oi, uint32_t copy, uint64_t pc)
{
    CPUState *cpu = env_cpu(env);
    CPUNegativeOffsetState *neg = env_neg(env);
    uc_engine *uc = env->uc;
    uint32_t count = env->regs[R_ECX], src = env->regs[R_ESI], dst = env->regs[R_EDI];
    if (count < 4 || env->df != 1 || neg->neo98_budget <= 0 ||
        cpu_loop_exit_requested(cpu) || cpu->interrupt_request || cpu->exit_request ||
        uc->stop_request || uc_addr_is_exit(uc, pc) ||
        HOOK_EXISTS_BOUNDED(uc, UC_HOOK_CODE, pc) ||
        HOOK_EXISTS_BOUNDED(uc, UC_HOOK_BLOCK, pc) ||
        env->segs[R_ES].base || (copy && env->segs[R_DS].base)) {
        return;
    }

    // Leave one element for the original instruction, including its
    // memory polls and branch. Thus the helper can't advance to a new
    // page and then fault halfway through a translated block. Each extra
    // element replaces exactly one future entry to this REP block.
    unsigned width = memop_size(get_memop(oi));
    unsigned room = TARGET_PAGE_SIZE - (dst & (TARGET_PAGE_SIZE - 1));
    if (copy) {
        room = MIN(room, TARGET_PAGE_SIZE - (src & (TARGET_PAGE_SIZE - 1)));
    }
    unsigned elements = MIN(count, room / width);
    if (elements < 4) return;
    unsigned extra = MIN(elements - 1, (unsigned)neg->neo98_budget);
    unsigned bytes = extra * width;

    // Probe only already valid ordinary RAM. A TLB miss, code/dirty page,
    // MMIO, memory hook, snapshot or protection change stays scalar.
    uint8_t *to = neo98_tci_ram(env, dst, oi, true);
    if (!to) return;
    if (copy) {
        const uint8_t *from = neo98_tci_ram(env, src, oi, false);
        // Compare host ranges too, since distinct guest pages can alias.
        if (!from || ((uintptr_t)to - (uintptr_t)from < bytes) ||
                     ((uintptr_t)from - (uintptr_t)to < bytes)) return;
        memcpy(to, from, bytes);
        env->regs[R_ESI] = src + bytes;
    } else if (width == 1) {
        memset(to, (uint8_t)env->regs[R_EAX], bytes);
    } else {
        // The guest destination need not be aligned, even for STOSD.
        uint32_t value = env->regs[R_EAX];
#ifdef __APPLE__
        memset_pattern4(to, &value, bytes);
#else
        for (size_t i = 0; i < extra; ++i) {
            memcpy(to + 4 * i, &value, 4);
        }
#endif
    }
    env->regs[R_EDI] = dst + bytes;
    env->regs[R_ECX] = count - extra;
    neg->neo98_budget -= (int32_t)extra;
#ifdef N98_PATH_PROFILE
    extern uint64_t n98_skipped, n98_copied, n98_filled;
    __atomic_fetch_add(&n98_skipped, extra, __ATOMIC_RELAXED);
    __atomic_fetch_add(copy ? &n98_copied : &n98_filled, bytes, __ATOMIC_RELAXED);
#endif
}

static void gen_neo98_rep(DisasContext *s, MemOp ot, bool copy, target_ulong pc)
{
    // Specialize only repeated entries into a flat 32-bit string operation.
    // The first trip through a longer TB and all single steps stay original.
    if (s->base.pc_first != pc || !s->code32 || CODE64(s) || s->aflag != MO_32 ||
        (ot != MO_8 && ot != MO_32) || s->override >= 0 || !s->jmp_opt ||
        (tb_cflags(s->base.tb) & (CF_USE_ICOUNT | CF_COUNT_MASK | CF_LAST_IO | CF_NOCACHE))) return;
    TCGContext *ctx = s->uc->tcg_ctx;
    TCGv_i32 oi = tcg_const_i32(ctx, make_memop_idx(ot | MO_LE, s->mem_index));
    TCGv_i32 movs = tcg_const_i32(ctx, copy);
    TCGv_i64 addr = tcg_const_i64(ctx, pc);
    gen_helper_neo98_rep(ctx, ctx->cpu_env, oi, movs, addr);
    tcg_temp_free_i64(ctx, addr);
    tcg_temp_free_i32(ctx, movs);
    tcg_temp_free_i32(ctx, oi);
}
