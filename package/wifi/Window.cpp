// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include "DmaWords.h"

extern "C" volatile uint32_t native_ufs_wifi_stream __attribute__((weak_import));
extern "C" uint64_t *native_ufs_wifi_tables __attribute__((weak_import));
extern "C" const char *native_ufs_wifi_error __attribute__((weak_import));
extern "C" void flush_dcache64(addr64_t addr, unsigned count, int phys);

static const uint32_t kCpuPage = 0x4000, kStreamReady = 1u << 31;

wifi::DmaWindow wifi::window;

static const char *pagesRead(IOBufferMemoryDescriptor *memory, uint64_t *leaves)
{
    uint32_t page = 0;
    while (page < wifi::kWindowPages) {
        IOByteCount length = 0;
        const uint64_t physical = memory->getPhysicalSegment(page * wifi::kPageBytes, &length, kIOMemoryMapperNone);
        const uint64_t count = length / wifi::kPageBytes;
        if (!count) {
            return "window page";
        }
        for (uint64_t at = 0; at < count && page < wifi::kWindowPages; at++, page++) {
            if (!wifi::pageRight(physical + at * wifi::kPageBytes)) {
                return "window page";
            }
            if (leaves) {
                leaves[page] = wifi::leafWord(physical + at * wifi::kPageBytes);
            }
        }
    }
    return nullptr;
}

const char *wifi::windowOn(void)
{
    const uint32_t stream = &native_ufs_wifi_stream ? native_ufs_wifi_stream : 0;
    uint64_t *tables = &native_ufs_wifi_tables ? native_ufs_wifi_tables : nullptr;
    const char *error = &native_ufs_wifi_error ? native_ufs_wifi_error : nullptr;
    if (!(stream & kStreamReady) || !tables) {
        printf("tb321fu wifi: stream %08x, %.32s\n", stream, error ? error : "absent");
        return "stream";
    }
    if (window.cpu) {
        return nullptr;
    }
    IOBufferMemoryDescriptor *memory = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryMapperNone),
        kWindowBytes, kCpuPage);
    uint8_t *cpu = memory ? static_cast<uint8_t *>(memory->getBytesNoCopy()) : nullptr;
    const char *verdict = cpu ? pagesRead(memory, nullptr) : "window memory";
    uint64_t *leaves = tables + kFirstLeaf;
    if (verdict) {
        OSSafeReleaseNULL(memory);
        return verdict;
    }
    bzero(cpu, kWindowBytes);
    flush_dcache64(reinterpret_cast<addr64_t>(cpu), kWindowBytes, false);
    pagesRead(memory, leaves);
    flush_dcache64(reinterpret_cast<addr64_t>(leaves), kWindowPages * sizeof(uint64_t), false);
    uint32_t runs = 0;
    for (uint32_t page = 0; page < kWindowPages; page++) {
        runs += !page || leaves[page] != leaves[page - 1] + kPageBytes;
    }
    window = {cpu, kWindowIova, kWindowBytes};
    printf("tb321fu wifi: window %u MiB at %08x, pages %u in %u runs, group %u bank %u\n", kWindowBytes >> 20,
           kWindowIova, kWindowPages, runs, stream & 0xffff, stream >> 16 & 0x7fff);
    return nullptr;
}
