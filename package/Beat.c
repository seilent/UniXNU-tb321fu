// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc_internal.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <arm64/tb321fu_hold.h>
#include <pexpert/pexpert.h>

#define BEAT_SECONDS 60

void native_tb321fu_beat_start(void);
extern int native_tb321fu_clock_write(void);
extern uint32_t system_inshutdown;

static int
beat_callout(proc_t p, void *arg)
{
	if (strncmp(proc_best_name(p), "WindowServer", sizeof("WindowServer")) == 0) {
		tb321fu_server_see(arg, proc_pid(p));
	}
	return PROC_RETURNED;
}

static void
beat_main(__unused void *param, __unused wait_result_t wr)
{
	struct tb321fu_server server = {0};
	int kept = 0;

	thread_set_thread_name(current_thread(), "tb321fu_beat");
	for (; system_inshutdown == 0; delay_for_interval(BEAT_SECONDS, NSEC_PER_SEC)) {
		const int error = native_tb321fu_clock_write();
		if (error != kept) {
			printf("tb321fu clock: kept file error %d\n", error);
			kept = error;
		}
		proc_iterate(PROC_ALLPROCLIST | PROC_NOWAITTRANS, beat_callout, &server, NULL, NULL);
		if (tb321fu_server_alive(&server)) {
			__atomic_fetch_add(&tb321fu_wdt_beats, 1, __ATOMIC_RELAXED);
		}
	}
}

void
native_tb321fu_beat_start(void)
{
	thread_t thread;
	uint32_t hold = 0;

	if (!PE_parse_boot_argn("tb321fu-hold", &hold, sizeof(hold)) || hold != 1) {
		return;
	}
	const kern_return_t status = kernel_thread_start(beat_main, NULL, &thread);
	if (status != KERN_SUCCESS) {
		printf("tb321fu beat: not started (%d)\n", status);
		return;
	}
	thread_deallocate(thread);
}
