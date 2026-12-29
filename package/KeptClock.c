// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/mount.h>
#include <sys/vnode.h>
#include <sys/vnode_if.h>
#include <kern/clock.h>
#include <arm64/tb321fu_hold.h>
#include <pexpert/pexpert.h>
#include "RtcWindows.h"

void native_tb321fu_clock_set(void);
int native_tb321fu_clock_write(void);

static const char path[] = "/private/var/db/tb321fu-time";

static const char *
rtc_read(uint32_t *counter, uint32_t *offset)
{
	vm_offset_t mapped[TB321FU_RTC_WINDOWS];
	const struct tb321fu_rtc_io io = tb321fu_rtc_map(mapped);
	const char *verdict = tb321fu_rtc_read(&io, counter, offset);

	tb321fu_rtc_unmap(mapped);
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
