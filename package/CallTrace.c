// SPDX-License-Identifier: MIT
#include <sys/errno.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kern_memorystatus.h>
#include <sys/proc_internal.h>
#include <sys/reason.h>
#include <sys/signalvar.h>
#include <sys/syscall.h>
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/startup.h>
#include <os/atomic_private.h>
#include <pexpert/pexpert.h>

#define CALLS 256
#define LOOKUPS 256
#define LOOKUP_TEXT 96
#define KILLS 10
#define DESKTOP_EXITS 8

struct failed_call {
	uint64_t arguments[3];
	pid_t pid;
	int error;
	unsigned number;
};

struct failed_lookup {
	pid_t pid;
	int error;
	char path[LOOKUP_TEXT + 1];
};

void native_failed_call(proc_t p, unsigned number, int error, const uint64_t *arguments);
void native_failed_lookup(const char *path, size_t size, int error);
void native_failed_calls_print(proc_t p, int signal);
void native_exit_note(proc_t p, int status);
extern int native_tb321fu_note(const char *text);

static const char traced[] = "usermanagerd";
static const char *const desktop[] = {"WindowServer", "loginwindow", "logind"};
static struct failed_call *calls;
static struct failed_lookup *lookups;
static unsigned call_count, lookup_count, kill_count, desktop_count;

__startup_func
static void
trace_tables(void)
{
	unsigned enabled = 0;

	if (!PE_parse_boot_argn("crash-trace", &enabled, sizeof(enabled)) || enabled != 1) {
		return;
	}
	calls = kalloc_data(CALLS * sizeof(*calls), Z_NOPAGEWAIT | Z_ZERO);
	lookups = kalloc_data(LOOKUPS * sizeof(*lookups), Z_NOPAGEWAIT | Z_ZERO);
	if (!calls || !lookups) {
		printf("tb321fu tables: no memory for the failed calls\n");
	}
}
STARTUP(EARLY_BOOT, STARTUP_RANK_FOURTH, trace_tables);

static int
trace_wanted(proc_t p)
{
	return calls && lookups && strncmp(p->p_comm, traced, sizeof(p->p_comm)) == 0;
}

void
native_failed_call(proc_t p, unsigned number, int error, const uint64_t *arguments)
{
	if (error <= 0 || !trace_wanted(p)) {
		return;
	}
	struct failed_call call = {
		.arguments = {arguments[0], arguments[1], arguments[2]}, .pid = proc_getpid(p), .error = error, .number = number
	};
	if (number == SYS_persona) {
		uint32_t info[3] = {0};
		if (arguments[2] && copyin((user_addr_t)arguments[2], info, sizeof(info)) == 0) {
			call.arguments[1] = (uint64_t)info[0] << 32 | info[2];
			call.arguments[2] = info[1];
		}
	}
	const unsigned called = os_atomic_load(&call_count, relaxed), seen = MIN(called, CALLS);
	for (unsigned i = 0; i < seen; i++) {
		if (calls[i].pid == call.pid && calls[i].number == number && calls[i].error == error &&
		    calls[i].arguments[0] == call.arguments[0] && calls[i].arguments[1] == call.arguments[1] &&
		    (number != SYS_persona || calls[i].arguments[2] == call.arguments[2])) {
			return;
		}
	}
	const unsigned slot = os_atomic_inc_orig(&call_count, relaxed);
	if (slot < CALLS) {
		calls[slot] = call;
	}
}

void
native_failed_lookup(const char *path, size_t size, int error)
{
	proc_t p = current_proc();

	if (!path || !trace_wanted(p)) {
		return;
	}
	struct failed_lookup lookup = {.pid = proc_getpid(p), .error = error};
	const size_t length = strnlen(path, size), skipped = length > LOOKUP_TEXT ? length - LOOKUP_TEXT : 0;
	for (size_t i = skipped; i < length; i++) {
		lookup.path[i - skipped] = path[i];
		if ((unsigned char)path[i] < 0x20) {
			lookup.path[i - skipped] = ' ';
		}
	}
	const unsigned looked = os_atomic_load(&lookup_count, relaxed), seen = MIN(looked, LOOKUPS);
	for (unsigned i = 0; i < seen; i++) {
		if (lookups[i].pid == lookup.pid && lookups[i].error == error &&
		    strncmp(lookups[i].path, lookup.path, sizeof(lookup.path)) == 0) {
			return;
		}
	}
	const unsigned slot = os_atomic_inc_orig(&lookup_count, relaxed);
	if (slot < LOOKUPS) {
		lookups[slot] = lookup;
	}
}

void
native_failed_calls_print(proc_t p, int signal)
{
	if (!signal || hassigprop(signal, SA_CORE) || !trace_wanted(p)) {
		return;
	}
	const unsigned called = os_atomic_load(&call_count, relaxed), looked = os_atomic_load(&lookup_count, relaxed);
	printf("call-trace: %s, %u failed calls, %u failed lookups\n", traced, called, looked);
	for (unsigned i = 0; i < MIN(called, CALLS); i++) {
		printf("call-trace: pid %d call %u error %d, %#llx %#llx %#llx\n", calls[i].pid, calls[i].number, calls[i].error,
		    calls[i].arguments[0], calls[i].arguments[1], calls[i].arguments[2]);
	}
	for (unsigned i = 0; i < MIN(looked, LOOKUPS); i++) {
		printf("call-trace: pid %d lookup error %d %s\n", lookups[i].pid, lookups[i].error, lookups[i].path);
	}
}

void
native_exit_note(proc_t p, int status)
{
	const os_reason_t reason = p->p_exit_reason;
	const unsigned space = reason != OS_REASON_NULL ? reason->osr_namespace : 0;
	const uint64_t code = reason != OS_REASON_NULL ? reason->osr_code : 0;
	const bool killed = space == OS_REASON_JETSAM && code != JETSAM_REASON_MEMORY_IDLE_EXIT &&
	    code != JETSAM_REASON_MEMORY_LONGIDLE_EXIT;
	bool shown = false;

	for (unsigned i = 0; i < sizeof(desktop) / sizeof(desktop[0]); i++) {
		shown = shown || strncmp(p->p_comm, desktop[i], sizeof(p->p_comm)) == 0;
	}
	if (!(shown && os_atomic_inc_orig(&desktop_count, relaxed) < DESKTOP_EXITS) &&
	    !(killed && os_atomic_inc_orig(&kill_count, relaxed) < KILLS)) {
		return;
	}
	clock_sec_t seconds;
	clock_nsec_t rest;
	char text[160];

	clock_get_system_nanotime(&seconds, &rest);
	snprintf(text, sizeof(text), "ended at %llu s: %s %d, status %#x, reason %u code %llu, band %d", (uint64_t)seconds,
	    p->p_comm, proc_getpid(p), status, space, code, p->p_memstat_effectivepriority);
	if (native_tb321fu_note(text) == ENOSPC) {
		printf("tb321fu note: %s\n", text);
	}
}
