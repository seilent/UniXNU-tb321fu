// SPDX-License-Identifier: GPL-2.0-or-later
#include <kern/clock.h>
#include <kern/debug.h>
#include <kern/kalloc.h>
#include <kern/kcdata.h>
#include <kern/misc_protos.h>
#include <kern/processor.h>
#include <kern/queue.h>
#include <kern/recount.h>
#include <kern/spl.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/waitq.h>
#include <mach/machine.h>
#include <mach/thread_info.h>
#include <os/atomic_private.h>
#include <string.h>

#define TASKS_ALLPROCLIST 1U
#define TASKS_NOWAITTRANS 4U
#define TASKS_RETURNED 0
#define TASKS_ENTRIES 1024
#define TASKS_SHOT_BYTES (256U * 1024U)
#define TASKS_SHOT_FLAGS \
	(STACKSHOT_KCDATA_FORMAT | STACKSHOT_THREAD_WAITINFO | STACKSHOT_TRYLOCK | STACKSHOT_NO_IO_STATS)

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
	struct tasks_top top[3];
};

static const char *const tasks_names[6] = {"WindowServer", "loginwindow", "MenuBarAgent", "Language Chooser", "log",
	                                   "logd"};
static struct tasks_entry tasks_table[TASKS_ENTRIES];
static thread_t tasks_swap_thread;
static uint64_t tasks_swap_tid;
static int tasks_swap_pid;
static int tasks_swap_ready;
static thread_t tasks_copier;
static uint64_t tasks_copier_tid;
static uint32_t tasks_copier_classes[4];
static void *tasks_shot_buffer;
static int tasks_shot_done;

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

void
native_tb321fu_tasks_copier(int slot)
{
	if (!__atomic_load_n(&tasks_copier, __ATOMIC_ACQUIRE)) {
		thread_t thread = current_thread();
		thread_reference(thread);
		tasks_copier_tid = thread_tid(thread);
		__atomic_store_n(&tasks_copier, thread, __ATOMIC_RELEASE);
	}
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
	thread_unlock(kept);
	splx(s);
	tasks_copier_classes[kind]++;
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

void
native_tb321fu_tasks_report(void)
{
	static struct tasks_walk walk;
	if (!tasks_shot_done) {
		unsigned bytes = 0;
		uint32_t us = 0;
		int rc = tasks_shot(0, &bytes, &us);
		tasks_shot_done = 1;
		printf("tb321fu display: first shot pid %d, %u us %u bytes rc %d\n", 0, us, bytes, rc);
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
	struct tasks_wait waits[2];
	for (unsigned i = 0; i < 2; i++) {
		struct tasks_threads *threads = &walk.threads[i];
		struct tasks_wait *wait = &waits[i];
		memset(wait, 0, sizeof(*wait));
		wait->rc = -1;
		if (threads->pid > 0) {
			unsigned bytes = 0;
			wait->rc = tasks_shot(threads->pid, &bytes, &wait->us);
			if (wait->rc == KERN_SUCCESS) {
				tasks_wait_scan(bytes, threads->tid, wait);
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
		printf("tb321fu display: wait %.16s pid %d tid %llu, type %u flags %x owner %llu, turnstile %x hops %u to %llu "
		    "pid %d, shot %u us rc %d\n", tasks_names[i + 2], threads->pid, threads->tid, wait->type, wait->flags,
		    wait->owner, wait->turnstile, wait->hops, wait->to, wait->pid, wait->us, wait->rc);
	}
}
