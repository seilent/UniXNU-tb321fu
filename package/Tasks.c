// SPDX-License-Identifier: GPL-2.0-or-later
#include <arm/cpu_data_internal.h>
#include <kern/clock.h>
#include <kern/counter.h>
#include <kern/cpu_data.h>
#include <kern/cpu_number.h>
#include <kern/debug.h>
#include <kern/kalloc.h>
#include <kern/kcdata.h>
#include <kern/misc_protos.h>
#include <kern/processor.h>
#include <kern/queue.h>
#include <kern/recount.h>
#include <kern/sched_prim.h>
#include <kern/spl.h>
#include <kern/startup.h>
#include <kern/task.h>
#include <kern/tb321fu_front.h>
#include <kern/tb321fu_leave.h>
#include <kern/tb321fu_take.h>
#include <kern/tb321fu_wake.h>
#include <kern/thread.h>
#include <kern/waitq.h>
#include <mach/machine.h>
#include <mach/thread_info.h>
#include <machine/machine_routines.h>
#include <os/atomic_private.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include <sys/errno.h>
#include <vm/pmap.h>
#include "FrameReports.h"
#include "Rows.h"

#define TASKS_ALLPROCLIST 1U
#define TASKS_NOWAITTRANS 4U
#define TASKS_RETURNED 0
#define TASKS_ENTRIES 1024
#define TASKS_TOPS 8
#define TASKS_LINE 320
#define TASKS_SHOT_BYTES (256U * 1024U)
#define TASKS_SHOT_FLAGS \
	(STACKSHOT_KCDATA_FORMAT | STACKSHOT_THREAD_WAITINFO | STACKSHOT_TRYLOCK | STACKSHOT_NO_IO_STATS)
#define TASKS_CPUS 8
#define TASKS_COPIER_CPU 7
#define TASKS_SHOT_GAP_NS (60ULL * NSEC_PER_SEC)
#define TASKS_CLOCK_ADDS 1000000U
#define TASKS_CLOCK_TRIES 3
#define TASKS_CLOCK_QUIET_NS (100ULL * NSEC_PER_MSEC)
#define TASKS_NEAR_NS (500ULL * NSEC_PER_USEC)
#define TASKS_GRID_NS (NSEC_PER_SEC / 60)
#define TASKS_REST_NS (100ULL * NSEC_PER_MSEC)
#define TASKS_LATE_NS (25ULL * NSEC_PER_MSEC)
#define TASKS_SLOW_NS (22ULL * NSEC_PER_MSEC)
#define TASKS_LEAD_NS (5ULL * NSEC_PER_MSEC)
#define TASKS_HELD_BYTES (512U * 1024U)
#define TASKS_HELD_TRIES 40
#define TASKS_HELD_PAUSE_MS 50
#define TASKS_CACHE_BASE 0x180000000ULL
#define TASKS_CACHE_SIZE 0x180000000ULL

SCALABLE_COUNTER_DECLARE(vm_statistics_pageins)
SCALABLE_COUNTER_DECLARE(vm_statistics_decompressions)

volatile int native_tb321fu_swap_pid;
extern volatile uint32_t native_tb321fu_mark_open;

struct proc;
extern void proc_iterate(unsigned int flags, int (*callout)(struct proc *, void *), void *arg,
    int (*filterfn)(struct proc *, void *), void *filterarg);
extern task_t proc_task(struct proc *p);
extern const char *proc_best_name(struct proc *p);
extern int proc_pid(struct proc *p);
extern int proc_selfpid(void);

struct tasks_entry {
	int32_t pid;
	uint32_t ms;
};

struct tasks_named {
	uint32_t count;
	int pid;
	uint64_t user;
	uint64_t system;
};

struct tasks_threads {
	int pid;
	uint32_t states[6];
	int main;
	uint32_t hint;
	uint64_t tid;
	int cpu;
};

struct tasks_wait {
	uint32_t type;
	uint32_t flags;
	uint64_t owner;
	uint32_t turnstile;
	uint32_t hops;
	uint64_t to;
	int pid;
	uint32_t us;
	int rc;
	uint32_t inner;
	uint32_t outer;
};

struct tasks_owner {
	uint64_t tid;
	int pid;
};

struct tasks_top {
	int pid;
	uint32_t ms;
	char name[17];
};

struct tasks_walk {
	struct tasks_named named[6];
	struct tasks_threads threads[2];
	struct tasks_top top[TASKS_TOPS];
	uint64_t faults;
	uint64_t pageins;
};

struct tasks_total {
	uint64_t task;
	int pid;
	uint32_t ms;
};

struct tasks_seen {
	uint64_t task;
	uint32_t count;
	int pid;
	char name[17];
};

struct tasks_close {
	struct tasks_top top[TASKS_TOPS];
	struct tasks_seen seen[TASKS_TOPS];
};

static const char *const tasks_names[6] = {"WindowServer", "loginwindow", "Dock", "Finder", "log", "logd"};
static struct tasks_entry tasks_table[TASKS_ENTRIES];
static thread_t tasks_swap_thread;
static uint64_t tasks_swap_tid;
static int tasks_swap_pid;
static int tasks_swap_ready;
static int tasks_swap_core = -1;
static uint32_t tasks_swap_binds;
static thread_t tasks_copier;
static uint64_t tasks_copier_tid;
static uint32_t tasks_copier_classes[4];
static void *tasks_shot_buffer;
static int tasks_shot_done;
static int tasks_sched_done;
static uint32_t tasks_copier_cpu[TASKS_CPUS];
static uint32_t tasks_swap_cpu[TASKS_CPUS];
static uint32_t tasks_accept_cpu[TASKS_CPUS];
static uint64_t tasks_accept_at;
static uint64_t tasks_placed[3];
static uint64_t tasks_bins[13];
enum { TASKS_BY_COPIER, TASKS_BY_KERNEL, TASKS_BY_SERVER, TASKS_BY_OTHER, TASKS_BY_INTERRUPT, TASKS_BYS };
enum { TASKS_EVENTS = 8, TASKS_QUEUED = 4 };
static struct tasks_sleeps {
	uint64_t frames, wakes[TASKS_BYS], slept[TASKS_BYS], tick, shown, grid, queued[TASKS_QUEUED], off, after;
} tasks_starts[2];
enum { TASKS_WAITS = 24, TASKS_WAITS_SHOWN = 6, TASKS_ROW = 480 };
extern void native_tb321fu_mark_row(const char *row);
extern int native_tb321fu_note(const char *text);
static struct tasks_waits {
	uint32_t frames, reports[3];
	uint64_t off;
	struct tb321fu_waker by[TASKS_WAITS];
} tasks_waits[2];
enum { TASKS_LATES = 32, TASKS_LATES_ROW = 12 };
static struct tasks_late {
	uint64_t thread;
	uint32_t at, gap, slept, work, core;
} tasks_lates[TASKS_LATES];
static uint64_t tasks_mark_at;
static uint32_t tasks_waits_fresh;
static uint64_t tasks_report_first, tasks_report_newest;
extern unsigned int vm_page_free_count, vm_page_free_target;
static uint32_t tasks_events[2];
static uint64_t tasks_ticks[TASKS_EVENTS], tasks_shown[TASKS_EVENTS];
static struct tasks_total tasks_totals[TASKS_ENTRIES];
static uint32_t tasks_total_count;
extern volatile uint32_t tb321fu_sched_rule;
extern volatile uint64_t tb321fu_take_age, tb321fu_take_counts[TB321FU_TAKE_COUNTS];
extern volatile uint32_t tb321fu_front_rule;
extern volatile uint64_t tb321fu_front_counts[TB321FU_FRONT_COUNTS];
enum { TASKS_TAKE_AGE_NS = 250000 };
extern volatile uint64_t tb321fu_sched_counts[7], tb321fu_sched_longest[2];
extern volatile uint32_t tb321fu_crowd_open, tb321fu_crowd_counts[TB321FU_CROWD + 1];
extern volatile uint64_t tb321fu_crowd_tasks[TB321FU_CROWD];
enum {
	TASKS_DECLINED, TASKS_SENT, TASKS_TOOK, TASKS_PRESSED, TASKS_SIGNALS, TASKS_OVER_1_MS, TASKS_OVER_10_MS
};
static int tasks_clocks_busy;
static uint64_t tasks_clocks_at;
static uint64_t tasks_shots_at;
static uint32_t tasks_unsignalled;
static uint32_t tasks_owned;

static uint32_t
tasks_ms(uint64_t abstime)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(abstime, &ns);
	return (uint32_t)(ns / 1000000);
}

static uint32_t
tasks_us(uint64_t abstime)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(abstime, &ns);
	return (uint32_t)(ns / 1000);
}

void
native_tb321fu_tasks_cpu(int cpu, uint32_t ticks[3], uint32_t *idle_ms, uint64_t *visits)
{
	natural_t load[CPU_STATE_MAX] = {0};
	processor_t processor = cpu_to_processor(cpu);
	*idle_ms = 0;
	*visits = 0;
	if (processor) {
		processor_cpu_load_info(processor, load);
		if (processor->idle_thread) {
			*idle_ms = tasks_ms(recount_thread_time_mach(processor->idle_thread));
		}
		*visits = os_atomic_load(&processor->pr_recount.rpr_idle_count, relaxed);
	}
	ticks[0] = load[CPU_STATE_IDLE];
	ticks[1] = load[CPU_STATE_USER];
	ticks[2] = load[CPU_STATE_SYSTEM];
}

int
native_tb321fu_tasks_copy_thread(void)
{
	thread_t thread = current_thread();
	thread_t kept = __atomic_load_n(&tasks_swap_thread, __ATOMIC_ACQUIRE);
	if (!kept) {
		thread_t none = THREAD_NULL;
		thread_reference(thread);
		if (__atomic_compare_exchange_n(&tasks_swap_thread, &none, thread, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
			tasks_swap_tid = thread_tid(thread);
			tasks_swap_pid = proc_selfpid();
			native_tb321fu_swap_pid = tasks_swap_pid;
			__atomic_store_n(&tasks_swap_ready, 1, __ATOMIC_RELEASE);
			kept = thread;
		} else {
			thread_deallocate(thread);
			kept = none;
		}
	}
	return thread == kept;
}

void
native_tb321fu_tasks_event(int shown)
{
	uint64_t *const events = shown ? tasks_shown : tasks_ticks;
	const uint32_t at = __atomic_fetch_add(&tasks_events[shown != 0], 1, __ATOMIC_RELAXED) % TASKS_EVENTS;
	__atomic_store_n(&events[at], mach_absolute_time(), __ATOMIC_RELEASE);
}

static int
tasks_near(uint64_t *events, uint64_t at, uint64_t near)
{
	for (unsigned i = 0; i < TASKS_EVENTS; i++) {
		const uint64_t event = __atomic_load_n(&events[i], __ATOMIC_ACQUIRE);
		if (event && (at > event ? at - event : event - at) <= near) {
			return 1;
		}
	}
	return 0;
}

static void
tasks_waits_fold(struct tasks_waits *waits, const struct tb321fu_waker *one)
{
	unsigned at = 0;
	while (at < TASKS_WAITS - 1 && waits->by[at].count &&
	    (waits->by[at].thread != one->thread || waits->by[at].hint != one->hint)) {
		at++;
	}
	const uint64_t slept = waits->by[at].slept + one->slept;
	const uint32_t count = waits->by[at].count + one->count;
	waits->by[at] = *one;
	waits->by[at].slept = slept;
	waits->by[at].count = count;
	if (at == TASKS_WAITS - 1) {
		waits->by[at].thread = TB321FU_WAKERS_REST;
		waits->by[at].hint = 0;
		waits->by[at].pid = -2;
	}
}

void
native_tb321fu_tasks_touched(int down)
{
	const uint64_t now = mach_absolute_time();
	uint64_t none = 0;
	__atomic_store_n(&tasks_report_newest, down ? now : 0, __ATOMIC_RELEASE);
	__atomic_compare_exchange_n(&tasks_report_first, &none, now, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static enum frame_reports
tasks_reports(uint64_t begin)
{
	static uint64_t newest;
	struct frame_times times;
	nanoseconds_to_absolutetime(TASKS_LEAD_NS, &times.lead);
	nanoseconds_to_absolutetime(TASKS_GRID_NS, &times.period);
	nanoseconds_to_absolutetime(TASKS_REST_NS, &times.rest);
	const uint64_t first = __atomic_exchange_n(&tasks_report_first, 0, __ATOMIC_ACQ_REL);
	const enum frame_reports found = frame_reports_of(begin, newest, first, &times);
	newest = __atomic_load_n(&tasks_report_newest, __ATOMIC_ACQUIRE);
	return found;
}

static void
tasks_late_keep(const struct tb321fu_waker wakers[TB321FU_WAKERS], uint32_t frame, uint64_t accepted, uint64_t gap,
    uint64_t work)
{
	const uint64_t begun = __atomic_load_n(&tasks_mark_at, __ATOMIC_ACQUIRE);
	const struct tb321fu_waker *most = &wakers[0];
	if (frame >= TASKS_LATES) {
		return;
	}
	for (unsigned i = 1; i < TB321FU_WAKERS && wakers[i].count; i++) {
		most = wakers[i].slept > most->slept ? &wakers[i] : most;
	}
	tasks_lates[frame] = (struct tasks_late){
		.thread = most->thread == TB321FU_WAKERS_REST ? 0 : most->thread,
		.at = tasks_ms(accepted > begun ? accepted - begun : 0),
		.gap = tasks_ms(gap),
		.slept = tasks_ms(most->slept),
		.work = tasks_ms(work),
		.core = (uint32_t)cpu_number(),
	};
}

static void
tasks_waits_add(const struct tb321fu_waker wakers[TB321FU_WAKERS], uint64_t accepted, uint64_t gap, unsigned late,
    uint64_t off, enum frame_reports reports)
{
	if (!__atomic_load_n(&native_tb321fu_mark_open, __ATOMIC_ACQUIRE)) {
		return;
	}
	if (__atomic_exchange_n(&tasks_waits_fresh, 0, __ATOMIC_ACQ_REL)) {
		memset(tasks_waits, 0, sizeof(tasks_waits));
	}
	struct tasks_waits *const waits = &tasks_waits[late];
	if (late) {
		tasks_late_keep(wakers, waits->frames, accepted, gap, gap - off);
	}
	waits->frames++;
	waits->off += off;
	waits->reports[reports]++;
	for (unsigned i = 0; i < TB321FU_WAKERS && wakers[i].count; i++) {
		tasks_waits_fold(waits, &wakers[i]);
	}
}

static void
tasks_start(uint64_t accepted, uint64_t gap, uint64_t ran, uint32_t waiting, enum frame_reports reports)
{
	static uint64_t before;
	const struct tb321fu_wake wake = tb321fu_wake_longest;
	struct tb321fu_waker wakers[TB321FU_WAKERS];
	uint64_t rest = 0, near = 0, grid = 0, late = 0;
	memcpy(wakers, tb321fu_wakers, sizeof(wakers));
	memset(tb321fu_wakers, 0, sizeof(tb321fu_wakers));
	tb321fu_wake_longest = (struct tb321fu_wake){0};
	__atomic_store_n(&tb321fu_wake_watched, (uint64_t)(uintptr_t)current_thread(), __ATOMIC_RELEASE);
	nanoseconds_to_absolutetime(TASKS_REST_NS, &rest);
	nanoseconds_to_absolutetime(TASKS_LATE_NS, &late);
	nanoseconds_to_absolutetime(TASKS_NEAR_NS, &near);
	nanoseconds_to_absolutetime(TASKS_GRID_NS, &grid);
	if (!wake.slept || gap > rest) {
		before = wake.at;
		return;
	}
	const uint64_t copier = (uint64_t)(uintptr_t)__atomic_load_n(&tasks_copier, __ATOMIC_ACQUIRE);
	const int by = wake.interrupt ? TASKS_BY_INTERRUPT :
	    copier && wake.thread == copier ? TASKS_BY_COPIER :
	    wake.task == (uint64_t)(uintptr_t)kernel_task ? TASKS_BY_KERNEL :
	    wake.task == (uint64_t)(uintptr_t)current_task() ? TASKS_BY_SERVER : TASKS_BY_OTHER;
	const uint64_t since = before && wake.at > before ? wake.at - before : 0;
	struct tasks_sleeps *const start = &tasks_starts[gap > late];
	start->frames++;
	start->wakes[by]++;
	start->slept[by] += wake.slept;
	start->off += gap > ran ? gap - ran : 0;
	tasks_waits_add(wakers, accepted, gap, gap > late, gap > ran ? gap - ran : 0, reports);
	start->after += accepted > wake.at ? accepted - wake.at : 0;
	start->tick += tasks_near(tasks_ticks, wake.at, near);
	start->shown += tasks_near(tasks_shown, wake.at, near);
	start->grid += since > near && (since + near) % grid <= 2 * near;
	before = wake.at;
	for (unsigned i = 0; i < TASKS_EVENTS; i++) {
		waiting += __atomic_load_n(&tasks_shown[i], __ATOMIC_ACQUIRE) > wake.at;
	}
	start->queued[waiting < TASKS_QUEUED ? waiting : TASKS_QUEUED - 1]++;
}

int
native_tb321fu_tasks_start_row(unsigned late, char *row, size_t bytes)
{
	const struct tasks_sleeps start = tasks_starts[late];
	if (!start.frames) {
		return 0;
	}
	uint32_t slept[TASKS_BYS];
	for (unsigned i = 0; i < TASKS_BYS; i++) {
		slept[i] = tasks_ms(start.slept[i]);
	}
	return snprintf(row, bytes, "[start] late=%u frames=%llu copier=%llu,%u kernel=%llu,%u server=%llu,%u other=%llu,%u "
	    "interrupt=%llu,%u ms tick=%llu shown=%llu grid=%llu queued=%llu,%llu,%llu,%llu off=%u after=%u ms ticks=%u",
	    late, start.frames, start.wakes[TASKS_BY_COPIER], slept[TASKS_BY_COPIER], start.wakes[TASKS_BY_KERNEL],
	    slept[TASKS_BY_KERNEL], start.wakes[TASKS_BY_SERVER], slept[TASKS_BY_SERVER], start.wakes[TASKS_BY_OTHER],
	    slept[TASKS_BY_OTHER], start.wakes[TASKS_BY_INTERRUPT], slept[TASKS_BY_INTERRUPT], start.tick, start.shown,
	    start.grid, start.queued[0], start.queued[1], start.queued[2], start.queued[3], tasks_ms(start.off),
	    tasks_ms(start.after), __atomic_load_n(&tasks_events[0], __ATOMIC_RELAXED));
}

static void
tasks_bin(uint32_t submitted, int known, uint32_t waiting)
{
	static uint32_t submits;
	static uint64_t spent, last;
	const boolean_t enabled = ml_set_interrupts_enabled(FALSE);
	const uint64_t now = recount_current_thread_time_mach();
	ml_set_interrupts_enabled(enabled);
	const uint64_t accepted = mach_absolute_time();
	const uint64_t periods = (tasks_us(accepted - last) * 60ULL + 500000) / 1000000;
	const uint32_t bin = periods < 3 ? (uint32_t)periods : 3;
	tasks_bins[bin]++;
	tasks_bins[4 + bin] += now > spent ? now - spent : 0;
	tasks_bins[8 + bin] += known ? submitted - submits : 0;
	tasks_bins[12] += !known;
	tasks_start(accepted, accepted - last, now > spent ? now - spent : 0, waiting, tasks_reports(last));
	last = accepted;
	spent = now;
	submits = known ? submitted : submits;
}

void
native_tb321fu_tasks_bins(uint64_t bins[13])
{
	for (unsigned i = 0; i < 13; i++) {
		bins[i] = tasks_bins[i];
	}
}

static void
tasks_swap_bind(void)
{
	const int cpu = tasks_swap_core;
	const thread_t thread = current_thread();
	if (cpu < 0 || cpu > ml_get_max_cpu_number() || current_task() == kernel_task ||
	    thread->sched_pri >= BASEPRI_RTQUEUES) {
		return;
	}
	const cpu_data_t *const cdp = cpu_datap(cpu);
	const processor_t processor = cpu_to_processor(cpu);
	if (!cdp || !cdp->cpu_running || !processor || thread->bound_processor == processor) {
		return;
	}
	thread_bind(processor);
	__atomic_fetch_add(&tasks_swap_binds, 1, __ATOMIC_RELAXED);
}

void
native_tb321fu_tasks_swap_accepted(uint32_t submitted, int known, uint32_t waiting)
{
	__atomic_store_n(&tasks_accept_at, mach_absolute_time(), __ATOMIC_RELAXED);
	tasks_swap_bind();
	if (!native_tb321fu_tasks_copy_thread()) {
		return;
	}
	tasks_bin(submitted, known, waiting);
	const thread_t thread = current_thread();
	disable_preemption();
	const processor_t processor = current_processor();
	const uint64_t woken = thread->last_made_runnable_time, ran = processor->last_dispatch;
	const bool chosen = thread->chosen_processor == processor;
	tasks_accept_cpu[processor->cpu_id & (TASKS_CPUS - 1)]++;
	enable_preemption();
	const uint64_t waited = woken < ran ? ran - woken : 0;
	static uint64_t counted;
	tasks_placed[0] += chosen;
	tasks_placed[1] += woken != counted ? waited : 0;
	counted = woken;
	if (waited > tasks_placed[2]) {
		tasks_placed[2] = waited;
	}
}

void
native_tb321fu_tasks_placed(uint64_t placed[6], int restart)
{
	if (restart) {
		tasks_placed[2] = 0;
		__atomic_store_n(&tb321fu_sched_longest[1], 0, __ATOMIC_RELAXED);
	}
	placed[0] = tasks_placed[0];
	placed[1] = tasks_placed[1];
	placed[2] = tasks_placed[2];
	placed[3] = tb321fu_sched_counts[TASKS_OVER_1_MS];
	placed[4] = tb321fu_sched_counts[TASKS_OVER_10_MS];
	placed[5] = tb321fu_sched_longest[1];
}

void
native_tb321fu_tasks_swap_cores(void)
{
	const uint32_t *cores = tasks_accept_cpu;
	const int priority = __atomic_load_n(&tasks_swap_ready, __ATOMIC_ACQUIRE) ? tasks_swap_thread->sched_pri : -1;
	printf("tb321fu display: swap cores %u %u %u %u %u %u %u %u, priority %d\n", cores[0], cores[1], cores[2], cores[3],
	    cores[4], cores[5], cores[6], cores[7], priority);
	if (tasks_swap_core >= 0) {
		printf("tb321fu display: swap core %d, binds %u\n", tasks_swap_core,
		    __atomic_load_n(&tasks_swap_binds, __ATOMIC_RELAXED));
	}
}

void
native_tb321fu_tasks_swap_times(uint64_t *thread, uint64_t *server, uint32_t cores[TASKS_CPUS], int *priority)
{
	*thread = 0;
	*server = 0;
	*priority = -1;
	for (unsigned i = 0; i < TASKS_CPUS; i++) {
		cores[i] = tasks_accept_cpu[i];
	}
	if (!__atomic_load_n(&tasks_swap_ready, __ATOMIC_ACQUIRE)) {
		return;
	}
	thread_t kept = tasks_swap_thread;
	struct recount_times_mach times = recount_thread_times(kept);
	*thread = times.rtm_user + times.rtm_system;
	*priority = kept->sched_pri;
	task_t task = kept->state & TH_TERMINATE ? TASK_NULL : get_threadtask(kept);
	if (task != TASK_NULL) {
		times = recount_task_times(task);
		*server = times.rtm_user + times.rtm_system;
	}
}

static void
tasks_state(thread_t thread, int *state, uint32_t *hint)
{
	struct thread_basic_info info = {0};
	mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
	*state = 0;
	*hint = 0;
	if (thread_info_internal(thread, THREAD_BASIC_INFO, (thread_info_t)&info, &count) == KERN_SUCCESS) {
		*state = info.run_state;
		*hint = thread_get_block_hint(thread);
	}
}

static int
tasks_last_cpu(thread_t thread)
{
	processor_t last = thread->last_processor;
	return last ? last->cpu_id : -1;
}

void
native_tb321fu_tasks_swap_thread(int *pid, uint64_t *tid, int *state, uint32_t *hint, uint32_t *user,
    uint32_t *system, int *cpu)
{
	*pid = 0;
	*tid = 0;
	*state = 0;
	*hint = 0;
	*user = 0;
	*system = 0;
	*cpu = -1;
	if (!__atomic_load_n(&tasks_swap_ready, __ATOMIC_ACQUIRE)) {
		return;
	}
	thread_t kept = tasks_swap_thread;
	struct recount_times_mach times = recount_thread_times(kept);
	*pid = tasks_swap_pid;
	*tid = tasks_swap_tid;
	tasks_state(kept, state, hint);
	*user = tasks_ms(times.rtm_user);
	*system = tasks_ms(times.rtm_system);
	*cpu = tasks_last_cpu(kept);
}

int
native_tb321fu_tasks_cores(void)
{
	return ml_get_max_cpu_number() + 1;
}

void
native_tb321fu_tasks_core(int cpu, uint32_t *mpidr, uint32_t *disabled, uint32_t *copier, uint32_t *swap)
{
	cpu_data_t *cdp = cpu_datap(cpu);
	*mpidr = cdp ? cdp->cpu_phys_id : 0;
	*disabled = cdp && (os_atomic_load(&cdp->cpu_signal, relaxed) & SIGPdisabled) ? 1 : 0;
	*copier = cpu >= 0 && cpu < TASKS_CPUS ? tasks_copier_cpu[cpu] : 0;
	*swap = cpu >= 0 && cpu < TASKS_CPUS ? tasks_swap_cpu[cpu] : 0;
}

static void
tasks_copier_bind(void)
{
	unsigned smp = 0;
	int bound = -1;
	if (PE_parse_boot_argn("smp", &smp, sizeof(smp)) && smp != 0) {
		cpu_data_t *cdp = TASKS_COPIER_CPU <= ml_get_max_cpu_number() ? cpu_datap(TASKS_COPIER_CPU) : NULL;
		if (!cdp || !cdp->cpu_running) {
			panic("tb321fu display: copier cpu %d not running, cpu_running %d", TASKS_COPIER_CPU,
			    cdp ? (int)cdp->cpu_running : -1);
		}
		thread_bind(cpu_to_processor(TASKS_COPIER_CPU));
		thread_block(THREAD_CONTINUE_NULL);
		bound = TASKS_COPIER_CPU;
	}
	printf("tb321fu display: copier cpu %d, bound %d\n", cpu_number(), bound);
}

bool
native_legacy_map_cached(uint64_t at, uint64_t length)
{
	const uint64_t places[3] = {at, at + length / 2, at + (length ? length - 1 : 0)};
	for (unsigned i = 0; i < 3; i++) {
		const ppnum_t page = pmap_find_phys(kernel_pmap, places[i]);
		if (page && (pmap_cache_attributes(page) & VM_MEM_NOT_CACHEABLE)) {
			return false;
		}
	}
	return true;
}

uint32_t
native_tb321fu_tasks_page(uint64_t at)
{
	return pmap_find_phys(kernel_pmap, at);
}

bool
native_legacy_memory_short(void)
{
	return vm_page_free_count < vm_page_free_target;
}

int
native_tb321fu_tasks_bind(int cpu)
{
	cpu_data_t *cdp = cpu >= 0 && cpu <= ml_get_max_cpu_number() ? cpu_datap(cpu) : NULL;
	if (!cdp || !cdp->cpu_running) {
		return -1;
	}
	thread_bind(cpu_to_processor(cpu));
	thread_block(THREAD_CONTINUE_NULL);
	return cpu_number();
}

int
native_tb321fu_bind(int cpu)
{
	unsigned stress = 0, load = 0;
	(void)PE_parse_boot_argn("tb321fu-stress", &stress, sizeof(stress));
	(void)PE_parse_boot_argn("tb321fu-load", &load, sizeof(load));
	if (stress != 1 && load != 1) {
		return ENOTSUP;
	}
	return native_tb321fu_tasks_bind(cpu) == cpu ? 0 : ERANGE;
}

void
native_tb321fu_tasks_copier(int slot)
{
	if (!__atomic_load_n(&tasks_copier, __ATOMIC_ACQUIRE)) {
		tasks_copier_bind();
		thread_t thread = current_thread();
		thread_reference(thread);
		tasks_copier_tid = thread_tid(thread);
		__atomic_store_n(&tasks_copier, thread, __ATOMIC_RELEASE);
	}
	tasks_copier_cpu[cpu_number() & (TASKS_CPUS - 1)]++;
	if (!slot || !__atomic_load_n(&tasks_swap_ready, __ATOMIC_ACQUIRE)) {
		return;
	}
	thread_t kept = tasks_swap_thread;
	unsigned kind = 3;
	spl_t s = splsched();
	thread_lock(kept);
	if (kept->state & TH_TERMINATE) {
		kind = 3;
	} else if (kept->state & TH_RUN) {
		kind = 0;
	} else if ((kept->state & TH_WAIT) && !(kept->state & (TH_UNINT | TH_SUSP)) && !waitq_is_null(kept->waitq)) {
		waitq_type_t type = waitq_type(kept->waitq);
		if (type == WQT_PORT_SET) {
			kind = 1;
		} else if (type == WQT_PORT || type == WQT_TURNSTILE) {
			kind = 2;
		}
	}
	int last = tasks_last_cpu(kept);
	thread_unlock(kept);
	splx(s);
	tasks_copier_classes[kind]++;
	if (last >= 0) {
		tasks_swap_cpu[last & (TASKS_CPUS - 1)]++;
	}
}

void
native_tb321fu_tasks_copier_report(uint64_t *tid, uint32_t *user, uint32_t *system, uint32_t classes[4])
{
	thread_t kept = __atomic_load_n(&tasks_copier, __ATOMIC_ACQUIRE);
	*tid = 0;
	*user = 0;
	*system = 0;
	for (unsigned i = 0; i < 4; i++) {
		classes[i] = tasks_copier_classes[i];
	}
	if (kept) {
		struct recount_times_mach times = recount_thread_times(kept);
		*tid = tasks_copier_tid;
		*user = tasks_ms(times.rtm_user);
		*system = tasks_ms(times.rtm_system);
	}
}

static void
tasks_threads_of(task_t task, int pid, struct tasks_threads *threads)
{
	thread_t thread;
	int first = 1;
	memset(threads, 0, sizeof(*threads));
	threads->pid = pid;
	threads->cpu = -1;
	task_lock(task);
	queue_iterate(&task->threads, thread, thread_t, task_threads) {
		int state;
		uint32_t hint;
		tasks_state(thread, &state, &hint);
		if (state > 0 && state < 6) {
			threads->states[state]++;
		}
		if (first) {
			threads->main = state;
			threads->hint = hint;
			threads->tid = thread_tid(thread);
			threads->cpu = tasks_last_cpu(thread);
			first = 0;
		}
	}
	task_unlock(task);
}

static void
tasks_rank(struct tasks_top *top, int pid, const char *name, uint32_t ms)
{
	unsigned slot = TASKS_TOPS;
	while (slot > 0 && (!top[slot - 1].name[0] || top[slot - 1].ms < ms)) {
		slot--;
	}
	if (slot == TASKS_TOPS) {
		return;
	}
	for (unsigned i = TASKS_TOPS - 1; i > slot; i--) {
		top[i] = top[i - 1];
	}
	top[slot].pid = pid;
	top[slot].ms = ms;
	strlcpy(top[slot].name, name, sizeof(top[slot].name));
}

static uint32_t
tasks_rise(int pid, uint32_t total)
{
	struct tasks_entry *free_entry = NULL;
	for (uint32_t i = 0; i < TASKS_ENTRIES; i++) {
		struct tasks_entry *entry = &tasks_table[i];
		if (entry->pid == pid || entry->pid == -pid) {
			uint32_t rise = total >= entry->ms ? total - entry->ms : total;
			entry->pid = -pid;
			entry->ms = total;
			return rise;
		}
		if (!entry->pid && !free_entry) {
			free_entry = entry;
		}
	}
	if (!free_entry) {
		return 0;
	}
	free_entry->pid = -pid;
	free_entry->ms = total;
	return total;
}

static int
tasks_callout(struct proc *p, void *arg)
{
	struct tasks_walk *walk = arg;
	task_t task = proc_task(p);
	int pid = proc_pid(p);
	if (!task || pid <= 0) {
		return TASKS_RETURNED;
	}
	const char *name = proc_best_name(p);
	struct recount_times_mach times = recount_task_times(task);
	uint32_t user = tasks_ms(times.rtm_user), system = tasks_ms(times.rtm_system);
	for (unsigned i = 0; i < 6; i++) {
		if (strcmp(name, tasks_names[i]) != 0) {
			continue;
		}
		struct tasks_named *named = &walk->named[i];
		named->count++;
		named->user += user;
		named->system += system;
		if (pid > named->pid) {
			named->pid = pid;
			if (i == 0) {
				walk->faults = counter_load(&task->faults);
				walk->pageins = counter_load(&task->pageins);
			}
			if (i == 2 || i == 3) {
				tasks_threads_of(task, pid, &walk->threads[i - 2]);
			}
		}
		return TASKS_RETURNED;
	}
	tasks_rank(walk->top, pid, name, tasks_rise(pid, user + system));
	return TASKS_RETURNED;
}

static uint32_t
tasks_spent(task_t task)
{
	const struct recount_times_mach times = recount_task_times(task);
	return tasks_ms(times.rtm_user + times.rtm_system);
}

static void
tasks_open_add(task_t task, int pid)
{
	if (tasks_total_count < TASKS_ENTRIES) {
		tasks_totals[tasks_total_count++] =
		    (struct tasks_total){.task = (uint64_t)(uintptr_t)task, .pid = pid, .ms = tasks_spent(task)};
	}
}

static int
tasks_open_callout(struct proc *p, __unused void *arg)
{
	const task_t task = proc_task(p);
	const int pid = proc_pid(p);
	if (task && pid > 0) {
		tasks_open_add(task, pid);
	}
	return TASKS_RETURNED;
}

static void
tasks_close_add(struct tasks_close *close, task_t task, int pid, const char *name)
{
	const uint64_t key = (uint64_t)(uintptr_t)task;
	uint32_t before = 0;
	for (uint32_t i = 0; i < tasks_total_count; i++) {
		if (tasks_totals[i].pid == pid) {
			before = tasks_totals[i].ms;
			break;
		}
	}
	const uint32_t spent = tasks_spent(task);
	tasks_rank(close->top, pid, name, spent > before ? spent - before : 0);
	for (unsigned i = 0; i < TASKS_TOPS; i++) {
		if (close->seen[i].count && close->seen[i].task == key) {
			close->seen[i].pid = pid;
			strlcpy(close->seen[i].name, name, sizeof(close->seen[i].name));
		}
	}
}

static int
tasks_close_callout(struct proc *p, void *arg)
{
	const task_t task = proc_task(p);
	const int pid = proc_pid(p);
	if (task && pid > 0) {
		tasks_close_add(arg, task, pid, proc_best_name(p));
	}
	return TASKS_RETURNED;
}

void
native_tb321fu_tasks_mark_ahead(void)
{
	tasks_total_count = 0;
	tasks_open_add(kernel_task, 0);
	proc_iterate(TASKS_ALLPROCLIST | TASKS_NOWAITTRANS, tasks_open_callout, NULL, NULL, NULL);
}

void
native_tb321fu_tasks_crowd(int open)
{
	for (unsigned i = 0; open && i <= TB321FU_CROWD; i++) {
		tb321fu_crowd_counts[i] = 0;
		if (i < TB321FU_CROWD) {
			tb321fu_crowd_tasks[i] = 0;
		}
	}
	__atomic_store_n(&tb321fu_crowd_open, (uint32_t)open, __ATOMIC_RELEASE);
	if (open) {
		__atomic_store_n(&tasks_mark_at, mach_absolute_time(), __ATOMIC_RELEASE);
		__atomic_store_n(&tasks_waits_fresh, 1, __ATOMIC_RELEASE);
	}
}

static void
tasks_thread_name(const struct tb321fu_waker *one, char name[MAXTHREADNAMESIZE])
{
	thread_t kept = __atomic_load_n(&tasks_swap_ready, __ATOMIC_ACQUIRE) ? tasks_swap_thread : THREAD_NULL;
	const task_t server = kept && !(kept->state & TH_TERMINATE) ? get_threadtask(kept) : TASK_NULL;
	const task_t task = !one->pid ? kernel_task : one->pid == tasks_swap_pid ? server : TASK_NULL;
	thread_t thread;
	memset(name, 0, MAXTHREADNAMESIZE);
	if (task == TASK_NULL) {
		return;
	}
	task_lock(task);
	queue_iterate(&task->threads, thread, thread_t, task_threads) {
		if (thread_tid(thread) == one->thread && !(thread->state & TH_TERMINATE)) {
			thread_get_thread_name(thread, name);
			break;
		}
	}
	task_unlock(task);
}

static void
tasks_waits_row(const char *name, unsigned late)
{
	static struct tasks_waits waits;
	char line[TASKS_ROW - 80] = "", row[TASKS_ROW], title[MAXTHREADNAMESIZE];
	size_t at = 0;
	waits = tasks_waits[late];
	if (__atomic_load_n(&tasks_waits_fresh, __ATOMIC_ACQUIRE)) {
		memset(&waits, 0, sizeof(waits));
	}
	uint64_t whole = 0;
	for (unsigned i = 0; i < TASKS_WAITS; i++) {
		whole += waits.by[i].slept;
	}
	for (unsigned shown = 0; shown < TASKS_WAITS_SHOWN; shown++) {
		struct tb321fu_waker *most = &waits.by[0];
		for (unsigned i = 1; i < TASKS_WAITS; i++) {
			most = waits.by[i].slept > most->slept ? &waits.by[i] : most;
		}
		if (!most->count) {
			break;
		}
		tasks_thread_name(most, title);
		at += scnprintf(line + at, sizeof(line) - at, " %.40s/%d/%llu/%u=%u,%u", title[0] ? title : "-", most->pid,
		    most->thread == TB321FU_WAKERS_REST ? 0 : most->thread, most->hint, most->count, tasks_ms(most->slept));
		*most = (struct tb321fu_waker){0};
	}
	snprintf(row, sizeof(row), "%.24s, waits late %u frames %u off %u slept %u ms, by%s", name, late, waits.frames,
	    tasks_ms(waits.off), tasks_ms(whole), line);
	native_tb321fu_mark_row(row);
}

static void
tasks_lates_rows(const char *name)
{
	const uint32_t frames = tasks_waits[1].frames, kept = frames < TASKS_LATES ? frames : TASKS_LATES;
	if (__atomic_load_n(&tasks_waits_fresh, __ATOMIC_ACQUIRE)) {
		return;
	}
	for (uint32_t first = 0; first < kept; first += TASKS_LATES_ROW) {
		char line[TASKS_ROW - 80] = "", row[TASKS_ROW];
		size_t at = 0;
		for (uint32_t i = first; i < kept && i < first + TASKS_LATES_ROW; i++) {
			const struct tasks_late *const one = &tasks_lates[i];
			at += scnprintf(line + at, sizeof(line) - at, " %u+%u/%u/%llu/%u/%u", one->at, one->gap,
			    one->slept, one->thread, one->work, one->core);
		}
		snprintf(row, sizeof(row), "%.24s, late frames from %u of %u, at+gap/slept/waker/work/core:%s", name, first + 1,
		    frames, line);
		native_tb321fu_mark_row(row);
	}
}

static void
tasks_reports_row(const char *name)
{
	const struct tasks_waits *const near = &tasks_waits[0], *const late = &tasks_waits[1];
	const uint32_t held[2] = {near->reports[FRAME_WITHOUT_REPORT] + near->reports[FRAME_WITH_REPORT],
	    late->reports[FRAME_WITHOUT_REPORT] + late->reports[FRAME_WITH_REPORT]};
	if (__atomic_load_n(&tasks_waits_fresh, __ATOMIC_ACQUIRE) || held[0] + held[1] == 0) {
		return;
	}
	char row[160];
	snprintf(row, sizeof(row), "%.24s, began without a touch report: %u of %u frames up to 25 ms, %u of %u later", name,
	    near->reports[FRAME_WITHOUT_REPORT], held[0], late->reports[FRAME_WITHOUT_REPORT], held[1]);
	native_tb321fu_mark_row(row);
}

void
native_tb321fu_tasks_mark_lines(const char *name)
{
	static struct tasks_close close;
	uint32_t rest = tb321fu_crowd_counts[TB321FU_CROWD], coming = 0;
	memset(&close, 0, sizeof(close));
	for (unsigned i = 0; i < TB321FU_CROWD; i++) {
		struct tasks_seen seen = {.task = tb321fu_crowd_tasks[i], .count = tb321fu_crowd_counts[i]};
		if (seen.task == TB321FU_COMING) {
			coming = seen.count;
			continue;
		}
		strlcpy(seen.name, "gone", sizeof(seen.name));
		for (unsigned k = 0; k < TASKS_TOPS; k++) {
			if (seen.count > close.seen[k].count) {
				const struct tasks_seen last = close.seen[k];
				close.seen[k] = seen;
				seen = last;
			}
		}
		rest += seen.count;
	}
	tasks_close_add(&close, kernel_task, 0, "kernel_task");
	proc_iterate(TASKS_ALLPROCLIST | TASKS_NOWAITTRANS, tasks_close_callout, &close, NULL, NULL);
	char top[TASKS_LINE] = "", crowd[TASKS_LINE] = "";
	size_t top_at = 0, crowd_at = 0;
	for (unsigned i = 0; i < TASKS_TOPS; i++) {
		if (close.top[i].name[0] && close.top[i].ms) {
			top_at += scnprintf(top + top_at, sizeof(top) - top_at, " %.16s %d %u,", close.top[i].name,
			    close.top[i].pid, close.top[i].ms);
		}
		if (close.seen[i].count) {
			crowd_at += scnprintf(crowd + crowd_at, sizeof(crowd) - crowd_at, " %.16s %d %u,", close.seen[i].name,
			    close.seen[i].pid, close.seen[i].count);
		}
	}
	printf("tb321fu mark: %.24s, top%s ms\n", name, top);
	printf("tb321fu mark: %.24s, crowd%s coming %u rest %u\n", name, crowd, coming, rest);
	tasks_waits_row(name, 0);
	tasks_waits_row(name, 1);
	tasks_lates_rows(name);
	tasks_reports_row(name);
}

static int
tasks_shot(int pid, unsigned *bytes, uint32_t *us)
{
	*bytes = 0;
	*us = 0;
	if (!tasks_shot_buffer) {
		tasks_shot_buffer = kalloc_data(TASKS_SHOT_BYTES, Z_WAITOK);
	}
	if (!tasks_shot_buffer) {
		return KERN_RESOURCE_SHORTAGE;
	}
	uint64_t start = mach_absolute_time();
	kern_return_t rc = stack_snapshot_from_kernel(pid, tasks_shot_buffer, TASKS_SHOT_BYTES, TASKS_SHOT_FLAGS, 0, 0,
	    bytes);
	*us = tasks_us(mach_absolute_time() - start);
	return rc;
}

static void
tasks_shot_duration(unsigned bytes, uint32_t *inner, uint32_t *outer)
{
	*inner = 0;
	*outer = 0;
	kcdata_iter_t iter = kcdata_iter(tasks_shot_buffer, bytes);
	KCDATA_ITER_FOREACH(iter) {
		if (kcdata_iter_type(iter) == STACKSHOT_KCTYPE_STACKSHOT_DURATION &&
		    kcdata_iter_size(iter) >= sizeof(struct stackshot_duration_v2)) {
			struct stackshot_duration_v2 duration;
			memcpy(&duration, kcdata_iter_payload(iter), sizeof(duration));
			*inner = tasks_us(duration.stackshot_duration);
			*outer = tasks_us(duration.stackshot_duration_outer);
			return;
		}
	}
}

static void
tasks_gate(uint32_t *running, uint32_t *disabled)
{
	*running = 0;
	*disabled = 0;
	for (int cpu = 0; cpu <= ml_get_max_cpu_number(); cpu++) {
		cpu_data_t *cdp = cpu_datap(cpu);
		if (!cdp || !cdp->cpu_running) {
			continue;
		}
		(*running)++;
		if (os_atomic_load(&cdp->cpu_signal, relaxed) & SIGPdisabled) {
			(*disabled)++;
		}
	}
}

static void
tasks_wait_scan(unsigned bytes, uint64_t tid, struct tasks_wait *wait)
{
	kcdata_iter_t iter = kcdata_iter(tasks_shot_buffer, bytes);
	KCDATA_ITER_FOREACH(iter) {
		if (kcdata_iter_type(iter) != KCDATA_TYPE_ARRAY || !kcdata_iter_array_valid(iter)) {
			continue;
		}
		uint32_t type = kcdata_iter_array_elem_type(iter);
		uint32_t count = kcdata_iter_array_elem_count(iter);
		uint32_t size = kcdata_iter_array_elem_size(iter);
		const char *payload = kcdata_iter_payload(iter);
		for (uint32_t i = 0; i < count; i++) {
			if (type == STACKSHOT_KCTYPE_THREAD_WAITINFO && size >= sizeof(thread_waitinfo_v2_t)) {
				thread_waitinfo_v2_t info;
				memcpy(&info, payload + (size_t)i * size, sizeof(info));
				if (info.waiter == tid) {
					wait->type = info.wait_type;
					wait->flags = info.wait_flags;
					wait->owner = info.owner;
				}
			} else if (type == STACKSHOT_KCTYPE_THREAD_TURNSTILEINFO && size >= sizeof(thread_turnstileinfo_v2_t)) {
				thread_turnstileinfo_v2_t info;
				memcpy(&info, payload + (size_t)i * size, sizeof(info));
				if (info.waiter == tid) {
					wait->turnstile = (uint32_t)info.turnstile_flags;
					wait->hops = info.number_of_hops;
					wait->to = info.turnstile_context;
				}
			}
		}
	}
}

static void
tasks_owner_of(task_t task, int pid, struct tasks_owner *owner)
{
	thread_t thread;
	task_lock(task);
	queue_iterate(&task->threads, thread, thread_t, task_threads) {
		if (thread_tid(thread) == owner->tid) {
			owner->pid = pid;
			break;
		}
	}
	task_unlock(task);
}

static int
tasks_owner_callout(struct proc *p, void *arg)
{
	struct tasks_owner *owner = arg;
	task_t task = proc_task(p);
	int pid = proc_pid(p);
	if (owner->pid < 0 && task && pid > 0) {
		tasks_owner_of(task, pid, owner);
	}
	return TASKS_RETURNED;
}

static int
tasks_owner_pid(uint64_t tid)
{
	struct tasks_owner owner = {tid, -1};
	tasks_owner_of(kernel_task, 0, &owner);
	if (owner.pid < 0) {
		proc_iterate(TASKS_ALLPROCLIST | TASKS_NOWAITTRANS, tasks_owner_callout, &owner, NULL, NULL);
	}
	return owner.pid;
}

enum {
	TASKS_HELD_PIDS = 20, TASKS_HELD_THREADS = 160, TASKS_HELD_LABELS = 96, TASKS_HELD_KERNEL = 6,
	TASKS_HELD_USER = 24, TASKS_HELD_LABEL = 64, TASKS_HELD_ROW = 460, TASKS_HELD_MORE = 48
};

struct tasks_held_thread {
	uint64_t tid, event, owner, to, kernel[TASKS_HELD_KERNEL], user[TASKS_HELD_USER];
	uint32_t turnstile, flags, hops;
	int pid;
	int16_t label;
	uint8_t type;
};

struct tasks_held_label {
	int16_t id;
	char name[TASKS_HELD_LABEL];
};

static struct tasks_held {
	unsigned pids, unseen, threads, more, labels;
	int pid[TASKS_HELD_PIDS];
	char name[TASKS_HELD_PIDS][17];
	uint64_t slide;
	struct tasks_held_thread thread[TASKS_HELD_THREADS];
	struct tasks_held_label label[TASKS_HELD_LABELS];
} *tasks_held;
static void *tasks_held_buffer;
char (*native_tb321fu_rows)[RowBytes];

__startup_func
static void
tasks_tables(void)
{
	unsigned tour = 0;
	(void)PE_parse_boot_argn("tb321fu-swap-core", &tasks_swap_core, sizeof(tasks_swap_core));
	native_tb321fu_rows = kalloc_data((MarkRows + NoteRows) * RowBytes, Z_NOPAGEWAIT | Z_ZERO);
	if (!native_tb321fu_rows) {
		printf("tb321fu tables: no memory for the rows of the log, %u bytes\n", (MarkRows + NoteRows) * RowBytes);
	}
	if (!PE_parse_boot_argn("tb321fu-tour", &tour, sizeof(tour)) || tour == 0) {
		return;
	}
	tasks_held = kalloc_data(sizeof(*tasks_held), Z_NOPAGEWAIT | Z_ZERO);
	if (!tasks_held) {
		printf("tb321fu tables: no memory for the waits, %zu bytes\n", sizeof(*tasks_held));
	}
}
STARTUP(EARLY_BOOT, STARTUP_RANK_FOURTH, tasks_tables);

static const char *const tasks_held_names[] = {"syspolicyd", "sandboxd", "tccd", "logd", "opendirectoryd", "launchd",
	                                       "WindowServer", "trustd", "securityd", "lsd", "NotificationCenter",
	                                       "chronod", "XProtectBridgeService"};
static const char *const tasks_held_types[] = {"unnamed", "mutex", "receive", "portset", "send", "transit", "semaphore",
	                                       "rwlock", "rwlock", "rwlock", "ulock", "pmutex", "prwlock", "prwlock",
	                                       "cond", "parked", "sync", "process", "inherit", "eventlink", "compressor",
	                                       "parked"};

static int
tasks_held_callout(struct proc *p, __unused void *arg)
{
	const char *name = proc_best_name(p);
	const int pid = proc_pid(p);
	for (unsigned i = 0; i < sizeof(tasks_held_names) / sizeof(tasks_held_names[0]); i++) {
		if (pid <= 0 || strncmp(name, tasks_held_names[i], sizeof(tasks_held->name[0]) - 1) != 0) {
			continue;
		}
		if (tasks_held->pids == TASKS_HELD_PIDS) {
			tasks_held->unseen++;
		} else {
			tasks_held->pid[tasks_held->pids] = pid;
			strlcpy(tasks_held->name[tasks_held->pids++], name, sizeof(tasks_held->name[0]));
		}
	}
	return TASKS_RETURNED;
}

struct tasks_held_named {
	int pid;
	char name[17];
};

static int
tasks_held_name_callout(struct proc *p, void *arg)
{
	struct tasks_held_named *named = arg;
	if (proc_pid(p) == named->pid) {
		strlcpy(named->name, proc_best_name(p), sizeof(named->name));
	}
	return TASKS_RETURNED;
}

static int
tasks_held_shot(int pid, unsigned *bytes)
{
	int rc = KERN_LOCK_OWNED;
	uint32_t running, disabled;
	for (unsigned attempt = 0; attempt < TASKS_HELD_TRIES && rc == KERN_LOCK_OWNED; attempt++) {
		if (attempt) {
			static int pause;
			assert_wait_timeout((event_t)&pause, THREAD_UNINT, TASKS_HELD_PAUSE_MS, NSEC_PER_MSEC);
			thread_block(THREAD_CONTINUE_NULL);
		}
		*bytes = 0;
		tasks_gate(&running, &disabled);
		if (running > 1 && disabled) {
			continue;
		}
		rc = stack_snapshot_from_kernel(pid, tasks_held_buffer, TASKS_HELD_BYTES, TASKS_SHOT_FLAGS, 0, 0, bytes);
	}
	return rc;
}

static struct tasks_held_thread *
tasks_held_find(uint64_t tid)
{
	for (unsigned i = 0; i < tasks_held->threads; i++) {
		if (tasks_held->thread[i].tid == tid) {
			return &tasks_held->thread[i];
		}
	}
	return NULL;
}

static void
tasks_held_frames(kcdata_iter_t iter, struct tasks_held_thread *thread)
{
	const uint32_t type = kcdata_iter_array_elem_type(iter), size = kcdata_iter_array_elem_size(iter);
	const uint32_t count = kcdata_iter_array_elem_count(iter);
	uint64_t *frames = NULL;
	uint32_t most = 0;
	if (type == STACKSHOT_KCTYPE_KERN_STACKFRAME64 || type == STACKSHOT_KCTYPE_KERN_STACKLR64) {
		frames = thread->kernel;
		most = TASKS_HELD_KERNEL;
	} else if (type == STACKSHOT_KCTYPE_USER_STACKFRAME64 || type == STACKSHOT_KCTYPE_USER_STACKLR64) {
		frames = thread->user;
		most = TASKS_HELD_USER;
	}
	for (uint32_t i = 0; size >= sizeof(uint64_t) && i < count && i < most; i++) {
		memcpy(&frames[i], (const char *)kcdata_iter_payload(iter) + (size_t)i * size, sizeof(uint64_t));
	}
}

static void
tasks_held_waits(kcdata_iter_t iter)
{
	const uint32_t type = kcdata_iter_array_elem_type(iter), size = kcdata_iter_array_elem_size(iter);
	const uint32_t count = kcdata_iter_array_elem_count(iter);
	const char *payload = kcdata_iter_payload(iter);
	for (uint32_t i = 0; i < count; i++) {
		if (type == STACKSHOT_KCTYPE_THREAD_WAITINFO && size >= sizeof(thread_waitinfo_v2_t)) {
			thread_waitinfo_v2_t info;
			memcpy(&info, payload + (size_t)i * size, sizeof(info));
			struct tasks_held_thread *thread = tasks_held_find(info.waiter);
			if (thread) {
				thread->type = info.wait_type;
				thread->flags = info.wait_flags;
				thread->owner = info.owner;
				thread->label = thread->label ? thread->label : info.portlabel_id;
			}
		} else if (type == STACKSHOT_KCTYPE_THREAD_TURNSTILEINFO && size >= sizeof(thread_turnstileinfo_v2_t)) {
			thread_turnstileinfo_v2_t info;
			memcpy(&info, payload + (size_t)i * size, sizeof(info));
			struct tasks_held_thread *thread = tasks_held_find(info.waiter);
			if (thread) {
				thread->turnstile = (uint32_t)info.turnstile_flags;
				thread->to = info.turnstile_context;
				thread->hops = info.number_of_hops;
				thread->label = info.portlabel_id ? info.portlabel_id : thread->label;
			}
		}
	}
}

static void
tasks_held_read(unsigned bytes)
{
	struct tasks_held_thread *thread = NULL;
	struct tasks_held_label *label = NULL;
	tasks_held->threads = tasks_held->more = tasks_held->labels = 0;
	kcdata_iter_t iter = kcdata_iter(tasks_held_buffer, bytes);
	KCDATA_ITER_FOREACH(iter) {
		const uint32_t type = kcdata_iter_type(iter), size = kcdata_iter_size(iter);
		if (type == KCDATA_TYPE_CONTAINER_BEGIN && kcdata_iter_container_valid(iter)) {
			const uint32_t kind = kcdata_iter_container_type(iter);
			thread = NULL;
			label = NULL;
			if (kind == STACKSHOT_KCCONTAINER_THREAD && tasks_held->threads == TASKS_HELD_THREADS) {
				tasks_held->more++;
			} else if (kind == STACKSHOT_KCCONTAINER_THREAD) {
				thread = &tasks_held->thread[tasks_held->threads++];
				*thread = (struct tasks_held_thread){.tid = kcdata_iter_container_id(iter), .pid = -1};
			} else if (kind == STACKSHOT_KCCONTAINER_PORTLABEL && tasks_held->labels < TASKS_HELD_LABELS) {
				label = &tasks_held->label[tasks_held->labels++];
				*label = (struct tasks_held_label){.id = (int16_t)kcdata_iter_container_id(iter)};
			}
		} else if (type == KCDATA_TYPE_CONTAINER_END) {
			thread = NULL;
			label = NULL;
		} else if (type == STACKSHOT_KCTYPE_THREAD_SNAPSHOT && thread &&
		    size >= offsetof(struct thread_snapshot_v4, ths_last_run_time)) {
			struct thread_snapshot_v4 shot;
			memcpy(&shot, kcdata_iter_payload(iter), offsetof(struct thread_snapshot_v4, ths_last_run_time));
			thread->event = shot.ths_wait_event;
			const int parked = (shot.ths_ss_flags & kThreadIdleWorker) != 0;
			thread->type = (uint8_t)(parked ? kThreadWaitParkedWorkQueue : kThreadWaitNone);
		} else if (type == STACKSHOT_KCTYPE_PORTLABEL_NAME && label && size) {
			strlcpy(label->name, kcdata_iter_payload(iter), size < sizeof(label->name) ? size : sizeof(label->name));
		} else if (type == STACKSHOT_KCTYPE_SHAREDCACHE_LOADINFO && size >= sizeof(tasks_held->slide)) {
			memcpy(&tasks_held->slide, kcdata_iter_payload(iter), sizeof(tasks_held->slide));
		} else if (type == KCDATA_TYPE_ARRAY && thread && kcdata_iter_array_valid(iter)) {
			tasks_held_frames(iter, thread);
		}
	}
	iter = kcdata_iter(tasks_held_buffer, bytes);
	KCDATA_ITER_FOREACH(iter) {
		if (kcdata_iter_type(iter) == KCDATA_TYPE_ARRAY && kcdata_iter_array_valid(iter)) {
			tasks_held_waits(iter);
		}
	}
}

static int
tasks_held_owner(const struct tasks_held_thread *thread)
{
	if (thread->turnstile & STACKSHOT_TURNSTILE_STATUS_BLOCKED_ON_TASK) {
		return (int)thread->to;
	}
	if (thread->turnstile & STACKSHOT_TURNSTILE_STATUS_THREAD) {
		return tasks_owner_pid(thread->to);
	}
	if (thread->owner == STACKSHOT_WAITOWNER_KERNEL) {
		return 0;
	}
	if (!thread->owner || thread->owner >= STACKSHOT_WAITOWNER_SUSPENDED || thread->type == kThreadWaitSemaphore ||
	    thread->type == kThreadWaitPortReceive || thread->type == kThreadWaitPortSetReceive ||
	    thread->type == kThreadWaitPortSendInTransit) {
		return -1;
	}
	const int is_pid = thread->type == kThreadWaitPortSend || thread->type == kThreadWaitOnProcess;
	return is_pid ? (int)thread->owner : tasks_owner_pid(thread->owner);
}

static const char *
tasks_held_label_name(int16_t id)
{
	for (unsigned i = 0; id > 0 && i < tasks_held->labels; i++) {
		if (tasks_held->label[i].id == id) {
			return tasks_held->label[i].name;
		}
	}
	return "";
}

static int
tasks_held_idle(const struct tasks_held_thread *thread)
{
	return thread->type == kThreadWaitParkedWorkQueue || thread->type == kThreadWaitParkedBoundWorkQueue ||
	       thread->type == kThreadWaitPortSetReceive;
}

static const char *
tasks_held_type(const struct tasks_held_thread *thread)
{
	if (thread->type == kThreadWaitPortReceive && (thread->flags & STACKSHOT_WAITINFO_FLAGS_SPECIALREPLY)) {
		return "reply";
	}
	const unsigned known = sizeof(tasks_held_types) / sizeof(tasks_held_types[0]);
	return thread->type < known ? tasks_held_types[thread->type] : "kernel";
}

static void
tasks_held_stack(const char *name, int pid, const struct tasks_held_thread *thread)
{
	char kernel[TASKS_HELD_KERNEL * 18] = "", user[TASKS_HELD_USER * 18] = "";
	size_t kernel_at = 0, user_at = 0;
	for (unsigned i = 0; i < TASKS_HELD_KERNEL && thread->kernel[i]; i++) {
		kernel_at += scnprintf(kernel + kernel_at, sizeof(kernel) - kernel_at, " %llx", thread->kernel[i]);
	}
	for (unsigned i = 0; i < TASKS_HELD_USER && thread->user[i]; i++) {
		const uint64_t at = thread->user[i], from = at - tasks_held->slide;
		const int cached = from >= TASKS_CACHE_BASE && from < TASKS_CACHE_BASE + TASKS_CACHE_SIZE;
		user_at += scnprintf(user + user_at, sizeof(user) - user_at, " %llx", cached ? from : at);
	}
	printf("tb321fu waits: %.16s %d tid %llu, %.10s %u flags %x event %llx owner %llu, turnstile %x to %llu "
	    "over %u, port %.63s\n", name, pid, thread->tid, tasks_held_type(thread), thread->type, thread->flags,
	    thread->event, thread->owner, thread->turnstile, thread->to, thread->hops,
	    tasks_held_label_name(thread->label));
	printf("tb321fu waits: tid %llu kernel%s\n", thread->tid, kernel);
	printf("tb321fu waits: tid %llu user%s\n", thread->tid, user);
}

static void
tasks_held_row(const char *when, const char *name, int pid)
{
	char row[TASKS_HELD_ROW], part[120];
	unsigned idle = 0, left = 0;
	for (unsigned i = 0; i < tasks_held->threads; i++) {
		struct tasks_held_thread *thread = &tasks_held->thread[i];
		if (tasks_held_idle(thread)) {
			idle++;
		} else {
			thread->pid = tasks_held_owner(thread);
		}
	}
	size_t at = scnprintf(row, sizeof(row), "waits%s, %.16s %d: %u threads, %u idle", when, name, pid,
	    tasks_held->threads + tasks_held->more, idle);
	for (unsigned i = 0; i < tasks_held->threads; i++) {
		const struct tasks_held_thread *thread = &tasks_held->thread[i];
		unsigned same = 0, before = 0;
		if (tasks_held_idle(thread)) {
			continue;
		}
		for (unsigned j = 0; j < tasks_held->threads; j++) {
			const struct tasks_held_thread *other = &tasks_held->thread[j];
			if (!tasks_held_idle(other) && tasks_held_type(other) == tasks_held_type(thread) &&
			    other->pid == thread->pid && other->label == thread->label &&
			    (thread->type || other->event == thread->event)) {
				same++;
				before += j < i;
			}
		}
		tasks_held_stack(name, pid, thread);
		if (before) {
			continue;
		}
		struct tasks_held_named named = {thread->pid, ""};
		if (thread->pid > 0) {
			proc_iterate(TASKS_ALLPROCLIST | TASKS_NOWAITTRANS, tasks_held_name_callout, &named, NULL, NULL);
		}
		const char *port = tasks_held_label_name(thread->label);
		size_t used = scnprintf(part, sizeof(part), "; %u %.10s%s%.63s", same, tasks_held_type(thread),
		    port[0] ? " " : "", port);
		if (thread->pid >= 0) {
			used += scnprintf(part + used, sizeof(part) - used, " > %.16s %d", thread->pid ? named.name : "kernel",
			    thread->pid);
		} else if (!thread->type) {
			used += scnprintf(part + used, sizeof(part) - used, " %llx", thread->event);
		}
		if (at + used + TASKS_HELD_MORE > sizeof(row)) {
			left++;
			continue;
		}
		memcpy(row + at, part, used + 1);
		at += used;
	}
	if (left || tasks_held->more) {
		scnprintf(row + at, sizeof(row) - at, "; left out %u waits, %u threads", left, tasks_held->more);
	}
	(void)native_tb321fu_note(row);
}

void
native_tb321fu_tasks_held(const char *when)
{
	if (!tasks_held_buffer) {
		tasks_held_buffer = kalloc_data(TASKS_HELD_BYTES, Z_WAITOK);
	}
	if (!tasks_held || !tasks_held_buffer) {
		char row[40];
		snprintf(row, sizeof(row), "waits%s, no buffer", when);
		(void)native_tb321fu_note(row);
		return;
	}
	tasks_held->pids = tasks_held->unseen = 0;
	proc_iterate(TASKS_ALLPROCLIST | TASKS_NOWAITTRANS, tasks_held_callout, NULL, NULL, NULL);
	printf("tb321fu waits: round%s of %u processes, %u more not looked at\n", when, tasks_held->pids,
	    tasks_held->unseen);
	for (unsigned i = 0; i < tasks_held->pids; i++) {
		unsigned bytes = 0;
		printf("tb321fu waits: %.16s %d\n", tasks_held->name[i], tasks_held->pid[i]);
		const int rc = tasks_held_shot(tasks_held->pid[i], &bytes);
		if (rc == KERN_SUCCESS) {
			tasks_held_read(bytes);
			tasks_held_row(when, tasks_held->name[i], tasks_held->pid[i]);
		} else {
			char row[80];
			snprintf(row, sizeof(row), "waits%s, %.16s %d: no stackshot, %d", when, tasks_held->name[i],
			    tasks_held->pid[i], rc);
			(void)native_tb321fu_note(row);
		}
	}
}

static void
tasks_prefer(void)
{
	static int written;
	unsigned wanted = 0;
	if (!PE_parse_boot_argn("tb321fu-cores", &wanted, sizeof(wanted))) {
		return;
	}
	const int count = ml_get_max_cpu_number() + 1;
	const uint64_t all = count > 0 && count < 64 ? (1ULL << count) - 1 : 0;
	processor_set_t pset = cpu_to_processor(0)->processor_set;
	uint64_t running = 0, together = 0;
	for (int cpu = 0; cpu < count; cpu++) {
		cpu_data_t *cdp = cpu_datap(cpu);
		processor_t processor = cpu_to_processor(cpu);
		if (cdp && cdp->cpu_running) {
			running |= 1ULL << cpu;
		}
		if (processor && processor->processor_set == pset) {
			together |= 1ULL << cpu;
		}
	}
	if (count != TASKS_CPUS || running != all) {
		printf("tb321fu display: cores not all running, %llx of %d\n", running, TASKS_CPUS);
		return;
	}
	const uint32_t rule = wanted >> TASKS_CPUS;
	wanted &= (1U << TASKS_CPUS) - 1;
	if (!wanted || rule > 1 || together != all) {
		printf("tb321fu display: cores refused, mask %x rule %x, one set %llx of %llx\n", wanted, rule, together, all);
		return;
	}
	unsigned take = 0, front = 0;
	uint64_t age = 0;
	if (rule == 1 && PE_parse_boot_argn("tb321fu-take", &take, sizeof(take)) && take == 1) {
		nanoseconds_to_absolutetime(TASKS_TAKE_AGE_NS, &age);
	}
	if (rule == 1) {
		(void)PE_parse_boot_argn("tb321fu-front", &front, sizeof(front));
	}
	spl_t s = splsched();
	pset_lock(pset);
	if (!written) {
		pset->perfcontrol_cpu_preferred_bitmask = wanted;
		pset->perfcontrol_cpu_migration_bitmask = all & ~(uint64_t)wanted;
		tb321fu_sched_rule = rule;
		tb321fu_take_age = age;
		tb321fu_front_rule = front == 1;
	}
	const uint64_t preferred = pset->perfcontrol_cpu_preferred_bitmask;
	const uint64_t avoided = pset->perfcontrol_cpu_migration_bitmask;
	const int last = pset->cpu_preferred_last_chosen;
	pset_unlock(pset);
	splx(s);
	written = 1;
	printf("tb321fu display: cores preferred %llx avoided %llx, last %d, rule %u, declined %llu sent %llu took %llu "
	    "pressed %llu\n", preferred, avoided, last, tb321fu_sched_rule, tb321fu_sched_counts[TASKS_DECLINED],
	    tb321fu_sched_counts[TASKS_SENT], tb321fu_sched_counts[TASKS_TOOK], tb321fu_sched_counts[TASKS_PRESSED]);
	if (tb321fu_take_age) {
		printf("tb321fu display: cores asked %llu came %llu elsewhere %llu slice %llu\n",
		    tb321fu_take_counts[TB321FU_ASKED], tb321fu_take_counts[TB321FU_CAME],
		    tb321fu_take_counts[TB321FU_ELSEWHERE], tb321fu_take_counts[TB321FU_SLICE]);
	}
	if (tb321fu_front_rule) {
		printf("tb321fu display: cores front %llu past idle %llu left %llu\n", tb321fu_front_counts[TB321FU_FRONT_SENT],
		    tb321fu_front_counts[TB321FU_FRONT_PAST_IDLE], tb321fu_front_counts[TB321FU_FRONT_LEFT]);
	}
}

int
native_tb321fu_tasks_taken(uint64_t taken[4])
{
	for (unsigned i = 0; i < TB321FU_TAKE_COUNTS; i++) {
		taken[i] = tb321fu_take_counts[i];
	}
	return tb321fu_take_age != 0;
}

enum { TASKS_SLOWS = 6, TASKS_SLOWS_FRAME = 3, TASKS_SLOW_IMAGES = 512, TASKS_SLOW_PAUSE_MS = 3 };
#define TASKS_SLOW_REACH (256ULL * 1024 * 1024)

static struct tasks_slow {
	uint32_t at, since;
	uint64_t slide;
	struct tasks_held_thread thread;
} tasks_slows[TASKS_SLOWS];
static struct tasks_slow_image {
	uint64_t base;
	uint8_t uuid[4];
} tasks_slow_images[TASKS_SLOW_IMAGES];
static uint32_t tasks_slow_count, tasks_slow_asked, tasks_slow_image_count;
static uint64_t tasks_slow_end;
static int tasks_slow_busy;

static int
tasks_on_core(thread_t thread)
{
	for (int cpu = 0; cpu <= ml_get_max_cpu_number(); cpu++) {
		const processor_t processor = cpu_to_processor(cpu);
		if (processor && processor->active_thread == thread) {
			return 1;
		}
	}
	return 0;
}

static void
tasks_slow_images_read(kcdata_iter_t iter)
{
	const uint32_t size = kcdata_iter_array_elem_size(iter), count = kcdata_iter_array_elem_count(iter);
	tasks_slow_image_count = 0;
	for (uint32_t i = 0; size >= sizeof(struct user64_dyld_uuid_info) && i < count && i < TASKS_SLOW_IMAGES; i++) {
		struct user64_dyld_uuid_info info;
		memcpy(&info, (const char *)kcdata_iter_payload(iter) + (size_t)i * size, sizeof(info));
		struct tasks_slow_image *const image = &tasks_slow_images[tasks_slow_image_count++];
		image->base = info.imageLoadAddress;
		memcpy(image->uuid, info.imageUUID, sizeof(image->uuid));
	}
}

static int
tasks_slow_read(void *buffer, unsigned bytes, struct tasks_slow *slow)
{
	int within = 0;
	kcdata_iter_t iter = kcdata_iter(buffer, bytes);
	KCDATA_ITER_FOREACH(iter) {
		const uint32_t type = kcdata_iter_type(iter), size = kcdata_iter_size(iter);
		if (type == KCDATA_TYPE_CONTAINER_BEGIN && kcdata_iter_container_valid(iter)) {
			within = kcdata_iter_container_type(iter) == STACKSHOT_KCCONTAINER_THREAD &&
			    kcdata_iter_container_id(iter) == tasks_swap_tid;
		} else if (type == KCDATA_TYPE_CONTAINER_END) {
			within = 0;
		} else if (type == STACKSHOT_KCTYPE_SHAREDCACHE_LOADINFO && size >= sizeof(slow->slide)) {
			memcpy(&slow->slide, kcdata_iter_payload(iter), sizeof(slow->slide));
		} else if (type == KCDATA_TYPE_ARRAY && kcdata_iter_array_valid(iter)) {
			if (kcdata_iter_array_elem_type(iter) == KCDATA_TYPE_LIBRARY_LOADINFO64) {
				tasks_slow_images_read(iter);
			} else if (within) {
				tasks_held_frames(iter, &slow->thread);
			}
		}
	}
	return slow->thread.user[0] || slow->thread.kernel[0];
}

static void
tasks_slow_main(__unused void *arg, __unused wait_result_t result)
{
	static int pause;
	const thread_t kept = tasks_swap_thread;
	void *buffer = kalloc_data(TASKS_HELD_BYTES, Z_WAITOK);
	uint64_t slow = 0, late = 0, last = 0;
	uint32_t kept_of_last = 0;
	nanoseconds_to_absolutetime(TASKS_SLOW_NS, &slow);
	nanoseconds_to_absolutetime(TASKS_REST_NS, &late);
	while (buffer && tasks_slow_count < TASKS_SLOWS && mach_absolute_time() < tasks_slow_end) {
		uint32_t running, disabled;
		unsigned bytes = 0;
		assert_wait_timeout((event_t)&pause, THREAD_UNINT, TASKS_SLOW_PAUSE_MS, NSEC_PER_MSEC);
		thread_block(THREAD_CONTINUE_NULL);
		const uint64_t now = mach_absolute_time(), accepted = __atomic_load_n(&tasks_accept_at, __ATOMIC_RELAXED);
		if (now < accepted + slow || now > accepted + late || !tasks_on_core(kept)) {
			continue;
		}
		kept_of_last = accepted == last ? kept_of_last : 0;
		last = accepted;
		if (kept_of_last == TASKS_SLOWS_FRAME) {
			continue;
		}
		tasks_gate(&running, &disabled);
		tasks_slow_asked++;
		if (running > 1 && disabled) {
			continue;
		}
		const uint64_t begun = __atomic_load_n(&tasks_mark_at, __ATOMIC_ACQUIRE);
		struct tasks_slow one = {.at = tasks_ms(now > begun ? now - begun : 0), .since = tasks_ms(now - accepted)};
		if (stack_snapshot_from_kernel(tasks_swap_pid, buffer, TASKS_HELD_BYTES,
		    TASKS_SHOT_FLAGS | STACKSHOT_SAVE_LOADINFO, 0, 0, &bytes) == KERN_SUCCESS &&
		    tasks_slow_read(buffer, bytes, &one)) {
			kept_of_last++;
			tasks_slows[tasks_slow_count] = one;
			__atomic_store_n(&tasks_slow_count, tasks_slow_count + 1, __ATOMIC_RELEASE);
		}
	}
	if (buffer) {
		kfree_data(buffer, TASKS_HELD_BYTES);
	}
	__atomic_store_n(&tasks_slow_busy, 0, __ATOMIC_RELEASE);
	thread_terminate(current_thread());
}

void
native_tb321fu_tasks_slow_watch(uint32_t ms)
{
	if (tasks_slow_end || !__atomic_load_n(&tasks_swap_ready, __ATOMIC_ACQUIRE)) {
		return;
	}
	uint64_t length = 0;
	nanoseconds_to_absolutetime(ms * (uint64_t)NSEC_PER_MSEC, &length);
	tasks_slow_end = mach_absolute_time() + length;
	__atomic_store_n(&tasks_slow_busy, 1, __ATOMIC_RELEASE);
	thread_t thread = THREAD_NULL;
	const kern_return_t status = kernel_thread_start(tasks_slow_main, NULL, &thread);
	if (status == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		__atomic_store_n(&tasks_slow_busy, 0, __ATOMIC_RELEASE);
		printf("tb321fu reads: no thread for the slow frames, %d\n", status);
	}
}

void
native_tb321fu_tasks_slow_rows(const char *name)
{
	const int busy = __atomic_load_n(&tasks_slow_busy, __ATOMIC_ACQUIRE);
	const uint32_t count = busy ? 0 : tasks_slow_count;
	char row[TASKS_ROW];
	snprintf(row, sizeof(row), "%.24s, swap thread at work over 22 ms, looked %u times, %u stacks, %u images%s", name,
	    tasks_slow_asked, count, tasks_slow_image_count, busy ? ", still looking" : "");
	native_tb321fu_mark_row(row);
	for (uint32_t i = 0; i < count; i++) {
		const struct tasks_slow *const slow = &tasks_slows[i];
		size_t at = scnprintf(row, sizeof(row), "%.24s, slow %u, at %u ms, %u after a frame:", name, i, slow->at,
		    slow->since);
		for (unsigned k = 0; k < TASKS_HELD_USER && slow->thread.user[k]; k++) {
			const uint64_t place = slow->thread.user[k], from = place - slow->slide;
			const struct tasks_slow_image *best = NULL;
			for (uint32_t n = 0; n < tasks_slow_image_count; n++) {
				const struct tasks_slow_image *const image = &tasks_slow_images[n];
				best = image->base <= place && (!best || image->base > best->base) ? image : best;
			}
			if (from >= TASKS_CACHE_BASE && from < TASKS_CACHE_BASE + TASKS_CACHE_SIZE) {
				at += scnprintf(row + at, sizeof(row) - at, " %llx", from);
			} else if (best && place - best->base < TASKS_SLOW_REACH) {
				at += scnprintf(row + at, sizeof(row) - at, " %02x%02x%02x%02x+%llx", best->uuid[0], best->uuid[1],
				    best->uuid[2], best->uuid[3], place - best->base);
			} else {
				at += scnprintf(row + at, sizeof(row) - at, " ?");
			}
		}
		native_tb321fu_mark_row(row);
		at = scnprintf(row, sizeof(row), "%.24s, slow %u, kernel:", name, i);
		for (unsigned k = 0; k < TASKS_HELD_KERNEL && slow->thread.kernel[k]; k++) {
			at += scnprintf(row + at, sizeof(row) - at, " %llx", slow->thread.kernel[k]);
		}
		if (slow->thread.kernel[0]) {
			native_tb321fu_mark_row(row);
		}
	}
}

static void
tasks_signals(void)
{
	const uint64_t longest = __atomic_exchange_n(&tb321fu_sched_longest[0], 0, __ATOMIC_RELAXED);
	printf("tb321fu display: core signals %llu, over 1 ms %llu 10 ms %llu, longest since the last report %u us\n",
	    tb321fu_sched_counts[TASKS_SIGNALS], tb321fu_sched_counts[TASKS_OVER_1_MS],
	    tb321fu_sched_counts[TASKS_OVER_10_MS], tasks_us(longest));
}

static uint32_t
tasks_clock(void)
{
	uint64_t best = UINT64_MAX;
	for (unsigned attempt = 0; attempt < TASKS_CLOCK_TRIES; attempt++) {
		uint64_t value = attempt, rounds = TASKS_CLOCK_ADDS / 100;
		const uint64_t start = mach_absolute_time();
		__asm__ volatile (
			"1:\n"
			".rept 100\n"
			"add %0, %0, #1\n"
			".endr\n"
			"subs %1, %1, #1\n"
			"b.ne 1b\n"
			: "+r"(value), "+r"(rounds) : : "cc");
		const uint64_t took = mach_absolute_time() - start;
		if (took < best) {
			best = took;
		}
	}
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(best, &ns);
	return ns ? (uint32_t)(TASKS_CLOCK_ADDS * 1000ULL / ns) : 0;
}

uint32_t
native_tb321fu_tasks_mhz(void)
{
	return tasks_clock();
}

static void
tasks_clocks(void *arg, wait_result_t result)
{
	uint32_t mhz[TASKS_CPUS] = {0};
	uint64_t quiet = 0;
	nanoseconds_to_absolutetime(TASKS_CLOCK_QUIET_NS, &quiet);
	for (int cpu = 0; cpu < TASKS_CPUS; cpu++) {
		if (__atomic_load_n(&native_tb321fu_mark_open, __ATOMIC_ACQUIRE)) {
			break;
		}
		if ((cpu == TASKS_COPIER_CPU || cpu == tasks_swap_core) &&
		    mach_absolute_time() - __atomic_load_n(&tasks_accept_at, __ATOMIC_RELAXED) < quiet) {
			continue;
		}
		if (native_tb321fu_tasks_bind(cpu) == cpu) {
			mhz[cpu] = tasks_clock();
		}
	}
	printf("tb321fu display: core mhz %u %u %u %u %u %u %u %u\n", mhz[0], mhz[1], mhz[2], mhz[3], mhz[4], mhz[5],
	    mhz[6], mhz[7]);
	__atomic_store_n(&tasks_clocks_busy, 0, __ATOMIC_RELEASE);
	thread_terminate(current_thread());
}

static void
tasks_clocks_start(void)
{
	const uint64_t now = mach_absolute_time();
	uint64_t gap = 0;
	nanoseconds_to_absolutetime(TASKS_SHOT_GAP_NS, &gap);
	if (__atomic_load_n(&native_tb321fu_mark_open, __ATOMIC_ACQUIRE) || (tasks_clocks_at && now - tasks_clocks_at < gap) ||
	    __atomic_load_n(&tasks_clocks_busy, __ATOMIC_ACQUIRE)) {
		return;
	}
	tasks_clocks_at = now;
	__atomic_store_n(&tasks_clocks_busy, 1, __ATOMIC_RELEASE);
	thread_t thread = THREAD_NULL;
	const kern_return_t status = kernel_thread_start(tasks_clocks, NULL, &thread);
	if (status == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		__atomic_store_n(&tasks_clocks_busy, 0, __ATOMIC_RELEASE);
		printf("tb321fu display: core mhz thread refused, %d\n", status);
	}
}

void
native_tb321fu_tasks_report(void)
{
	tasks_prefer();
	tasks_signals();
	tasks_clocks_start();
	static struct tasks_walk walk;
	uint32_t running = 0, disabled = 0;
	tasks_gate(&running, &disabled);
	const uint32_t held = running > 1 && disabled ? 1 : 0;
	if (held) {
		tasks_unsignalled++;
	}
	if (!tasks_sched_done) {
		tasks_sched_done = 1;
		printf("tb321fu display: scheduler %.16s\n", sched_string);
	}
	if (!tasks_shot_done && !held) {
		unsigned bytes = 0;
		uint32_t us = 0, inner = 0, outer = 0;
		int rc = tasks_shot(0, &bytes, &us);
		if (rc == KERN_SUCCESS) {
			tasks_shot_duration(bytes, &inner, &outer);
		}
		tasks_shot_done = 1;
		printf("tb321fu display: first shot pid %d, %u us %u bytes rc %d, inner %u us outer %u us\n", 0,
		    us, bytes, rc, inner, outer);
	}
	memset(&walk, 0, sizeof(walk));
	proc_iterate(TASKS_ALLPROCLIST | TASKS_NOWAITTRANS, tasks_callout, &walk, NULL, NULL);
	for (uint32_t i = 0; i < TASKS_ENTRIES; i++) {
		if (tasks_table[i].pid > 0) {
			tasks_table[i].pid = 0;
			tasks_table[i].ms = 0;
		} else {
			tasks_table[i].pid = -tasks_table[i].pid;
		}
	}
	for (unsigned i = 0; i < 6; i++) {
		printf("tb321fu display: task %.16s, count %u pid %d, user %u system %u ms\n", tasks_names[i],
		    walk.named[i].count, walk.named[i].pid, (uint32_t)walk.named[i].user, (uint32_t)walk.named[i].system);
	}
	struct recount_times_mach kernel = recount_task_times(kernel_task);
	printf("tb321fu display: task %.16s, count %u pid %d, user %u system %u ms\n", "kernel_task", 1U, 0,
	    tasks_ms(kernel.rtm_user), tasks_ms(kernel.rtm_system));
	printf("tb321fu display: faults, pageins %llu decompressions %llu, %.16s faults %llu pageins %llu\n",
	    counter_load(&vm_statistics_pageins), counter_load(&vm_statistics_decompressions), tasks_names[0], walk.faults,
	    walk.pageins);
	for (unsigned i = 0; i < TASKS_TOPS; i++) {
		if (walk.top[i].pid && walk.top[i].ms) {
			printf("tb321fu display: top %u %.16s pid %d, %u ms since the last report\n", i + 1, walk.top[i].name,
			    walk.top[i].pid, walk.top[i].ms);
		}
	}
	for (unsigned i = 0; i < 2; i++) {
		struct tasks_threads *threads = &walk.threads[i];
		printf("tb321fu display: threads %.16s pid %d, running %u waiting %u uninterruptible %u stopped %u halted %u, "
		    "main %d hint %u cpu %d\n", tasks_names[i + 2], threads->pid, threads->states[TH_STATE_RUNNING],
		    threads->states[TH_STATE_WAITING], threads->states[TH_STATE_UNINTERRUPTIBLE],
		    threads->states[TH_STATE_STOPPED], threads->states[TH_STATE_HALTED], threads->main, threads->hint,
		    threads->pid > 0 ? threads->cpu : -1);
	}
	uint64_t now = mach_absolute_time(), gap = 0;
	nanoseconds_to_absolutetime(TASKS_SHOT_GAP_NS, &gap);
	uint32_t skipped = !held && ml_get_cpu_count() > 1 && tasks_shots_at && now - tasks_shots_at < gap ? 1 : 0;
	uint32_t shots = 0, inner = 0, outer = 0, longest = 0;
	if (!held && !skipped) {
		struct tasks_wait waits[2];
		for (unsigned i = 0; i < 2; i++) {
			struct tasks_threads *threads = &walk.threads[i];
			struct tasks_wait *wait = &waits[i];
			memset(wait, 0, sizeof(*wait));
			wait->rc = -1;
			if (threads->pid > 0) {
				unsigned bytes = 0;
				wait->rc = tasks_shot(threads->pid, &bytes, &wait->us);
				shots++;
				if (wait->rc == KERN_SUCCESS) {
					tasks_wait_scan(bytes, threads->tid, wait);
					tasks_shot_duration(bytes, &wait->inner, &wait->outer);
				} else if (wait->rc == KERN_LOCK_OWNED) {
					tasks_owned++;
				}
				inner += wait->inner;
				outer += wait->outer;
				if (wait->outer > longest) {
					longest = wait->outer;
				}
			}
			if (wait->turnstile & STACKSHOT_TURNSTILE_STATUS_BLOCKED_ON_TASK) {
				wait->pid = (int)wait->to;
			} else if (wait->turnstile & STACKSHOT_TURNSTILE_STATUS_THREAD) {
				wait->pid = tasks_owner_pid(wait->to);
			}
		}
		for (unsigned i = 0; i < 2; i++) {
			struct tasks_threads *threads = &walk.threads[i];
			struct tasks_wait *wait = &waits[i];
			printf("tb321fu display: wait %.16s pid %d tid %llu, type %u flags %x owner %llu, turnstile %x "
			    "hops %u to %llu pid %d, shot %u us rc %d\n", tasks_names[i + 2], threads->pid,
			    threads->tid, wait->type, wait->flags, wait->owner, wait->turnstile, wait->hops, wait->to,
			    wait->pid, wait->us, wait->rc);
		}
		if (shots) {
			tasks_shots_at = now;
		}
	}
	printf("tb321fu display: shots %u, inner %u us outer %u us, longest outer %u us, skipped %u, unsignalled %u, "
	    "owned %u, gate running %u disabled %u\n", shots, inner, outer, longest, skipped, tasks_unsignalled,
	    tasks_owned, running, disabled);
}
