// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Metal/Metal.h>
#import <mach/mach.h>
namespace HostMetal {
// A VM-backed screen lease may have a pitch different from the IOSurface.
// Validate the entire page-rounded range before lending it to Metal. The host
// must drain outstanding GPU work before returning the underlying lease.
inline id<MTLBuffer> SharedPages(id<MTLDevice> device, const unsigned char *bits, NSUInteger bytesUsed,
                                 NSUInteger &offset, bool writable)
{
    const auto address = reinterpret_cast<vm_address_t>(bits);
    const vm_address_t base = address & ~vm_address_t(vm_page_size - 1);
    offset = address - base;
    const NSUInteger bytes = offset + bytesUsed;
    const NSUInteger length = (bytes + vm_page_size - 1) & ~NSUInteger(vm_page_size - 1);
    if (length > device.maxBufferLength || base > UINTPTR_MAX - length) return nil;
    vm_address_t start = base;
    vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    const auto status = vm_region_64(mach_task_self(), &start, &size, VM_REGION_BASIC_INFO_64,
                                     reinterpret_cast<vm_region_info_t>(&info), &count, &object);
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    if (status != KERN_SUCCESS || start > base || (info.protection & VM_PROT_READ) == 0 ||
        (writable && !(info.protection & VM_PROT_WRITE)) || length > size || base - start > size - length || offset % 4) return nil;
    return [device newBufferWithBytesNoCopy:reinterpret_cast<void *>(base) length:length
                                   options:MTLResourceStorageModeShared deallocator:nil];
}
} // namespace HostMetal
