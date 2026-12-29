# SPDX-License-Identifier: GPL-2.0-or-later
"""Measured hot paths on top of the mobile PATHS interpreter."""
from tci_variants import once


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

''' + marker)


def permissions(code):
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
