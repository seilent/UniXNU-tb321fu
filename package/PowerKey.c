// SPDX-License-Identifier: MIT
#include <kern/clock.h>
#include <kern/misc_protos.h>
#include <kern/sched.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <machine/machine_routines.h>
#include <arm64/tb321fu_hold.h>
#include "PowerKey.h"
#include "RtcWindows.h"

void native_tb321fu_key_start(void);
void native_tb321fu_restart(char *why);
extern int reboot_kernel(int howto, char *message);
extern int sync_internal(void);

static uint64_t
key_ms(void)
{
	uint64_t ns;

	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_MSEC;
}

static void
key_restart(void *param, __unused wait_result_t wr)
{
	(void)sync_internal();
	printf("tb321fu power: the restart by the %s returned %d\n", (const char *)param, reboot_kernel(0, param));
}

void
native_tb321fu_restart(char *why)
{
	thread_t thread;

	if (kernel_thread_start(key_restart, why, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}

static void
key_main(__unused void *param, __unused wait_result_t wr)
{
	static vm_offset_t mapped[TB321FU_RTC_WINDOWS];
	static struct tb321fu_key key;
	uint32_t place, subtype;
	bool down = false, last = true;

	thread_set_thread_name(current_thread(), "tb321fu_key");
	const struct tb321fu_rtc_io io = tb321fu_rtc_map(mapped);
	const char *refusal = tb321fu_key_find(&io, &place, &subtype);
	printf("tb321fu key: place %u subtype %x, %s\n", place, subtype, refusal ? refusal : "a hold of 2 s restarts");
	if (refusal) {
		tb321fu_rtc_unmap(mapped);
		return;
	}
	key.seen = key_ms();
	for (;;) {
		const bool read = tb321fu_key_read(&io, place, &down);
		const uint64_t now = key_ms(), since = key.since;

		if (read != last) {
			printf("tb321fu key: status %s\n", read ? "read again" : "unread");
			last = read;
		}
		switch (tb321fu_key_step(&key, now, read, down)) {
		case TB321FU_PRESS_SHORT:
			printf("tb321fu key: pressed for %llu ms\n", now - since);
			break;
		case TB321FU_PRESS_RESTART:
			printf("tb321fu key: held for %llu ms, restart\n", now - since);
			native_tb321fu_restart("power key");
			break;
		case TB321FU_PRESS_RESET:
			printf("tb321fu key: no restart after %llu ms, reset\n", now - since);
			tb321fu_power_restart();
			break;
		default:
			break;
		}
		delay_for_interval(read ? TB321FU_KEY_LOOK_MS : TB321FU_KEY_UNREAD_MS, NSEC_PER_MSEC);
	}
}

void
native_tb321fu_key_start(void)
{
	thread_t thread;
	const kern_return_t status = kernel_thread_start_priority(key_main, NULL, MAXPRI_KERNEL, &thread);

	if (status != KERN_SUCCESS) {
		printf("tb321fu key: not started (%d)\n", status);
		return;
	}
	thread_deallocate(thread);
}
