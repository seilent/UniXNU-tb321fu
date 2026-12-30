// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/queue.h>
#include <sys/refcnt.h>
#include <sys/task.h>
#include <sys/timeout.h>
#include "Inner.h"

#define TICK_NS 10000000ULL
#define REFERENCE_WAIT_NS 5000000000ULL

struct taskq {
	struct task_list tasks;
};

struct proc *curproc;

static struct taskq queues[] = {{TAILQ_HEAD_INITIALIZER(queues[0].tasks)},
				{TAILQ_HEAD_INITIALIZER(queues[1].tasks)},
				{TAILQ_HEAD_INITIALIZER(queues[2].tasks)}};
static bool queue_taken;
struct taskq *const systq = &queues[0];
struct taskq *const systqmp = &queues[1];
static struct circq soft = {&soft, &soft}, sleeping = {&sleeping, &sleeping};

int
tsleep_nsec(const volatile void *channel, int priority, const char *name, uint64_t ns)
{
	if (!wifiOnWorker() || ns == 0) {
		return EWOULDBLOCK;
	}
	return wifiBlock(channel, MIN(ns, WIFI_LONGEST_WAIT_NS)) ? 0 : EWOULDBLOCK;
}

void
wakeup(const volatile void *channel)
{
	wifiRouse(channel);
}

void
delay(u_int us)
{
	wifiPause(us);
}

time_t
getuptime(void)
{
	return (time_t)(wifiNow() / 1000000000ULL);
}

uint64_t
getnsecuptime(void)
{
	return wifiNow();
}

void
getmicrouptime(struct timeval *now)
{
	const uint64_t ns = wifiNow();

	now->tv_sec = (time_t)(ns / 1000000000ULL);
	now->tv_usec = (suseconds_t)(ns % 1000000000ULL / 1000);
}

int
ratecheck(struct timeval *last, const struct timeval *interval)
{
	struct timeval now, passed;

	getmicrouptime(&now);
	timersub(&now, last, &passed);
	if (last->tv_sec != 0 && (passed.tv_sec < interval->tv_sec ||
	    (passed.tv_sec == interval->tv_sec && passed.tv_usec < interval->tv_usec))) {
		return 0;
	}
	*last = now;
	return 1;
}

int
ppsratecheck(struct timeval *last, int *count, int most)
{
	const struct timeval second = {.tv_sec = 1};

	if (ratecheck(last, &second)) {
		*count = 0;
	}
	return (*count)++ < most;
}

int
splnet(void)
{
	return 0;
}

void
splx(int level)
{
}

void
splassert(int level)
{
}

void
rw_init(struct rwlock *lock, const char *name)
{
	*lock = (struct rwlock){.rwl_name = name};
}

int
rw_enter(struct rwlock *lock, int flags)
{
	if (lock->rwl_owner != NULL) {
		if (flags & RW_NOSLEEP) {
			return EBUSY;
		}
		wifiEnd("a lock taken twice");
	}
	lock->rwl_owner = lock;
	return 0;
}

void
rw_enter_write(struct rwlock *lock)
{
	(void)rw_enter(lock, RW_WRITE);
}

void
rw_exit(struct rwlock *lock)
{
	lock->rwl_owner = NULL;
}

void
rw_assert_wrlock(struct rwlock *lock)
{
}

void
refcnt_init(struct refcnt *r)
{
	*r = (struct refcnt)REFCNT_INITIALIZER();
}

void
refcnt_take(struct refcnt *r)
{
	r->r_refs++;
}

int
refcnt_rele(struct refcnt *r)
{
	if (r->r_refs == 0) {
		wifiEnd("a reference given back twice");
	}
	return --r->r_refs == 0;
}

void
refcnt_rele_wake(struct refcnt *r)
{
	if (refcnt_rele(r)) {
		wakeup(r);
	}
}

void
refcnt_finalize(struct refcnt *r, const char *name)
{
	const uint64_t end = wifiNow() + REFERENCE_WAIT_NS;

	(void)refcnt_rele(r);
	while (r->r_refs != 0) {
		const uint64_t now = wifiNow();

		if (now >= end || tsleep_nsec(r, PWAIT, name, end - now) != 0) {
			wifiEnd("references stay");
		}
	}
}

struct taskq *
taskq_create(const char *name, unsigned int threads, int ipl, unsigned int flags)
{
	if (queue_taken) {
		return NULL;
	}
	queue_taken = true;
	return &queues[2];
}

void
task_set(struct task *t, void (*function)(void *), void *argument)
{
	*t = (struct task){.t_func = function, .t_arg = argument};
}

int
task_add(struct taskq *q, struct task *t)
{
	if (task_pending(t)) {
		return 0;
	}
	t->t_flags |= TASK_ONQUEUE;
	TAILQ_INSERT_TAIL(&q->tasks, t, t_entry);
	wifiWorkerCall();
	return 1;
}

int
task_del(struct taskq *q, struct task *t)
{
	if (!task_pending(t)) {
		return 0;
	}
	t->t_flags &= ~TASK_ONQUEUE;
	TAILQ_REMOVE(&q->tasks, t, t_entry);
	return 1;
}

static void
circq_out(struct timeout *t)
{
	t->to_list.next->prev = t->to_list.prev;
	t->to_list.prev->next = t->to_list.next;
	t->to_list = (struct circq){NULL, NULL};
}

static void
circq_in(struct circq *before, struct timeout *t)
{
	t->to_list = (struct circq){before, before->prev};
	before->prev->next = &t->to_list;
	before->prev = &t->to_list;
}

static uint64_t
timeout_end(const struct timeout *t)
{
	return (uint64_t)t->to_abstime.tv_sec * 1000000000ULL + (uint64_t)t->to_abstime.tv_nsec;
}

static struct timeout *
timeout_of(struct circq *entry)
{
	return (struct timeout *)entry;
}

static void
timeout_run(struct timeout *t)
{
	void (*const function)(void *) = t->to_func;
	void *const argument = t->to_arg;

	circq_out(t);
	t->to_flags = (t->to_flags & ~TIMEOUT_ONQUEUE) | TIMEOUT_TRIGGERED;
	function(argument);
}

bool
wifiRunTasks(void)
{
	bool ran = false;

	for (unsigned int index = 0; index < nitems(queues); index++) {
		struct task *const t = TAILQ_FIRST(&queues[index].tasks);

		if (t != NULL) {
			void (*const function)(void *) = t->t_func;
			void *const argument = t->t_arg;

			(void)task_del(&queues[index], t);
			function(argument);
			ran = true;
		}
	}
	if (sleeping.next != &sleeping) {
		timeout_run(timeout_of(sleeping.next));
		ran = true;
	}
	return ran;
}

uint64_t
wifiRunTimeouts(uint64_t now)
{
	while (soft.next != &soft && timeout_end(timeout_of(soft.next)) <= now) {
		struct timeout *const t = timeout_of(soft.next);

		if (t->to_flags & TIMEOUT_PROC) {
			circq_out(t);
			circq_in(&sleeping, t);
			wifiWorkerCall();
		} else {
			timeout_run(t);
		}
	}
	return soft.next != &soft ? timeout_end(timeout_of(soft.next)) : UINT64_MAX;
}

void
timeout_set(struct timeout *t, void (*function)(void *), void *argument)
{
	*t = (struct timeout){.to_func = function, .to_arg = argument, .to_flags = TIMEOUT_INITIALIZED,
			      .to_kclock = KCLOCK_NONE};
}

void
timeout_set_proc(struct timeout *t, void (*function)(void *), void *argument)
{
	timeout_set(t, function, argument);
	t->to_flags |= TIMEOUT_PROC;
}

static int
timeout_add_in(struct timeout *t, uint64_t ns)
{
	const uint64_t end = wifiNow() + MIN(ns, UINT64_MAX / 4);
	const int added = !timeout_pending(t);
	struct circq *before;

	if (!added) {
		circq_out(t);
	}
	before = soft.next;
	while (before != &soft && timeout_end(timeout_of(before)) <= end) {
		before = before->next;
	}
	t->to_abstime = (struct timespec){.tv_sec = (time_t)(end / 1000000000ULL), .tv_nsec = (long)(end % 1000000000ULL)};
	t->to_flags = (t->to_flags & ~TIMEOUT_TRIGGERED) | TIMEOUT_ONQUEUE;
	circq_in(before, t);
	if (soft.next == &t->to_list) {
		wifiEventCall();
	}
	return added;
}

int
timeout_add(struct timeout *t, int count)
{
	return timeout_add_in(t, (uint64_t)MAX(count, 0) * TICK_NS);
}

int
timeout_add_sec(struct timeout *t, int count)
{
	return timeout_add_in(t, SEC_TO_NSEC((uint64_t)MAX(count, 0)));
}

int
timeout_add_msec(struct timeout *t, uint64_t count)
{
	return timeout_add_in(t, MSEC_TO_NSEC(count));
}

int
timeout_add_usec(struct timeout *t, uint64_t count)
{
	return timeout_add_in(t, count > UINT64_MAX / 1000 ? UINT64_MAX : count * 1000);
}

int
timeout_del(struct timeout *t)
{
	if (!timeout_pending(t)) {
		return 0;
	}
	circq_out(t);
	t->to_flags &= ~(TIMEOUT_ONQUEUE | TIMEOUT_TRIGGERED);
	return 1;
}

void
panic(const char *format, ...)
{
	wifiEnd(format);
}
