// SPDX-License-Identifier: MIT
#pragma once
#include <kern/debug.h>
#include <vm/memory_types.h>
#include "Rtc.h"

#define TB321FU_RTC_WINDOWS 3U

extern vm_offset_t ml_io_map_unmappable(vm_offset_t phys_addr, vm_size_t size, unsigned int flags);
extern void ml_io_unmap(vm_offset_t addr, vm_size_t sz);

static const struct {
	uint64_t base;
	uint32_t bytes;
} tb321fu_rtc_windows[TB321FU_RTC_WINDOWS] = {{TB321FU_RTC_CORE, TB321FU_RTC_CORE_BYTES},
	       {TB321FU_RTC_OWNERS, TB321FU_RTC_OWNERS_BYTES}, {TB321FU_RTC_CHANNELS, TB321FU_RTC_CHANNELS_BYTES}};

static vm_offset_t
tb321fu_rtc_address(void *context, uint64_t address)
{
	const vm_offset_t *mapped = context;

	for (size_t i = 0; i < TB321FU_RTC_WINDOWS; i++) {
		const uint64_t base = tb321fu_rtc_windows[i].base;

		if (address >= base && address - base < tb321fu_rtc_windows[i].bytes) {
			return mapped[i] + (vm_offset_t)(address - base);
		}
	}
	panic("tb321fu rtc: %#llx is in no window", address);
}

static uint32_t
tb321fu_rtc_word(void *context, uint64_t address)
{
	uint32_t value;

	__asm__ volatile("ldr %w0, [%1]\n\tdsb sy" : "=r"(value) : "r"(tb321fu_rtc_address(context, address)) : "memory");
	return value;
}

static void
tb321fu_rtc_command(void *context, uint64_t address, uint32_t value)
{
	__asm__ volatile("dsb sy\n\tstr %w0, [%1]" :: "r"(value), "r"(tb321fu_rtc_address(context, address)) : "memory");
}

static struct tb321fu_rtc_io
tb321fu_rtc_map(vm_offset_t mapped[TB321FU_RTC_WINDOWS])
{
	for (size_t i = 0; i < TB321FU_RTC_WINDOWS; i++) {
		mapped[i] = ml_io_map_unmappable((vm_offset_t)tb321fu_rtc_windows[i].base, tb321fu_rtc_windows[i].bytes,
		    VM_WIMG_IO);
	}
	return (struct tb321fu_rtc_io){.context = mapped, .read = tb321fu_rtc_word, .write = tb321fu_rtc_command};
}

static void
tb321fu_rtc_unmap(const vm_offset_t mapped[TB321FU_RTC_WINDOWS])
{
	for (size_t i = 0; i < TB321FU_RTC_WINDOWS; i++) {
		ml_io_unmap(mapped[i], tb321fu_rtc_windows[i].bytes);
	}
}
