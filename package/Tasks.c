// SPDX-License-Identifier: GPL-2.0-or-later
#include <kern/clock.h>
#include <kern/misc_protos.h>
#include <kern/processor.h>
#include <kern/queue.h>
#include <kern/recount.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <mach/machine.h>
#include <mach/thread_info.h>
#include <string.h>

#define TASKS_ALLPROCLIST 1U
#define TASKS_NOWAITTRANS 4U
#define TASKS_RETURNED 0
#define TASKS_ENTRIES 1024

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
};

struct tasks_top {
	int pid;
	uint32_t ms;
	char name[17];
};

struct tasks_walk {
	struct tasks_named named[6];
	struct tasks_threads threads[2];
	struct tasks_top top[3];
};

static const char *const tasks_names[6] = {"WindowServer", "loginwindow", "MenuBarAgent", "Language Chooser", "log",
	                                   "logd"};
static struct tasks_entry tasks_table[TASKS_ENTRIES];
static thread_t tasks_swap_thread;
static uint64_t tasks_swap_tid;
static int tasks_swap_pid;
static int tasks_swap_ready;

static uint32_t
tasks_ms(uint64_t abstime)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(abstime, &ns);
	return (uint32_t)(ns / 1000000);
}

void
native_tb321fu_tasks_cpu(int cpu, uint32_t ticks[3])
{
	natural_t load[CPU_STATE_MAX] = {0};
	processor_t processor = cpu_to_processor(cpu);
	if (processor) {
		processor_cpu_load_info(processor, load);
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
			__atomic_store_n(&tasks_swap_ready, 1, __ATOMIC_RELEASE);
			kept = thread;
		} else {
			thread_deallocate(thread);
			kept = none;
		}
	}
	return thread == kept;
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

void
native_tb321fu_tasks_swap_thread(int *pid, uint64_t *tid, int *state, uint32_t *hint, uint32_t *user,
    uint32_t *system)
{
	*pid = 0;
	*tid = 0;
	*state = 0;
	*hint = 0;
	*user = 0;
	*system = 0;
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
}

static void
tasks_threads_of(task_t task, int pid, struct tasks_threads *threads)
{
	thread_t thread;
	int first = 1;
	memset(threads, 0, sizeof(*threads));
	threads->pid = pid;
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
			first = 0;
		}
	}
	task_unlock(task);
}

static void
tasks_rank(struct tasks_walk *walk, int pid, const char *name, uint32_t ms)
{
	unsigned slot = 3;
	while (slot > 0 && (!walk->top[slot - 1].pid || walk->top[slot - 1].ms < ms)) {
		slot--;
	}
	if (slot == 3) {
		return;
	}
	for (unsigned i = 2; i > slot; i--) {
		walk->top[i] = walk->top[i - 1];
	}
	walk->top[slot].pid = pid;
	walk->top[slot].ms = ms;
	strlcpy(walk->top[slot].name, name, sizeof(walk->top[slot].name));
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
			if (i == 2 || i == 3) {
				tasks_threads_of(task, pid, &walk->threads[i - 2]);
			}
		}
		return TASKS_RETURNED;
	}
	tasks_rank(walk, pid, name, tasks_rise(pid, user + system));
	return TASKS_RETURNED;
}

void
native_tb321fu_tasks_report(void)
{
	static struct tasks_walk walk;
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
	for (unsigned i = 0; i < 3; i++) {
		if (walk.top[i].pid && walk.top[i].ms) {
			printf("tb321fu display: top %u %.16s pid %d, %u ms since the last report\n", i + 1, walk.top[i].name,
			    walk.top[i].pid, walk.top[i].ms);
		}
	}
	for (unsigned i = 0; i < 2; i++) {
		struct tasks_threads *threads = &walk.threads[i];
		printf("tb321fu display: threads %.16s pid %d, running %u waiting %u uninterruptible %u stopped %u halted %u, "
		    "main %d hint %u\n", tasks_names[i + 2], threads->pid, threads->states[TH_STATE_RUNNING],
		    threads->states[TH_STATE_WAITING], threads->states[TH_STATE_UNINTERRUPTIBLE],
		    threads->states[TH_STATE_STOPPED], threads->states[TH_STATE_HALTED], threads->main, threads->hint);
	}
}
