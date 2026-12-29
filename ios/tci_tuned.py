# SPDX-License-Identifier: GPL-2.0-or-later
"""Measured hot paths on top of the mobile PATHS interpreter."""
from tci_variants import once


def compact_cache(code):
    """Use the same bytecode alignment for the allocator and duplicate rollback."""
    # These are interpreted data, never host instructions. Leave the CPU cache
    # discovery and the other Unicorn variants untouched. The pinned backend
    # reads this field only in tcg_tb_alloc and tb_gen_code's undo path.
    return once(code, '    uc->qemu_icache_linesize = isize;',
                '    uc->qemu_icache_linesize = MIN(isize, 16);')


def dispatch(code):
    # A whole-page RAM range uses exactly one physical section. Reject a
    # subpage, split, replaced or otherwise different section. No cached
    # pointer survives this call (section storage can move on insertion).
    marker = '/* Called from RCU critical section */\nstatic MemoryRegionSection *address_space_lookup_region'
    return once(code, marker, '''bool neo98_update_section(MemoryRegionSection *old, bool readonly)
{
    AddressSpaceDispatch *d = flatview_to_dispatch(old->fv);
    MemoryRegionSection *current = phys_page_find(d, old->offset_within_address_space);
    if (!MemoryRegionSection_eq(current, old)) return false;
    current->readonly = readonly;
    return true;
}

/* Only remove a whole RAM section mapped by ordinary bottom-level
 * leaves. A larger leaf would need splitting on a later partial reuse.
 * Check BOTH sets of indices before changing any of them. */
static bool neo98_page_leaves(AddressSpaceDispatch *d, MemoryRegionSection *s)
{
    hwaddr addr = s->offset_within_address_space, bytes = int128_getlo(s->size);
    if (!s->mr->ram || !s->mr->ram_block || s->mr->subpage || s->offset_within_region ||
        int128_gethi(s->size) || !bytes || ((addr | bytes) & ~TARGET_PAGE_MASK) ||
        (bytes >> TARGET_PAGE_BITS) >= P_L2_SIZE || addr + bytes < addr ||
        !int128_eq(s->size, s->mr->size) || s->mr->addr != addr) return false;
    for (hwaddr offset = 0; offset < bytes; offset += TARGET_PAGE_SIZE)
        if (phys_page_find(d, addr + offset) != s) return false;
    return true;
}

bool neo98_remove_section(MemoryRegionSection *old)
{
    AddressSpaceDispatch *d = flatview_to_dispatch(old->fv);
    MemoryRegionSection *slot = phys_page_find(d, old->offset_within_address_space);
    MemoryRegionSection *last = &d->map.sections[d->map.sections_nb - 1];
    if (!MemoryRegionSection_eq(slot, old) || !neo98_page_leaves(d, slot) ||
        (last != slot && (last->fv != old->fv || !neo98_page_leaves(d, last)))) return false;

    d->mru_section = NULL;
    phys_page_set(d, slot->offset_within_address_space >> TARGET_PAGE_BITS,
                  int128_getlo(slot->size) >> TARGET_PAGE_BITS, PHYS_SECTION_UNASSIGNED);
    /* Keep section indices dense. The normal commit listener flushes the TLB. */
    if (last != slot) {
        *slot = *last;
        phys_page_set(d, slot->offset_within_address_space >> TARGET_PAGE_BITS,
                      int128_getlo(slot->size) >> TARGET_PAGE_BITS, slot - d->map.sections);
    }
    --d->map.sections_nb;
    return true;
}

''' + marker)


def permissions(code):
    code = remove_ram(code)
    # Reuse the eligibility checks and binary search from neo98_insert_ram.
    # Host writes to read-only import slots flip readonly twice per slot.
    # Preserve both transactions, map generation updates and TLB flushes.
    marker = '    if ((low && addrrange_intersects(range, fv->ranges[low-1].addr)) ||'
    return once(code, marker, '''    if (low < fv->nr && mr->ram && !root->readonly &&
        !int128_gethi(range.size) && fv->ranges[low].mr == mr &&
        !fv->ranges[low].offset_in_region && fv->ranges[low].readonly != mr->readonly &&
        addrrange_equal(range, fv->ranges[low].addr)) {
        extern bool neo98_update_section(MemoryRegionSection *, bool);
        MemoryRegionSection old = section_from_flat_range(&fv->ranges[low], fv);
        if (neo98_update_section(&old, mr->readonly)) {
            fv->ranges[low].readonly = mr->readonly;
            return true;
        }
    }
''' + marker)


def remove_ram(code):
    """Reuse the live view for independent, whole RAM removals only."""
    signature = 'static void memory_region_transaction_commit(MemoryRegion *mr)\n{'
    code = once(code, signature, '''static bool neo98_remove_ram(FlatView *fv, MemoryRegion *root, MemoryRegion *mr)
{
    struct uc_struct *uc = root->uc;
    MemoryListener *listener;
    MemoryRegion *other;
    unsigned low = 0, high = fv->nr;
    AddrRange range = addrrange_make(int128_make64(mr->addr), mr->size);
    if (root != uc->system_memory || fv->root != root || uc->snapshot_level ||
        !root->enabled || root->terminates || root->addr || !mr->enabled || mr->container ||
        !mr->terminates || !mr->ram || !QTAILQ_EMPTY(&mr->subregions) ||
        memory_region_get_flatview_root(root) != root) return false;
    QTAILQ_FOREACH(listener, &uc->address_space_memory.listeners, link_as)
        if (listener->region_add || listener->region_del || listener->region_nop) return false;
    /* The old view cannot tell us whether removal uncovers a lower layer. */
    QTAILQ_FOREACH(other, &root->subregions, subregions_link) {
        AddrRange sibling = addrrange_make(int128_make64(other->addr), other->size);
        if (addrrange_intersects(range, sibling)) return false;
    }
    while (low < high) {
        unsigned mid = low + (high - low) / 2;
        if (int128_lt(fv->ranges[mid].addr.start, range.start)) low = mid + 1;
        else high = mid;
    }
    if (low == fv->nr || fv->ranges[low].mr != mr ||
        !addrrange_equal(range, fv->ranges[low].addr)) return false;
    extern bool neo98_remove_section(MemoryRegionSection *);
    MemoryRegionSection old = section_from_flat_range(&fv->ranges[low], fv);
    if (!neo98_remove_section(&old)) return false;
    --fv->nr;
    memmove(fv->ranges + low, fv->ranges + low + 1, (fv->nr - low) * sizeof(FlatRange));
    return true;
}

static void neo98_commit(MemoryRegion *mr, MemoryRegion *removed)
{''')
    code = once(code, '        if (!fv || !flatview_update(fv, mr)) {',
                '''        if (!fv || !(removed ? neo98_remove_ram(fv, mr, removed)
                             : flatview_update(fv, mr))) {''')
    marker = 'static void memory_region_destructor_none(MemoryRegion *mr)'
    code = once(code, marker, signature + '''
    neo98_commit(mr, NULL);
}

''' + marker)
    marker = '    memory_region_transaction_commit(mr);\n}\n\nstatic int cmp_flatrange_addr'
    return once(code, marker, marker.replace('memory_region_transaction_commit(mr)',
                                             'neo98_commit(mr, subregion)'))


# Match exact dependencies on the original (pre-threading) headers.
# Intermediate writes survive in R0..3. No generic helper, guest memory
# operation, flags write, budget check or branch is consumed.
SELECT = r'''
    if (op == INDEX_op_ld_i64 && size == 8) {
        const uint8_t *q = p + 8;
        if (s == TCG_AREG0 && n98_ext(q, end, d) && q[2] == d)
            return N98_load32 + d;
        if (s == TCG_REG_CALL_STACK && end - q >= 8 && q[0] == INDEX_op_st_i64 &&
            q[1] == 8 && q[2] == d && q[3] == TCG_AREG0)
            return N98_restore + d;
    }
    if (op == INDEX_op_sub_i64 && d == s && n98_ext(p + size, end, d) && p[size + 2] == d) {
        if (size == 13 && p[4] == TCG_CONST) return N98_decrement + d;
        if (size == 5 && p[4] < 4) return N98_difference + 4 * d + p[4];
    }
    if (op == INDEX_op_movi_i32 && size == 7 && end - p >= 15 &&
        p[7] == INDEX_op_st_i64 && p[8] == 8 && p[9] == d && p[10] == TCG_AREG0)
        return N98_save64 + d;
'''


def add_handlers(groups):
    for d in range(4):
        groups.setdefault('load32', []).append((10,
            f'h{d} = (uint32_t)n98_u64((const uint8_t *)env + (int32_t)n98_u32(tb_ptr + 2));'))
        groups.setdefault('restore', []).append((14,
            f'h{d} = n98_u64((const uint8_t *)(sp_value + (int32_t)n98_u32(tb_ptr + 2))); '
            f'n98_store((uintptr_t)env + (int32_t)n98_u32(tb_ptr + 10), h{d}, 8);'))
        groups.setdefault('save64', []).append((13, f'h{d} = n98_u32(tb_ptr + 1); '
            f'n98_store((uintptr_t)env + (int32_t)n98_u32(tb_ptr + 9), h{d}, 8);'))
        groups.setdefault('decrement', []).append((15, f'h{d} = (uint32_t)(h{d} - n98_u64(tb_ptr + 3));'))
        for e in range(4):
            groups.setdefault('difference', []).append((7, f'h{d} = (uint32_t)(h{d} - h{e});'))
