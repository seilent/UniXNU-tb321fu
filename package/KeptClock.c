// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/mount.h>
#include <sys/vnode.h>
#include <sys/vnode_if.h>
#include <kern/clock.h>
#include <vm/memory_types.h>
#include <arm64/tb321fu_hold.h>
#include <pexpert/pexpert.h>
#include "Rtc.h"

extern vm_offset_t ml_io_map_unmappable(vm_offset_t phys_addr, vm_size_t size, unsigned int flags);
extern void ml_io_unmap(vm_offset_t addr, vm_size_t sz);
void native_tb321fu_clock_set(void);
int native_tb321fu_clock_write(void);

static const char path[] = "/private/var/db/tb321fu-time";
static const struct {
	uint64_t base;
	uint32_t bytes;
} windows[] = {{TB321FU_RTC_CORE, TB321FU_RTC_CORE_BYTES}, {TB321FU_RTC_OWNERS, TB321FU_RTC_OWNERS_BYTES},
	       {TB321FU_RTC_CHANNELS, TB321FU_RTC_CHANNELS_BYTES}};
#define WINDOWS (sizeof(windows) / sizeof(windows[0]))

static vm_offset_t
rtc_address(void *context, uint64_t address)
{
	const vm_offset_t *mapped = context;

	for (size_t i = 0; i < WINDOWS; i++) {
		if (address >= windows[i].base && address - windows[i].base < windows[i].bytes) {
			return mapped[i] + (vm_offset_t)(address - windows[i].base);
		}
	}
	panic("tb321fu rtc: %#llx is in no window", address);
}

static uint32_t
rtc_word(void *context, uint64_t address)
{
	uint32_t value;

	__asm__ volatile("ldr %w0, [%1]\n\tdsb sy" : "=r"(value) : "r"(rtc_address(context, address)) : "memory");
	return value;
}

static void
rtc_command(void *context, uint64_t address, uint32_t value)
{
	__asm__ volatile("dsb sy\n\tstr %w0, [%1]" :: "r"(value), "r"(rtc_address(context, address)) : "memory");
}

static const char *
rtc_read(uint32_t *counter, uint32_t *offset)
{
	vm_offset_t mapped[WINDOWS];

	for (size_t i = 0; i < WINDOWS; i++) {
		mapped[i] = ml_io_map_unmappable((vm_offset_t)windows[i].base, windows[i].bytes, VM_WIMG_IO);
	}
	const struct tb321fu_rtc_io io = {.context = mapped, .read = rtc_word, .write = rtc_command};
	const char *verdict = tb321fu_rtc_read(&io, counter, offset);
	for (size_t i = 0; i < WINDOWS; i++) {
		ml_io_unmap(mapped[i], windows[i].bytes);
	}
	return verdict;
}

void
native_tb321fu_clock_set(void)
{
	const vfs_context_t ctx = vfs_context_kernel();
	char text[16] = "";
	uint32_t hold = 0, counter = 0, offset = 0;
	vnode_t vp = NULLVP;
	clock_sec_t now;
	clock_usec_t part;
	int resid = 0;

	if (!PE_parse_boot_argn("tb321fu-hold", &hold, sizeof(hold)) || hold != 1) {
		return;
	}
	clock_get_calendar_microtime(&now, &part);
	int error = vnode_open(path, FREAD | O_NOFOLLOW, 0, 0, &vp, ctx);
	if (!error) {
		error = vn_rdwr(UIO_READ, vp, text, sizeof(text), 0, UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid,
		    vfs_context_proc(ctx));
		(void)vnode_close(vp, FREAD, ctx);
	}
	const uint64_t kept = error ? 0 : tb321fu_clock_next(now, text, (uint32_t)sizeof(text) - (uint32_t)resid);
	const char *verdict = rtc_read(&counter, &offset);
	const bool taken = !verdict && tb321fu_rtc_taken(now, kept, counter + offset);
	const uint64_t next = taken ? counter + offset : kept;
	if (next) {
		clock_set_calendar_microtime((clock_sec_t)next, taken ? USEC_PER_SEC / 2 : 0);
	}
	printf("tb321fu rtc: counter %u offset %u, %s\n", counter, offset, verdict ? verdict : taken ? "taken" : "not taken");
	printf("tb321fu clock: %llu at the start, kept file error %d, set to %llu\n", (uint64_t)now, error, next);
}

int
native_tb321fu_clock_write(void)
{
	const vfs_context_t ctx = vfs_context_kernel();
	char text[16];
	vnode_t vp = NULLVP;
	clock_sec_t now;
	clock_usec_t part;
	int resid = 0;

	clock_get_calendar_microtime(&now, &part);
	const int bytes = snprintf(text, sizeof(text), "%llu\n", (uint64_t)now);
	int error = vnode_open(path, O_CREAT | FWRITE | O_NOFOLLOW, 0644, 0, &vp, ctx);
	if (error) {
		return error;
	}
	error = vn_rdwr(UIO_WRITE, vp, text, bytes, 0, UIO_SYSSPACE, IO_NOAUTH | IO_UNIT, vfs_context_ucred(ctx), &resid,
	    vfs_context_proc(ctx));
	if (!error && resid) {
		error = EIO;
	}
	if (!error) {
		error = VNOP_FSYNC(vp, MNT_WAIT, ctx);
	}
	const int closed = vnode_close(vp, FWRITE, ctx);
	return error ? error : closed;
}
