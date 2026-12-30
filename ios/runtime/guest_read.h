// SPDX-License-Identifier: GPL-2.0-or-later
// Physical reads by native API implementations. This is not a translation
// path for guest instructions. Use only the current, simple, readable RAM
// mapping and never cache its address across another emulation operation.
const unsigned char *uc_neo98_read_span(uc_engine *uc, unsigned address, unsigned size)
{
    if (!size || size > 4096 - (address & 4095) || uc->snapshot_level ||
        HOOK_EXISTS(uc, UC_HOOK_MEM_READ) || HOOK_EXISTS(uc, UC_HOOK_MEM_READ_AFTER) ||
        HOOK_EXISTS(uc, UC_HOOK_MEM_WRITE)) return NULL;
    MemoryRegion *mr = uc->memory_mapping(uc, address);
    if (!mr || !mr->ram || !mr->enabled || mr->subpage || mr->is_iommu ||
        mr->container != uc->system_memory || !QTAILQ_EMPTY(&mr->subregions) ||
        !(mr->perms & UC_PROT_READ) || address < mr->addr || (uint64_t)address + size > mr->end)
        return NULL;
    const RAMBlock *block = mr->ram_block;
    const uint64_t offset = address - mr->addr;
    if (!block || block->mr != mr || !block->host || offset + size > block->used_length)
        return NULL;
    return block->host + offset;
}
