// SPDX-License-Identifier: GPL-2.0-or-later
// Fast subset of neo98_tci_ram for an ordinary unflagged RAM hit on both
// the x86 TLB and the live region cache. Probe both using the virtual page:
// only a validated identity translation can use the result. Non-identity
// translations and cache misses run the complete original memory handler.
static inline void *n98_ram_hit(CPUArchState *env, target_ulong addr,
                                unsigned width, bool store)
{
    const uc_engine *uc = env->uc;
    target_ulong page = addr & TARGET_PAGE_MASK;
    const unsigned slot = (page >> TARGET_PAGE_BITS) & (NEO98_UC_MAP_CACHE - 1);
    const struct neo98_map_entry *cached = &uc->neo98_map_cache[slot];
    const CPUTLBEntry *entry = tlb_entry(env, MMU_KNOSMAP_IDX, addr);
    target_ulong tag = store ? tlb_addr_write(entry) : entry->addr_read;
    if (unlikely(cached->generation != uc->neo98_map_generation || cached->page != page ||
                 tag != page || entry->paddr != page ||
                 (addr & (TARGET_PAGE_SIZE - 1)) > TARGET_PAGE_SIZE - width ||
                 HOOK_EXISTS(uc, UC_HOOK_MEM_READ) || HOOK_EXISTS(uc, UC_HOOK_MEM_READ_AFTER) ||
                 HOOK_EXISTS(uc, UC_HOOK_MEM_WRITE) || uc->snapshot_level)) return NULL;
    // Read UC permissions on each access. A permission change may leave
    // the page table and the region generation unchanged.
    const MemoryRegion *mr = cached->mr;
    if (unlikely(!mr || !mr->ram || !(mr->perms & (store ? UC_PROT_WRITE : UC_PROT_READ)))) return NULL;
    return (void *)(entry->addend + (uintptr_t)addr);
}
