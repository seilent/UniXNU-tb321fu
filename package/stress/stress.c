// SPDX-License-Identifier: GPL-2.0-or-later
#include <Block.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <libproc.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/mach_vm.h>
#include <os/lock.h>
#include <poll.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>

#define CORES 8
#define SPAN_MOST 65536
#define WORDS 8
#define LINES_MOST (SPAN_MOST / 64)
#define READS 2048
#define QUEUES 4
#define BATCH 64
#define QOS_STEP 4
#define NEST 3
#define NEST_STEP 16
#define CROWD 320
#define MEMBER_BYTES 65536
#define MEMBER_ROUNDS 100
#define WRONG_WORD 3
#define SLICES 60
#define PAIR_SLICES 14
#define GUARD_SECONDS 15
#define QUIET_SECONDS 5
#define QUIET_TIMES 4

extern char **environ;

enum { LOCKS, SYNC, ITEMS, NESTED, KINDS };

struct tally {
	uint32_t kind, lost, unbound, qos, ids;
	uint64_t rounds[CORES];
	uint32_t wrong[CORES][CORES];
};

struct spot {
	volatile uint64_t *page;
	atomic_bool open, stop;
	bool copies;
	int writer, keeper;
	uint32_t late, lost;
	uint64_t rounds;
};

struct held {
	_Alignas(64) os_unfair_lock lock;
	_Alignas(64) volatile uint64_t first;
	_Alignas(64) volatile uint64_t second;
	_Alignas(64) volatile uint64_t third;
	volatile uint32_t inside, last;
};

struct item {
	uint64_t mark, turn;
	uint32_t from, core;
};

struct line {
	dispatch_queue_t queue;
	struct held held;
	uint64_t next[CORES];
	struct tally tally;
};

struct ends {
	unsigned crashed, hung, slow, failed;
	int last;
};

struct worker {
	int core;
	struct tally tally;
	uint64_t sent[QUEUES];
};

static const qos_class_t classes[] = {QOS_CLASS_UTILITY, QOS_CLASS_DEFAULT, QOS_CLASS_USER_INITIATED};
static struct spot spots[CORES / 2];
static struct line lines[QUEUES], nest;
static dispatch_queue_t nested[NEST];
static struct held shared[QUEUES];
static mach_timebase_info_data_t base;
static uint64_t slice_end;
static size_t span;
static int marks;
static bool leave_open;
static int cores;
static char self[PATH_MAX];
static atomic_uint unbound;

static uint64_t
ticks(double seconds)
{
	return (uint64_t)(seconds * 1e9 * base.denom / base.numer);
}

static void __attribute__((noreturn))
fail(const char *what, int error)
{
	printf("%s failed, %d\n", what, error);
	exit(2);
}

static int
here(void)
{
	size_t core = 0;
	return pthread_cpu_number_np(&core) == 0 && core < CORES ? (int)core : 0;
}

static void
settle(int core)
{
	if (sysctlbyname("kern.tb321fu_bind", NULL, NULL, &core, sizeof(core)) != 0 || here() != core) {
		atomic_fetch_add(&unbound, 1);
	}
}

static bool
named(void)
{
	const mach_port_t name = mach_thread_self();
	mach_port_deallocate(mach_task_self(), name);
	return pthread_mach_thread_np(pthread_self()) == name;
}

static void
faulted(int number, siginfo_t *info, void *context)
{
	(void)context;
	for (int i = 0; i < CORES / 2; i++) {
		struct spot *spot = &spots[i];
		if (spot->page && (uintptr_t)info->si_addr - (uintptr_t)spot->page < span) {
			while (!atomic_load(&spot->open)) {
			}
			return;
		}
	}
	signal(number, SIG_DFL);
}

static void *
writer(void *given)
{
	struct spot *spot = given;
	uint64_t wrote[LINES_MOST] = {0}, value = 0;
	settle(spot->writer);
	while (!atomic_load_explicit(&spot->stop, memory_order_relaxed)) {
		for (int i = 0; i < marks; i++) {
			volatile uint64_t *word = &spot->page[i * WORDS];
			spot->lost += *word != wrote[i];
			wrote[i] = ++value;
			*word = value;
		}
	}
	return NULL;
}

static volatile uint64_t *
shut(struct spot *spot)
{
	if (!spot->copies) {
		atomic_store(&spot->open, leave_open);
		if (!leave_open && mprotect((void *)(uintptr_t)spot->page, span, PROT_READ) != 0) {
			fail("mprotect", errno);
		}
		return spot->page;
	}
	mach_vm_address_t copy = 0;
	vm_prot_t now = 0, most = 0;
	const kern_return_t error = mach_vm_remap(mach_task_self(), &copy, span, 0, VM_FLAGS_ANYWHERE, mach_task_self(),
	    (mach_vm_address_t)spot->page, !leave_open, &now, &most, VM_INHERIT_NONE);
	if (error != KERN_SUCCESS) {
		fail("mach_vm_remap", error);
	}
	return (volatile uint64_t *)copy;
}

static void
reopen(struct spot *spot, volatile uint64_t *page)
{
	if (spot->copies) {
		const kern_return_t error = mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)page, span);
		if (error != KERN_SUCCESS) {
			fail("mach_vm_deallocate", error);
		}
		return;
	}
	if (mprotect((void *)(uintptr_t)page, span, PROT_READ | PROT_WRITE) != 0) {
		fail("mprotect", errno);
	}
	atomic_store(&spot->open, true);
}

static void *
keeper(void *given)
{
	struct spot *spot = given;
	uint64_t seen[LINES_MOST] = {0};
	settle(spot->keeper);
	for (;;) {
		uint32_t late = 0;
		while (spot->page[0] == seen[0] && mach_absolute_time() < slice_end) {
		}
		if (mach_absolute_time() >= slice_end) {
			break;
		}
		volatile uint64_t *page = shut(spot);
		for (int i = 0; i < marks; i++) {
			seen[i] = page[i * WORDS];
		}
		for (int look = 0; look < READS / marks; look++) {
			for (int i = 0; i < marks; i++) {
				const uint64_t word = page[i * WORDS];
				late += word != seen[i];
				seen[i] = word;
			}
		}
		reopen(spot, page);
		spot->late += late != 0;
		spot->rounds++;
	}
	atomic_store(&spot->stop, true);
	return NULL;
}

static void
begin(pthread_t *thread, void *(*body)(void *), void *given)
{
	const int error = pthread_create(thread, NULL, body, given);
	if (error) {
		fail("pthread_create", error);
	}
}

static void
pair_slice(int slice, bool copies, struct tally *tally)
{
	pthread_t threads[CORES];
	const int places = cores + cores % 2, turn = slice / 2 % (places - 1);
	int used = 0;
	for (int i = 0; i < places / 2; i++) {
		int one = i ? 1 + (turn + i - 1) % (places - 1) : 0, two = 1 + (turn + places - 2 - i) % (places - 1);
		if (one >= cores || two >= cores) {
			continue;
		}
		void *page = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
		if (page == MAP_FAILED) {
			fail("mmap", errno);
		}
		memset(page, 0, span);
		struct spot *spot = &spots[used++];
		*spot = (struct spot){.page = page, .open = true, .copies = copies, .writer = slice % 2 ? two : one,
			.keeper = slice % 2 ? one : two};
	}
	for (int i = 0; i < used; i++) {
		begin(&threads[2 * i], writer, &spots[i]);
		begin(&threads[2 * i + 1], keeper, &spots[i]);
	}
	for (int i = 0; i < 2 * used; i++) {
		pthread_join(threads[i], NULL);
	}
	for (int i = 0; i < used; i++) {
		struct spot *spot = &spots[i];
		tally->rounds[spot->writer] += spot->rounds;
		tally->wrong[spot->writer][spot->keeper] += spot->late;
		tally->lost += spot->lost;
		munmap((void *)(uintptr_t)spot->page, span);
		spot->page = NULL;
	}
}

static void
hold(struct held *held, struct tally *tally)
{
	const uint32_t core = (uint32_t)here(), last = held->last;
	const uint64_t count = held->first;
	if (held->inside || held->second != count || held->third != count) {
		tally->wrong[last][core]++;
	}
	held->inside = 1;
	held->first = held->second = held->third = count + 1;
	held->last = core;
	held->inside = 0;
	tally->rounds[core]++;
}

static void *
lock_worker(void *given)
{
	struct worker *worker = given;
	settle(worker->core);
	for (unsigned i = 0; mach_absolute_time() < slice_end; i++) {
		struct held *held = &shared[i % QUEUES];
		os_unfair_lock_lock(&held->lock);
		hold(held, &worker->tally);
		os_unfair_lock_unlock(&held->lock);
	}
	return NULL;
}

static void *
sync_worker(void *given)
{
	struct worker *worker = given;
	settle(worker->core);
	for (unsigned i = 0; mach_absolute_time() < slice_end; i++) {
		struct line *line = &lines[i % QUEUES];
		dispatch_sync(line->queue, ^{
			hold(&line->held, &line->tally);
		});
	}
	return NULL;
}

static void *
nested_worker(void *given)
{
	struct worker *worker = given;
	settle(worker->core);
	for (unsigned i = (unsigned)worker->core; mach_absolute_time() < slice_end; i++) {
		dispatch_block_t work = ^{
			hold(&nest.held, &nest.tally);
		};
		dispatch_sync(nested[i % NEST], work);
		if (i % NEST_STEP == 0) {
			worker->tally.qos += pthread_set_qos_class_self_np(classes[i / NEST_STEP / NEST % 3], 0) != 0;
			dispatch_async(nested[i / NEST_STEP % NEST], work);
		}
	}
	for (int i = 0; i < NEST; i++) {
		dispatch_sync(nested[i], ^{
		});
	}
	return NULL;
}

static void
take(struct line *line, struct item *item)
{
	const uint32_t core = (uint32_t)here(), from = item->from % CORES;
	if (item->mark != ((uintptr_t)item ^ item->turn) || item->turn != line->next[from]) {
		line->tally.wrong[item->core % CORES][core]++;
	}
	line->next[from]++;
	if (item->turn % BATCH == 0 && !named()) {
		line->tally.ids++;
	}
	item->mark = 0;
	free(item);
	hold(&line->held, &line->tally);
}

static void *
item_worker(void *given)
{
	struct worker *worker = given;
	settle(worker->core);
	for (unsigned i = 0; mach_absolute_time() < slice_end; i++) {
		const unsigned at = i % QUEUES;
		worker->tally.qos += pthread_set_qos_class_self_np(classes[i % 3], 0) != 0;
		worker->tally.ids += !named();
		struct line *line = &lines[at];
		for (int n = 0; n < BATCH; n++) {
			struct item *item = malloc(sizeof(*item));
			if (!item) {
				fail("malloc", errno);
			}
			*item = (struct item){.turn = worker->sent[at]++, .from = (uint32_t)worker->core,
				.core = (uint32_t)here()};
			item->mark = (uintptr_t)item ^ item->turn;
			dispatch_block_t work = ^{
				take(line, item);
			};
			if (n % QOS_STEP) {
				dispatch_async(line->queue, work);
				continue;
			}
			work = dispatch_block_create_with_qos_class(DISPATCH_BLOCK_ENFORCE_QOS_CLASS,
			    classes[n / QOS_STEP % 3], 0, work);
			if (!work) {
				fail("dispatch_block_create_with_qos_class", errno);
			}
			dispatch_async(line->queue, work);
			Block_release(work);
		}
		dispatch_sync(line->queue, ^{
			if (line->next[worker->core] != worker->sent[at]) {
				line->tally.lost++;
			}
		});
	}
	return NULL;
}

static void
add(struct tally *sum, const struct tally *part)
{
	sum->lost += part->lost;
	sum->qos += part->qos;
	sum->ids += part->ids;
	for (int i = 0; i < CORES; i++) {
		sum->rounds[i] += part->rounds[i];
		for (int n = 0; n < CORES; n++) {
			sum->wrong[i][n] += part->wrong[i][n];
		}
	}
}

static uint64_t
total(const struct tally *tally)
{
	uint64_t sum = 0;
	for (int i = 0; i < CORES; i++) {
		sum += tally->rounds[i];
	}
	return sum;
}

static void
queue_slice(uint32_t kind, struct tally *tally)
{
	static void *(*const bodies[KINDS])(void *) = {lock_worker, sync_worker, item_worker, nested_worker};
	static struct worker workers[CORES];
	pthread_t threads[CORES];
	memset(workers, 0, sizeof(workers));
	memset(shared, 0, sizeof(shared));
	*tally = (struct tally){.kind = kind};
	for (int i = 0; i < QUEUES; i++) {
		shared[i].lock = OS_UNFAIR_LOCK_INIT;
		memset(&lines[i].held, 0, sizeof(lines[i].held));
		memset(lines[i].next, 0, sizeof(lines[i].next));
		memset(&lines[i].tally, 0, sizeof(lines[i].tally));
	}
	memset(&nest.held, 0, sizeof(nest.held));
	memset(&nest.tally, 0, sizeof(nest.tally));
	for (int i = 0; i < cores; i++) {
		workers[i].core = i;
		begin(&threads[i], bodies[kind], &workers[i]);
	}
	for (int i = 0; i < cores; i++) {
		pthread_join(threads[i], NULL);
		add(tally, &workers[i].tally);
	}
	uint64_t counted = nest.held.first;
	add(tally, &nest.tally);
	for (int i = 0; i < QUEUES; i++) {
		add(tally, &lines[i].tally);
		counted += kind == LOCKS ? shared[i].first : lines[i].held.first;
	}
	tally->lost += counted != total(tally);
}

static int
queues(uint64_t end, uint32_t first)
{
	for (int i = 0; i < QUEUES; i++) {
		lines[i].queue = dispatch_queue_create("org.unixnu.tb321fu.stress", DISPATCH_QUEUE_SERIAL);
	}
	nested[0] = dispatch_queue_create("org.unixnu.tb321fu.stress.nested", DISPATCH_QUEUE_SERIAL);
	nested[1] = dispatch_queue_create("org.unixnu.tb321fu.stress.nested", DISPATCH_QUEUE_SERIAL);
	dispatch_set_target_queue(nested[1], nested[0]);
	nested[2] = dispatch_queue_create_with_target("org.unixnu.tb321fu.stress.nested", DISPATCH_QUEUE_SERIAL, nested[0]);
	for (uint32_t kind = first; mach_absolute_time() < end; kind = (kind + 1) % KINDS) {
		struct tally tally;
		slice_end = mach_absolute_time() + ticks(1);
		if (slice_end > end) {
			slice_end = end;
		}
		queue_slice(kind, &tally);
		tally.unbound = atomic_exchange(&unbound, 0);
		if (write(STDOUT_FILENO, &tally, sizeof(tally)) != (ssize_t)sizeof(tally)) {
			return 2;
		}
	}
	return 0;
}

static int
member(uint64_t end)
{
	const size_t count = MEMBER_BYTES / sizeof(uint64_t);
	volatile uint64_t *words = mmap(NULL, MEMBER_BYTES, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	const uint64_t seed = (uint64_t)getpid() << 32;
	if (words == MAP_FAILED) {
		return 2;
	}
	for (uint64_t round = 0; round < MEMBER_ROUNDS && mach_absolute_time() < end && getppid() != 1; round++) {
		for (size_t i = 0; i < count; i += WORDS) {
			if (words[i] != (round ? seed + i + round - 1 : 0)) {
				return WRONG_WORD;
			}
			words[i] = seed + i + round;
		}
		usleep(20000);
	}
	return 0;
}

static int
start(pid_t *pid, const char *mode, uint64_t end, unsigned first, int out)
{
	char when[24], which[12];
	char *const arguments[] = {self, (char *)(uintptr_t)mode, when, which, NULL};
	posix_spawn_file_actions_t files;
	posix_spawnattr_t attributes;
	snprintf(when, sizeof(when), "%llu", end);
	snprintf(which, sizeof(which), "%u", first);
	posix_spawn_file_actions_init(&files);
	posix_spawnattr_init(&attributes);
	posix_spawnattr_setflags(&attributes, POSIX_SPAWN_CLOEXEC_DEFAULT);
	if (out == STDOUT_FILENO) {
		posix_spawn_file_actions_addinherit_np(&files, out);
	} else if (out >= 0) {
		posix_spawn_file_actions_adddup2(&files, out, STDOUT_FILENO);
	}
	const int error = posix_spawn(pid, self, &files, &attributes, arguments, environ);
	posix_spawnattr_destroy(&attributes);
	posix_spawn_file_actions_destroy(&files);
	return error;
}

static int
crowd(uint64_t end)
{
	unsigned started = 0, refused = 0, wrong = 0, ended = 0, alive = 0, most = 0;
	int last = 0, status = 0;
	pid_t pid;
	for (;;) {
		const bool open = mach_absolute_time() < end;
		while (open && alive < CROWD) {
			if (start(&pid, "member", end, 0, -1) != 0) {
				refused++;
				break;
			}
			started++;
			alive++;
		}
		most = alive > most ? alive : most;
		if (!alive) {
			if (!open) {
				break;
			}
			usleep(10000);
			continue;
		}
		if (waitpid(-1, &status, 0) <= 0) {
			break;
		}
		alive--;
		if (WIFSIGNALED(status)) {
			ended++;
			last = WTERMSIG(status);
		} else if (WEXITSTATUS(status) == WRONG_WORD) {
			wrong++;
		} else if (WEXITSTATUS(status)) {
			refused++;
		}
	}
	printf("processes: %u started, %u at once, %u not started or set up, %u with a wrong word, "
	    "%u ended by a signal, last %d\n", started, most, refused, wrong, ended, last);
	return 0;
}

static void __attribute__((format(printf, 3, 4)))
put(char *row, size_t bytes, const char *form, ...)
{
	const size_t used = strlen(row);
	va_list list;
	va_start(list, form);
	vsnprintf(row + used, bytes - used, form, list);
	va_end(list);
}

static void
tell(const char *name, const struct tally *tally, const char *wrong, const char *lost)
{
	char row[380] = "";
	unsigned pairs = 0, count = 0;
	put(row, sizeof(row), "%s: rounds", name);
	for (int i = 0; i < cores; i++) {
		put(row, sizeof(row), " %llu", tally->rounds[i]);
	}
	for (int i = 0; i < CORES * CORES; i++) {
		count += tally->wrong[i / CORES][i % CORES];
	}
	put(row, sizeof(row), "; %s %u, %s %u", wrong, count, lost, tally->lost);
	for (int i = 0; i < CORES * CORES; i++) {
		if (tally->wrong[i / CORES][i % CORES] && ++pairs < 13) {
			put(row, sizeof(row), "%s %d>%d %u", pairs == 1 ? "; cores" : ",", i / CORES, i % CORES,
			    tally->wrong[i / CORES][i % CORES]);
		}
	}
	puts(row);
}

static uint64_t
worked(pid_t pid)
{
	struct rusage_info_v0 used = {0};
	proc_pid_rusage(pid, RUSAGE_INFO_V0, (rusage_info_t *)&used);
	return used.ri_user_time + used.ri_system_time;
}

static void
watch_queues(uint64_t end, struct tally sums[KINDS], struct ends *ends)
{
	while (mach_absolute_time() < end && ends->crashed + ends->hung + ends->failed < 50) {
		uint64_t before = 0;
		unsigned quiet = 0;
		int pipes[2], status = 0;
		bool stuck = false;
		pid_t pid;
		if (pipe(pipes) != 0) {
			fail("pipe", errno);
		}
		const int error = start(&pid, "queues", end, ends->crashed + ends->hung + ends->slow, pipes[1]);
		close(pipes[1]);
		if (error) {
			fail("posix_spawn", error);
		}
		for (;;) {
			struct pollfd ready = {.fd = pipes[0], .events = POLLIN};
			struct tally tally;
			if (poll(&ready, 1, QUIET_SECONDS * 1000) == 0) {
				const uint64_t now = worked(pid);
				const bool busy = now - before > ticks(0.005);
				before = now;
				if (busy && ++quiet < QUIET_TIMES && mach_absolute_time() < end + ticks(QUIET_SECONDS)) {
					continue;
				}
				ends->hung += !busy;
				ends->slow += busy;
				stuck = true;
				kill(pid, SIGKILL);
				break;
			}
			if (read(pipes[0], &tally, sizeof(tally)) != (ssize_t)sizeof(tally) || tally.kind >= KINDS) {
				break;
			}
			quiet = 0;
			atomic_fetch_add(&unbound, tally.unbound);
			add(&sums[tally.kind], &tally);
		}
		close(pipes[0]);
		waitpid(pid, &status, 0);
		if (WIFSIGNALED(status) && !stuck) {
			ends->crashed++;
			ends->last = WTERMSIG(status);
		} else if (WIFEXITED(status) && WEXITSTATUS(status)) {
			ends->failed++;
		}
	}
}

int
main(int count, char **given)
{
	uint32_t size = sizeof(self);
	int repeat = -1;
	size_t bytes = sizeof(repeat);
	mach_timebase_info(&base);
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (_NSGetExecutablePath(self, &size) != 0) {
		fail("_NSGetExecutablePath", (int)size);
	}
	if (count < 2) {
		fail("arguments", count);
	}
	cores = (int)sysconf(_SC_NPROCESSORS_ONLN);
	cores = cores > CORES ? CORES : cores;
	if (count > 2 && strcmp(given[1], "member") == 0) {
		return member(strtoull(given[2], NULL, 10));
	}
	if (count > 2 && strcmp(given[1], "queues") == 0) {
		return queues(strtoull(given[2], NULL, 10), (uint32_t)(count > 3 ? atoi(given[3]) : 0) % KINDS);
	}
	if (count > 2 && strcmp(given[1], "crowd") == 0) {
		return crowd(strtoull(given[2], NULL, 10));
	}
	const int seconds = atoi(given[1]);
	const int pages_each = count > 3 ? atoi(given[3]) : 1;
	if (seconds < 1 || seconds > 600) {
		fail("seconds", seconds);
	}
	if (cores < 2) {
		fail("cores", cores);
	}
	if (pages_each < 1 || pages_each > SPAN_MOST / getpagesize() || (pages_each & (pages_each - 1))) {
		fail("pages", pages_each);
	}
	span = (size_t)pages_each * (size_t)getpagesize();
	marks = (int)(span / 64);
	leave_open = count > 2 && strcmp(given[2], "open") == 0;
	alarm((unsigned)seconds + GUARD_SECONDS);
	struct sigaction action = {.sa_sigaction = faulted, .sa_flags = SA_SIGINFO};
	sigaction(SIGBUS, &action, NULL);
	sigaction(SIGSEGV, &action, NULL);
	const uint64_t began = mach_absolute_time(), end = began + ticks(seconds);
	struct tally pages = {0}, copies = {0}, sums[KINDS] = {{0}};
	struct ends ends = {0};
	pid_t pid;
	int error = start(&pid, "crowd", end, 0, STDOUT_FILENO);
	if (error) {
		fail("posix_spawn", error);
	}
	for (int i = 0; i < 2 * PAIR_SLICES; i++) {
		slice_end = began + ticks((double)seconds * (i + 1) / SLICES);
		pair_slice(i % PAIR_SLICES, i >= PAIR_SLICES, i < PAIR_SLICES ? &pages : &copies);
		if (i == PAIR_SLICES - 1) {
			tell("pages", &pages, "late writes", "lost");
		}
	}
	tell("copies", &copies, "late writes", "lost");
	watch_queues(end, sums, &ends);
	tell("locks", &sums[LOCKS], "wrong", "sums");
	tell("sync", &sums[SYNC], "wrong", "sums");
	tell("items", &sums[ITEMS], "wrong", "sums");
	tell("nested", &sums[NESTED], "wrong", "sums");
	waitpid(pid, NULL, 0);
	if (sysctlbyname("kern.tb321fu_repeat_tlbi", &repeat, &bytes, NULL, 0) != 0) {
		repeat = -1;
	}
	printf("done: page %d, tested %zu; queue program %u crashes, last signal %d, %u hangs, "
	    "%u stopped while busy, %u errors; ", getpagesize(), span, ends.crashed, ends.last, ends.hung, ends.slow,
	    ends.failed);
	printf("%u qos errors, %u wrong thread ids; second TLBI %d; threads off their core %u\n",
	    sums[ITEMS].qos + sums[NESTED].qos, sums[ITEMS].ids, repeat, atomic_load(&unbound));
	return 0;
}
