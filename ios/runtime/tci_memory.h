// SPDX-License-Identifier: GPL-2.0-or-later
#include "exec/memory.h"

// Use the same Unicorn soft-MMU tags as the arm64 emitter. Only valid
// unflagged RAM on a single page is eligible. An exact tag comparison
// rejects invalid, I/O, clean/code and watched mappings.
static inline void *neo98_tci_ram(CPUArchState *env, target_ulong addr,
                                  TCGMemOpIdx oi, bool store)
{
    const MemOp op = get_memop(oi);
    if (unlikely((addr & (TARGET_PAGE_SIZE - 1)) > TARGET_PAGE_SIZE - memop_size(op) ||
                 (addr & ((1u << get_alignment_bits(op)) - 1)))) {
        return NULL;
    }
    const CPUTLBEntry *entry = tlb_entry(env, get_mmuidx(oi), addr);
    const target_ulong tag = store ? tlb_addr_write(entry) : entry->addr_read;
    if (unlikely(tag != (addr & TARGET_PAGE_MASK))) {
        return NULL;
    }
    // Hooks can be installed between two invocations of a cached block.
    // Honor them at execution time, including post-read observers.
    if (unlikely(HOOK_EXISTS(env->uc, UC_HOOK_MEM_READ) ||
                 HOOK_EXISTS(env->uc, UC_HOOK_MEM_READ_AFTER) ||
                 HOOK_EXISTS(env->uc, UC_HOOK_MEM_WRITE) || env->uc->snapshot_level)) {
        return NULL;
    }
    // A valid x86 page-table entry can have stricter permissions in
    // Unicorn's host mapping, including after a guest protection change.
    const hwaddr physical = entry->paddr | (addr & ~TARGET_PAGE_MASK);
    // Probe Unicorn's existing page cache in place. A miss still goes
    // through memory_mapping, including after a region transaction.
    struct uc_struct *uc = env->uc;
    const hwaddr page = physical & ~(hwaddr)(TARGET_PAGE_SIZE - 1);
    const unsigned slot = (page >> TARGET_PAGE_BITS) & (NEO98_UC_MAP_CACHE - 1);
    const struct neo98_map_entry *cached = &uc->neo98_map_cache[slot];
    const MemoryRegion *mr = likely(cached->generation == uc->neo98_map_generation &&
                                    cached->page == page)
        ? cached->mr : uc->memory_mapping(uc, physical);
    if (unlikely(!mr || !mr->ram || !(mr->perms & (store ? UC_PROT_WRITE : UC_PROT_READ)))) {
        return NULL;
    }
    return (void *)(entry->addend + (uintptr_t)addr);
}
