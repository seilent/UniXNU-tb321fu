// SPDX-License-Identifier: GPL-2.0-or-later
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif

#define WORKERS 8
#define KINDS 3
#define PARTS 6
#define TIMES 5
#define FILES 6000
#define FOLDER 100
#define FILE_LEAST 1024
#define FILE_WORDS 7168
#define FILE_MOST ((FILE_LEAST + FILE_WORDS) * sizeof(uint64_t))
#define CHUNK_NODES (1U << 18)
#define RADIX 65536
#define ROUNDS 256
#define LEAST_BYTES (512U << 10)
#define MORE_PAGES 896
#define BLOCK_WORDS 8192
#define SLOTS 512
#define LINK_EACH 96
#define LINK_BYTES (500ULL << 20)
#define TINY_EACH 4
#define TINY_FILES 3
#define UNIT_SECONDS 400
#define TOLD 6
#define CORES 8
#define LONE_CORE 4
#define LONE_UNITS 3
#define WALK_BYTES (64ULL << 20)
#define LINE_WORDS 8
#define ADDS 1024
#define TEXT_OF(number) #number
#define TEXT(number) TEXT_OF(number)

extern char **environ;

enum { FINE, BAD_FILE = 3, BAD_MEMORY, BAD_OBJECT, BAD_READBACK, NO_CALL, NOT_THERE };
enum { UNITS, RIGHT, WRONG, DAMAGED, FAILED, KILLED, TINY, TINY_BAD, LINKS, LINKS_BAD, MINOR, MAJOR, COUNTS };
enum { AS_GIVEN = -1, OFF, ON };

struct node {
	uint64_t key, value;
	uint32_t next, rank;
	uint64_t same[5];
};

struct kind {
	unsigned chunks, headers, distinct, linked;
	bool synced;
};

struct part {
	unsigned kind, workers;
	bool bound;
	int bypass;
	unsigned time, share;
	const char *name, *says;
};

static const struct kind kinds[KINDS] = {{19, 300, 32, LINK_EACH, false}, {102, 300, 12, LINK_EACH, false},
	{2, 60, 64, 5 * LINK_EACH, true}};
static const struct part parts[PARTS] = {{0, WORKERS, false, AS_GIVEN, 0, 1, "1", "on all cores"},
	{0, WORKERS - 1, true, OFF, 1, 2, "2a", "each kept on one of cores 0 to 6"},
	{0, WORKERS - 1, true, ON, 1, 2, "2b", "each kept on one of cores 0 to 6"},
	{0, WORKERS - 1, true, ON, 2, 1, "2c", "each kept on one of cores 0 to 6"},
	{1, WORKERS, false, AS_GIVEN, 3, 1, "3", "on all cores"},
	{2, WORKERS, false, AS_GIVEN, 4, 1, "4", "on all cores"}};
static uint64_t wanted[KINDS][64];
static const char *place, *self;
static atomic_ullong counts[COUNTS], largest, sequence;
static atomic_ullong ended[CORES + 1], user_time[CORES + 1], system_time[CORES + 1];
static atomic_int bypass = AS_GIVEN;
static atomic_int told;
static atomic_bool taken[SLOTS], over;
static double began;

static uint64_t
mixed(uint64_t sum, uint64_t word)
{
	sum = (sum ^ word) * 0x9e3779b97f4a7c15ULL;
	return sum ^ sum >> 29;
}

static uint64_t
drawn(uint64_t seed, uint64_t index)
{
	uint64_t word = seed + index * 0x9e3779b97f4a7c15ULL;
	word = (word ^ word >> 30) * 0xbf58476d1ce4e5b9ULL;
	word = (word ^ word >> 27) * 0x94d049bb133111ebULL;
	return word ^ word >> 31;
}

static int
bypassing(void)
{
#ifdef __aarch64__
	uint64_t state = 0;
#ifdef __APPLE__
	int there = 0;
	size_t bytes = sizeof(there);
	if (sysctlbyname("hw.optional.arm.FEAT_SSBS", &there, &bytes, NULL, 0) != 0 || !there) {
		return AS_GIVEN;
	}
#endif
	__asm__ volatile("mrs %0, S3_3_C4_C2_6" : "=r"(state));
	return state >> 12 & 1 ? ON : OFF;
#else
	return AS_GIVEN;
#endif
}

static bool
bypass_set(int wish)
{
	if (wish == AS_GIVEN) {
		return true;
	}
	if ((wish != OFF && wish != ON) || bypassing() == AS_GIVEN) {
		return false;
	}
#ifdef __aarch64__
	__asm__ volatile("msr S3_3_C4_C2_6, %0\n\tdsb nsh\n\tisb" :: "r"((uint64_t)wish << 12) : "memory");
#endif
	return bypassing() == wish;
}

static double
seconds(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

static void __attribute__((noreturn))
stop(int code, const char *what, unsigned long long where)
{
	fprintf(stderr, "%s %llu, error %d\n", what, where, errno);
	exit(code);
}

static void
header_path(char path[256], unsigned file)
{
	snprintf(path, 256, "%s/tree/%02u/%04u.h", place, file / FOLDER, file);
}

static size_t
header_words(unsigned file)
{
	return FILE_LEAST + drawn(0x7472656531ULL, file) % FILE_WORDS;
}

static uint64_t
header_sum(const uint64_t *words, size_t count)
{
	uint64_t sum = count;
	for (size_t i = 1; i < count; i++) {
		sum = mixed(sum, words[i]);
	}
	return sum;
}

static bool
all_written(int file, const void *bytes, size_t left)
{
	const char *at = bytes;
	while (left) {
		const ssize_t wrote = write(file, at, left);
		if (wrote <= 0) {
			return false;
		}
		at += wrote;
		left -= (size_t)wrote;
	}
	return true;
}

static bool
all_read(int file, void *bytes, size_t left)
{
	char *at = bytes;
	while (left) {
		const ssize_t got = read(file, at, left);
		if (got <= 0) {
			return false;
		}
		at += got;
		left -= (size_t)got;
	}
	return true;
}

static bool
flushed(int file)
{
#ifdef __APPLE__
	return fcntl(file, F_FULLFSYNC) == 0;
#else
	return fsync(file) == 0;
#endif
}

static bool
uncached(int file, size_t bytes)
{
#ifdef __APPLE__
	void *const pages = mmap(NULL, bytes, PROT_READ, MAP_SHARED, file, 0);
	return pages != MAP_FAILED && msync(pages, bytes, MS_SYNC | MS_INVALIDATE) == 0 && munmap(pages, bytes) == 0 &&
	    fcntl(file, F_NOCACHE, 1) == 0;
#else
	return posix_fadvise(file, 0, (off_t)bytes, POSIX_FADV_DONTNEED) == 0;
#endif
}

static void
tree_write(void)
{
	static uint64_t words[FILE_LEAST + FILE_WORDS];
	char path[256];
	snprintf(path, sizeof(path), "%s/tree", place);
	mkdir(path, 0755);
	for (unsigned file = 0; file < FILES; file++) {
		if (file % FOLDER == 0) {
			snprintf(path, sizeof(path), "%s/tree/%02u", place, file / FOLDER);
			mkdir(path, 0755);
		}
		const size_t count = header_words(file);
		for (size_t i = 0; i < count; i++) {
			words[i] = i & 8 ? 0x2020202020202020ULL + (i & 7) : drawn(file, i);
		}
		words[0] = header_sum(words, count);
		header_path(path, file);
		const int out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (out < 0 || !all_written(out, words, count * sizeof(*words)) || close(out) != 0) {
			stop(NO_CALL, "header not written", file);
		}
	}
}

static uint64_t
header_read(unsigned file)
{
	char path[256];
	struct stat about;
	header_path(path, file);
	const int in = open(path, O_RDONLY);
	const size_t bytes = header_words(file) * sizeof(uint64_t);
	if (in < 0 || fstat(in, &about) != 0 || (size_t)about.st_size != bytes) {
		stop(BAD_FILE, "header", file);
	}
	const uint64_t *words = mmap(NULL, bytes, PROT_READ, MAP_PRIVATE, in, 0);
	close(in);
	if (words == MAP_FAILED) {
		stop(NO_CALL, "header not mapped", file);
	}
	const uint64_t sum = header_sum(words, bytes / sizeof(*words));
	if (sum != words[0]) {
		stop(BAD_FILE, "header", file);
	}
	munmap((void *)(uintptr_t)words, bytes);
	return sum;
}

static inline __attribute__((always_inline)) void
sorted_pass(const struct node *nodes, const uint32_t *order, uint32_t *spare, uint32_t *starts, unsigned shift)
{
	memset(starts, 0, (RADIX + 1) * sizeof(*starts));
	for (uint32_t i = 0; i < CHUNK_NODES; i++) {
		starts[(nodes[order[i]].key >> shift & (RADIX - 1)) + 1]++;
	}
	for (uint32_t i = 0; i < RADIX; i++) {
		starts[i + 1] += starts[i];
	}
	for (uint32_t i = 0; i < CHUNK_NODES; i++) {
		spare[starts[nodes[order[i]].key >> shift & (RADIX - 1)]++] = order[i];
	}
}

static uint64_t
chunk_work(struct node *nodes, uint32_t *order, uint32_t *spare, uint64_t seed)
{
	static uint32_t starts[RADIX + 1];
	for (uint32_t i = 0; i < CHUNK_NODES; i++) {
		nodes[i] = (struct node){.key = drawn(seed, 2ULL * i), .value = drawn(seed, 2ULL * i + 1),
			.same = {seed, seed, seed, seed, seed}};
		order[i] = i;
	}
	for (unsigned shift = 0; shift < 32; shift += 16) {
		sorted_pass(nodes, order, spare, starts, shift);
		uint32_t *const last = order;
		order = spare;
		spare = last;
	}
	for (uint32_t i = 0; i < CHUNK_NODES; i++) {
		nodes[order[i]].next = order[(i + 1) % CHUNK_NODES];
		nodes[order[i]].rank = i;
	}
	uint64_t sum = seed;
	for (uint32_t i = 0, at = order[0]; i < CHUNK_NODES; i++) {
		sum = mixed(sum, nodes[at].key + nodes[at].rank);
		nodes[at].value ^= sum;
		at = nodes[at].next;
	}
	for (uint32_t i = 0; i < CHUNK_NODES; i++) {
		uint64_t value = nodes[i].value;
		for (unsigned round = 0; round < ROUNDS; round++) {
			value = mixed(value, round);
		}
		nodes[i].value = value;
	}
	return sum;
}

static uint64_t
unit_sum(unsigned which, unsigned id)
{
	const struct kind *const kind = &kinds[which];
	const uint64_t seed = drawn(0x756e6974ULL + which, id);
	const size_t each = CHUNK_NODES * sizeof(struct node), bytes = kind->chunks * each;
	uint64_t sum = seed;
	for (unsigned i = 0; i < kind->headers; i++) {
		sum = mixed(sum, header_read((unsigned)(drawn(seed, i) % FILES)));
	}
	struct node *const nodes = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	uint32_t *const order = malloc(2 * CHUNK_NODES * sizeof(uint32_t));
	if (nodes == MAP_FAILED || !order) {
		stop(NO_CALL, "no memory for chunks", kind->chunks);
	}
	for (unsigned chunk = 0; chunk < kind->chunks; chunk++) {
		struct node *const at = &nodes[(size_t)chunk * CHUNK_NODES];
		sum = mixed(sum, chunk_work(at, order, order + CHUNK_NODES, drawn(sum, chunk)));
	}
	for (unsigned chunk = 0; chunk < kind->chunks; chunk++) {
		const struct node *const from = &nodes[(size_t)chunk * CHUNK_NODES];
		const uint64_t same = from->same[0];
		for (uint32_t i = 0; i < CHUNK_NODES; i++) {
			for (unsigned k = 0; k < 5; k++) {
				if (from[i].same[k] != same) {
					stop(BAD_MEMORY, "word changed in chunk", chunk);
				}
			}
			sum = mixed(sum, from[i].key + from[i].value + from[i].next + from[i].rank);
		}
	}
	munmap(nodes, bytes);
	free(order);
	return sum;
}

static size_t
object_words(uint64_t sum)
{
	return (LEAST_BYTES + drawn(sum, 1) % MORE_PAGES * 4096) / sizeof(uint64_t);
}

static void
object_block(uint64_t *block, uint64_t sum, size_t from, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		block[i] = from + i ? drawn(sum, from + i) : sum;
	}
}

static void
unit(unsigned which, unsigned id, const char *path)
{
	static uint64_t block[BLOCK_WORDS];
	char early[300];
	const uint64_t sum = unit_sum(which, id);
	const size_t count = object_words(sum);
	snprintf(early, sizeof(early), "%s.part", path);
	const int out = open(early, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (out < 0) {
		stop(NO_CALL, "object not opened", id);
	}
	for (size_t at = 0; at < count; at += BLOCK_WORDS) {
		const size_t most = count - at < BLOCK_WORDS ? count - at : BLOCK_WORDS;
		object_block(block, sum, at, most);
		if (!all_written(out, block, most * sizeof(*block))) {
			stop(NO_CALL, "object not written", id);
		}
	}
	if ((kinds[which].synced && fsync(out) != 0) || close(out) != 0 || rename(early, path) != 0) {
		stop(NO_CALL, "object not kept", id);
	}
}

static uint64_t
words_sum(uint64_t sum, const uint64_t *words, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		sum = mixed(sum, words[i]);
	}
	return sum;
}

static int
object_check(const char *path, uint64_t *found, int copy, uint64_t *copied)
{
	uint64_t block[BLOCK_WORDS], right[BLOCK_WORDS];
	struct stat about;
	const int in = open(path, O_RDONLY);
	if (in < 0) {
		return errno == ENOENT ? NOT_THERE : NO_CALL;
	}
	int code = fstat(in, &about) == 0 && about.st_size >= LEAST_BYTES ? FINE : BAD_OBJECT;
	*found = 0;
	for (size_t at = 0, count = 1; code == FINE && at < count; at += BLOCK_WORDS) {
		const size_t left = at ? count - at : LEAST_BYTES / sizeof(*block);
		const size_t most = left < BLOCK_WORDS ? left : BLOCK_WORDS;
		if (!all_read(in, block, most * sizeof(*block))) {
			code = BAD_OBJECT;
			break;
		}
		if (!at) {
			*found = block[0];
			count = object_words(*found);
			code = (size_t)about.st_size == count * sizeof(*block) ? FINE : BAD_OBJECT;
		}
		object_block(right, *found, at, most);
		if (memcmp(block, right, most * sizeof(*block)) != 0) {
			code = BAD_OBJECT;
		}
		if (code == FINE && copied) {
			*copied = words_sum(*copied, block, most);
			code = all_written(copy, block, most * sizeof(*block)) ? FINE : NO_CALL;
		}
	}
	close(in);
	return code;
}

static uint64_t
file_sum(int file, uint64_t bytes)
{
	static uint64_t block[BLOCK_WORDS];
	uint64_t sum = 0;
	if (lseek(file, 0, SEEK_SET) != 0) {
		stop(NO_CALL, "link not read again of", bytes);
	}
	for (uint64_t at = 0; at < bytes; at += sizeof(block)) {
		const size_t most = bytes - at < sizeof(block) ? (size_t)(bytes - at) : sizeof(block);
		if (!all_read(file, block, most)) {
			stop(BAD_READBACK, "link not read at", at);
		}
		sum = words_sum(sum, block, most / sizeof(*block));
	}
	return sum;
}

static void
link_objects(unsigned long long last)
{
	char path[256], out_path[256];
	uint64_t found = 0, written = 0;
	snprintf(out_path, sizeof(out_path), "%s/link-%llu", place, last);
	const int out = open(out_path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (out < 0) {
		stop(NO_CALL, "link not opened", last);
	}
	off_t size = 0;
	for (unsigned i = 0; (uint64_t)size < LINK_BYTES; i++) {
		snprintf(path, sizeof(path), "%s/object/%llu", place, (last - i % LINK_EACH) % SLOTS);
		const int code = object_check(path, &found, out, &written);
		if (code != FINE && code != NOT_THERE) {
			stop(code, "object", last - i % LINK_EACH);
		}
		if ((size = lseek(out, 0, SEEK_CUR)) < 0 || (!size && i > LINK_EACH)) {
			stop(NO_CALL, "link not grown", last);
		}
	}
	const uint64_t before = file_sum(out, (uint64_t)size);
	if (!flushed(out) || !uncached(out, (size_t)size)) {
		stop(NO_CALL, "link not flushed", last);
	}
	const uint64_t after = file_sum(out, (uint64_t)size);
	close(out);
	unlink(out_path);
	if (before != written || after != written) {
		stop(BAD_READBACK, "link reads back wrong", last);
	}
}

static void
tiny(unsigned long long number)
{
	char path[256];
	uint64_t sum = number, back = 0;
	for (unsigned i = 0; i < TINY_FILES; i++) {
		sum = mixed(sum, header_read((unsigned)(drawn(number, i) % FILES)));
	}
	snprintf(path, sizeof(path), "%s/tiny-%llu", place, number);
	const int file = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (file < 0 || !all_written(file, &sum, sizeof(sum)) || lseek(file, 0, SEEK_SET) != 0 ||
	    !all_read(file, &back, sizeof(back)) || close(file) != 0 || unlink(path) != 0) {
		stop(NO_CALL, "small file", number);
	}
	if (back != sum) {
		stop(BAD_READBACK, "small file", number);
	}
}

static bool
settled(int core)
{
#ifdef __APPLE__
	size_t here = 0;
	return sysctlbyname("kern.tb321fu_bind", NULL, NULL, &core, sizeof(core)) == 0 &&
	    pthread_cpu_number_np(&here) == 0 && here == (size_t)core;
#else
	cpu_set_t cores;
	CPU_ZERO(&cores);
	CPU_SET((size_t)core, &cores);
	return sched_setaffinity(0, sizeof(cores), &cores) == 0 && sched_getcpu() == core;
#endif
}

static int
ran(const char *mode, unsigned long long first, unsigned long long second, int core, const char *last, bool *signaled)
{
	char one[24], two[24], three[24], four[24];
	char *const arguments[] = {(char *)(uintptr_t)self, (char *)(uintptr_t)mode, (char *)(uintptr_t)place, one, two,
		three, four, (char *)(uintptr_t)last, NULL};
	struct rusage used = {0};
	pid_t pid = 0;
	int status = 0;
	snprintf(one, sizeof(one), "%llu", first);
	snprintf(two, sizeof(two), "%llu", second);
	snprintf(three, sizeof(three), "%d", core);
	snprintf(four, sizeof(four), "%d", atomic_load(&bypass));
	*signaled = false;
	if (posix_spawn(&pid, self, NULL, NULL, arguments, environ) != 0) {
		return NO_CALL;
	}
	while (wait4(pid, &status, 0, &used) < 0) {
		if (errno != EINTR) {
			return NO_CALL;
		}
	}
	atomic_fetch_add(&counts[MINOR], (unsigned long long)used.ru_minflt);
	atomic_fetch_add(&counts[MAJOR], (unsigned long long)used.ru_majflt);
	if (strcmp(mode, "unit") == 0) {
		const unsigned at = core < 0 ? CORES : (unsigned)core;
		atomic_fetch_add(&ended[at], 1);
		atomic_fetch_add(&user_time[at], (unsigned long long)(used.ru_utime.tv_sec * 1000000LL + used.ru_utime.tv_usec));
		atomic_fetch_add(&system_time[at],
		    (unsigned long long)(used.ru_stime.tv_sec * 1000000LL + used.ru_stime.tv_usec));
	}
#ifdef __APPLE__
	const unsigned long long most = (unsigned long long)used.ru_maxrss >> 20;
#else
	const unsigned long long most = (unsigned long long)used.ru_maxrss >> 10;
#endif
	unsigned long long before = atomic_load(&largest);
	while (most > before && !atomic_compare_exchange_weak(&largest, &before, most)) {
	}
	*signaled = WIFSIGNALED(status);
	return *signaled ? WTERMSIG(status) : WEXITSTATUS(status);
}

static void
tell(const char *what, unsigned long long number, bool signaled, int code)
{
	if (atomic_fetch_add(&told, 1) < TOLD) {
		printf("at %.0f s: %s %llu ended with %s %d\n", seconds() - began, what, number,
		    signaled ? "signal" : "code", code);
	}
}

static void
linked(unsigned long long number, int core)
{
	char path[256];
	bool signaled = false;
	const int code = ran("link", number, 0, core, NULL, &signaled);
	atomic_fetch_add(&counts[LINKS], 1);
	if (code != FINE) {
		tell("link", number, signaled, code);
		snprintf(path, sizeof(path), "%s/link-%llu", place, number);
		unlink(path);
		atomic_fetch_add(&counts[LINKS_BAD], 1);
	}
}

static void
unit_checked(unsigned now, unsigned long long number, int core)
{
	const unsigned id = (unsigned)(number % kinds[now].distinct);
	char path[256];
	bool signaled = false;
	uint64_t found = 0;
	while (atomic_exchange(&taken[number % SLOTS], true)) {
		usleep(1000);
	}
	snprintf(path, sizeof(path), "%s/object/%llu", place, number % SLOTS);
	int code = ran("unit", now, id, core, path, &signaled);
	if (code != FINE) {
		tell("unit", number, signaled, code);
		atomic_fetch_add(&counts[signaled ? KILLED : FAILED], 1);
		unlink(path);
	} else {
		code = object_check(path, &found, -1, NULL);
		const int count = code != FINE ? DAMAGED : found != wanted[now][id] ? WRONG : RIGHT;
		atomic_fetch_add(&counts[count], 1);
		if (count != RIGHT) {
			tell(count == WRONG ? "wrong sum of unit" : "damaged object of unit", number, false, code);
		}
	}
	atomic_fetch_add(&counts[UNITS], 1);
	atomic_store(&taken[number % SLOTS], false);
}

struct seat {
	unsigned part;
	int core;
};

static void *
worker(void *given)
{
	const struct seat *const seat = given;
	const unsigned now = parts[seat->part].kind;
	const int core = seat->core;
	bool signaled = false;
	if (core >= 0 && !settled(core)) {
		printf("at %.0f s: worker not kept on core %d\n", seconds() - began, core);
		atomic_fetch_add(&counts[FAILED], 1);
		return NULL;
	}
	while (!atomic_load(&over)) {
		const unsigned long long number = atomic_fetch_add(&sequence, 1);
		unit_checked(now, number, core);
		for (unsigned i = 0; i < TINY_EACH; i++) {
			const int code = ran("tiny", number * TINY_EACH + i, 0, core, NULL, &signaled);
			atomic_fetch_add(&counts[TINY], 1);
			if (code != FINE) {
				tell("small process", number * TINY_EACH + i, signaled, code);
				atomic_fetch_add(&counts[TINY_BAD], 1);
			}
		}
		if (number % kinds[now].linked == kinds[now].linked - 1) {
			linked(number, core);
		}
	}
	return NULL;
}

static void
memory_words(char *words, size_t most)
{
	words[0] = 0;
#ifdef __APPLE__
	vm_statistics64_data_t now = {0};
	mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
	struct xsw_usage swap = {0};
	size_t bytes = sizeof(swap);
	host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&now, &count);
	sysctlbyname("vm.swapusage", &swap, &bytes, NULL, 0);
	const unsigned long long pages = (1ULL << 20) / vm_kernel_page_size;
	snprintf(words, most, "; free %llu files %llu wired %llu compressor %llu for %llu swapped in %llu out %llu, "
	    "swap %llu of %llu MiB", now.free_count / pages, now.external_page_count / pages, now.wire_count / pages,
	    now.compressor_page_count / pages, now.total_uncompressed_pages_in_compressor / pages, now.swapins / pages,
	    now.swapouts / pages, (unsigned long long)swap.xsu_used >> 20, (unsigned long long)swap.xsu_total >> 20);
#else
	(void)most;
#endif
}

static void
count_line(const char *when, unsigned long long units, double over)
{
	unsigned long long now[COUNTS];
	char memory[200], errors[120] = "";
	for (unsigned i = 0; i < COUNTS; i++) {
		now[i] = atomic_load(&counts[i]);
	}
	if (now[WRONG] + now[DAMAGED] + now[FAILED] + now[KILLED] + now[TINY_BAD] + now[LINKS_BAD]) {
		snprintf(errors, sizeof(errors), " (wrong %llu damaged %llu failed %llu signal %llu small %llu link %llu)",
		    now[WRONG], now[DAMAGED], now[FAILED], now[KILLED], now[TINY_BAD], now[LINKS_BAD]);
	}
	memory_words(memory, sizeof(memory));
	printf("%s: right %llu of %llu%s, %.0f a minute, small %llu, links %llu, faults %lluk, from disk %lluk, most %llu "
	    "MiB%s\n", when, now[RIGHT], now[UNITS], errors, over > 0 ? (double)(now[UNITS] - units) * 60 / over : 0,
	    now[TINY], now[LINKS], now[MINOR] / 1000, now[MAJOR] / 1000, atomic_exchange(&largest, 0), memory);
}

static void
part_line(const struct part *part, double from, unsigned long long units)
{
	const double now = seconds();
	const unsigned long long right = atomic_load(&counts[UNITS]) - units;
	char times[300] = "", core[16];
	for (unsigned i = 0; i <= CORES; i++) {
		const double count = (double)atomic_load(&ended[i]);
		const size_t used = strlen(times);
		if (count > 0) {
			snprintf(core, sizeof(core), "core %u", i);
			snprintf(times + used, sizeof(times) - used, ", %s %.2f+%.2f", i < CORES ? core : "any core",
			    (double)atomic_load(&user_time[i]) / 1e6 / count, (double)atomic_load(&system_time[i]) / 1e6 / count);
		}
	}
	printf("%.0f s, part %s ends: %.1f a minute in %.0f s; user+system s a unit%s\n", now - began, part->name,
	    (double)right * 60 / (now - from), now - from, times);
}

struct probe {
	int core;
	bool kept;
	const uint64_t *walk;
	const struct node *nodes;
	const uint32_t *order;
	uint32_t *spare, *starts;
	uint64_t *own;
	double mhz, walk_ns, pass_ns[2], read_bytes, read_time;
	uint64_t sum;
};

static uint64_t
added(uint64_t from, uint64_t step)
{
#ifdef __aarch64__
	__asm__ volatile(".rept " TEXT(ADDS) "\n\tadd %0, %0, %1\n\t.endr" : "+r"(from) : "r"(step));
#elif defined(__x86_64__)
	__asm__ volatile(".rept " TEXT(ADDS) "\n\tadd %1, %0\n\t.endr" : "+r"(from) : "r"(step) : "cc");
#else
#error "no chain of additions for this machine"
#endif
	return from;
}

static void *
probe_core(void *given)
{
	struct probe *const probe = given;
	probe->kept = settled(probe->core);
	if (!probe->kept) {
		return NULL;
	}
	unsigned long long steps = 0;
	double from = seconds(), now = from;
	for (; now - from < 1; now = seconds()) {
		for (unsigned i = 0; i < 4096; i++, steps += ADDS) {
			probe->sum = added(probe->sum, 3);
		}
	}
	probe->mhz = (double)steps / (now - from) / 1e6;
	uint64_t at = 0;
	for (steps = 0, from = now = seconds(); now - from < 1; now = seconds()) {
		for (unsigned i = 0; i < 65536; i++, steps++) {
			at = probe->walk[at];
		}
	}
	probe->walk_ns = (now - from) * 1e9 / (double)steps;
	probe->sum += at;
	for (int state = OFF; state <= ON; state++) {
		if (!bypass_set(state) && (state == ON || bypassing() != AS_GIVEN)) {
			continue;
		}
		for (steps = 0, from = now = seconds(); now - from < 0.5; now = seconds()) {
			sorted_pass(probe->nodes, probe->order, probe->spare, probe->starts, 0);
			steps += 2 * CHUNK_NODES;
			probe->sum += probe->spare[CHUNK_NODES / 2];
		}
		probe->pass_ns[state] = (now - from) * 1e9 / (double)steps;
	}
	return NULL;
}

static atomic_int reading;

static void *
probe_read(void *given)
{
	struct probe *const probe = given;
	uint64_t *const own = probe->own, sum = 0;
	const bool kept = settled(probe->core);
	if (kept) {
		memset(own, 1, WALK_BYTES);
	}
	atomic_fetch_sub(&reading, 1);
	while (atomic_load(&reading) > 0) {
	}
	const double from = seconds();
	double now = from;
	for (; kept && now - from < 1; now = seconds(), probe->read_bytes += (double)WALK_BYTES) {
		for (size_t i = 0; i < WALK_BYTES / sizeof(uint64_t); i += 4) {
			sum += own[i] + own[i + 1] + own[i + 2] + own[i + 3];
		}
	}
	probe->read_time = now - from;
	probe->sum += sum;
	return NULL;
}

static bool
probes(void)
{
	static struct probe cores[CORES];
	static uint32_t starts[RADIX + 1];
	const size_t lines = WALK_BYTES / (LINE_WORDS * sizeof(uint64_t)), chunk = CHUNK_NODES * sizeof(struct node);
	const size_t bytes = (CORES + 1) * WALK_BYTES + chunk + 2 * CHUNK_NODES * sizeof(uint32_t);
	uint64_t *const memory = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	if (memory == MAP_FAILED) {
		stop(NO_CALL, "no memory for the core tests", bytes);
	}
	struct node *const nodes = (struct node *)(void *)(memory + (CORES + 1) * (WALK_BYTES / sizeof(uint64_t)));
	uint32_t *const order = (uint32_t *)(void *)(nodes + CHUNK_NODES);
	for (size_t i = 0; i < lines; i++) {
		memory[i * LINE_WORDS] = i * LINE_WORDS;
	}
	for (size_t i = lines - 1; i; i--) {
		const size_t other = drawn(0x77616c6bULL, i) % i;
		const uint64_t last = memory[i * LINE_WORDS];
		memory[i * LINE_WORDS] = memory[other * LINE_WORDS];
		memory[other * LINE_WORDS] = last;
	}
	for (uint32_t i = 0; i < CHUNK_NODES; i++) {
		nodes[i].key = drawn(0x736f7274ULL, i);
		order[i] = i;
	}
	for (uint32_t i = CHUNK_NODES - 1; i; i--) {
		const uint32_t other = (uint32_t)(drawn(0x6d6978ULL, i) % (i + 1)), last = order[i];
		order[i] = order[other];
		order[other] = last;
	}
	char rows[4][200] = {"", "", "", ""};
	double all = 0;
	for (int core = 0; core < CORES; core++) {
		struct probe *const probe = &cores[core];
		pthread_t thread;
		*probe = (struct probe){.core = core, .walk = memory, .nodes = nodes, .order = order,
			.spare = order + CHUNK_NODES, .starts = starts,
			.own = memory + (size_t)(core + 1) * (WALK_BYTES / sizeof(uint64_t))};
		if (pthread_create(&thread, NULL, probe_core, probe) != 0) {
			stop(NO_CALL, "no thread for core", (unsigned long long)core);
		}
		pthread_join(thread, NULL);
		const double shown[4] = {probe->mhz, probe->walk_ns, probe->pass_ns[OFF], probe->pass_ns[ON]};
		for (unsigned row = 0; row < 4; row++) {
			const size_t used = strlen(rows[row]);
			snprintf(rows[row] + used, sizeof(rows[row]) - used, row ? " %.1f" : " %.0f", shown[row]);
		}
	}
	pthread_t threads[CORES];
	atomic_store(&reading, CORES);
	for (int core = 0; core < CORES; core++) {
		if (pthread_create(&threads[core], NULL, probe_read, &cores[core]) != 0) {
			stop(NO_CALL, "no thread for core", (unsigned long long)core);
		}
	}
	for (int core = 0; core < CORES; core++) {
		pthread_join(threads[core], NULL);
		all += cores[core].read_time > 0 ? cores[core].read_bytes / cores[core].read_time / 1e9 : 0;
	}
	const int given = bypassing();
	printf("0 s, cores 0 to 7: MHz%s; far line ns%s; all at once %.1f GB/s\n", rows[0], rows[1], all);
	if (given == AS_GIVEN) {
		printf("0 s, cores 0 to 7: sort ns a step%s; no store bypass to set\n", rows[2]);
	} else {
		printf("0 s, cores 0 to 7: sort ns a step, store bypass off%s; on%s; as given %s\n", rows[2], rows[3],
		    given == ON ? "on" : "off");
	}
	munmap(memory, bytes);
	return cores[LONE_CORE].kept;
}

static void
alone(void)
{
	const int wish = bypassing() == AS_GIVEN ? AS_GIVEN : ON;
	const unsigned long long before = atomic_load(&counts[MINOR]);
	char times[120] = "";
	atomic_store(&bypass, wish);
	for (unsigned i = 0; i < LONE_UNITS; i++) {
		const unsigned long long user = atomic_load(&user_time[LONE_CORE]), system = atomic_load(&system_time[LONE_CORE]);
		const size_t used = strlen(times);
		unit_checked(0, atomic_fetch_add(&sequence, 1), LONE_CORE);
		snprintf(times + used, sizeof(times) - used, ", %.2f+%.2f",
		    (double)(atomic_load(&user_time[LONE_CORE]) - user) / 1e6,
		    (double)(atomic_load(&system_time[LONE_CORE]) - system) / 1e6);
	}
	printf("0 s, %d units one after another, alone on core %d%s; user+system s%s; faults %lluk\n", LONE_UNITS, LONE_CORE,
	    wish == ON ? ", store bypass on" : "", times, (atomic_load(&counts[MINOR]) - before) / 1000);
}

static void
emptied(const char *name)
{
	char path[600];
	snprintf(path, sizeof(path), "%s/%s", place, name);
	DIR *const folder = opendir(path);
	for (struct dirent *entry; folder && (entry = readdir(folder));) {
		if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
			continue;
		}
		snprintf(path, sizeof(path), "%s/%.200s", name, entry->d_name);
		emptied(path);
	}
	if (folder) {
		closedir(folder);
	}
	snprintf(path, sizeof(path), "%s/%s", place, name);
	if (folder) {
		rmdir(path);
	} else {
		unlink(path);
	}
}

static void
cleared(void)
{
	emptied("tree");
	emptied("object");
	DIR *const folder = opendir(place);
	for (struct dirent *entry; folder && (entry = readdir(folder));) {
		if (strncmp(entry->d_name, "link-", 5) == 0 || strncmp(entry->d_name, "tiny-", 5) == 0) {
			emptied(entry->d_name);
		}
	}
	if (folder) {
		closedir(folder);
	}
}

static void
sums_read(const char *path)
{
	FILE *const file = fopen(path, "r");
	unsigned which = 0, id = 0, lines = 0, most = 0;
	unsigned long long sum = 0;
	for (unsigned i = 0; i < KINDS; i++) {
		most += kinds[i].distinct;
	}
	while (file && fscanf(file, "%u %u %llx", &which, &id, &sum) == 3 && which < KINDS && id < kinds[which].distinct) {
		lines += !wanted[which][id];
		wanted[which][id] = sum;
	}
	if (!file || lines != most || fgetc(file) != EOF) {
		printf("%u of %u sums read\n", lines, most);
		exit(2);
	}
	fclose(file);
}

static int
last_look(void)
{
	char path[256];
	unsigned looked = 0, bad = 0, headers = 0, bad_headers = 0;
	bool signaled = false;
	linked(atomic_load(&sequence) - 1, -1);
	for (unsigned slot = 0; slot < SLOTS; slot++) {
		uint64_t found = 0;
		snprintf(path, sizeof(path), "%s/object/%u", place, slot);
		if (access(path, F_OK) == 0) {
			looked++;
			bad += object_check(path, &found, -1, NULL) != FINE;
		}
	}
	for (unsigned file = 0; file < FILES; file += FOLDER) {
		headers += FOLDER;
		bad_headers += ran("headers", file, 0, -1, NULL, &signaled) != FINE || signaled;
	}
	printf("last look: objects %u, damaged %u; headers %u, folders damaged %u\n", looked, bad, headers, bad_headers);
	return bad || bad_headers;
}

static int
run(const char *sums, char *const *times)
{
	pthread_t threads[WORKERS];
	struct seat seats[WORKERS];
	char path[256], when[32];
	double ends = 0, spoke;
	sums_read(sums);
	cleared();
	mkdir(place, 0755);
	snprintf(path, sizeof(path), "%s/object", place);
	mkdir(path, 0755);
	tree_write();
	began = seconds();
	if (probes()) {
		alone();
	}
	unsigned long long units = atomic_load(&counts[UNITS]);
	began = spoke = seconds();
	for (unsigned now = 0; now < PARTS; now++) {
		const struct part *const part = &parts[now];
		if (atof(times[part->time]) <= 0) {
			continue;
		}
		ends += atof(times[part->time]) / part->share;
		const int wish = bypassing() == AS_GIVEN ? AS_GIVEN : part->bypass;
		printf("%.0f s, part %s begins: %u at once, %s%s\n", seconds() - began, part->name, part->workers, part->says,
		    wish == AS_GIVEN ? "" : wish == ON ? ", store bypass on" : ", store bypass off");
		for (unsigned i = 0; i <= CORES; i++) {
			atomic_store(&ended[i], 0);
			atomic_store(&user_time[i], 0);
			atomic_store(&system_time[i], 0);
		}
		const unsigned long long had = atomic_load(&counts[UNITS]);
		const double from = seconds();
		atomic_store(&bypass, wish);
		atomic_store(&over, false);
		for (unsigned i = 0; i < part->workers; i++) {
			seats[i] = (struct seat){now, part->bound ? (int)i : -1};
			if (pthread_create(&threads[i], NULL, worker, &seats[i]) != 0) {
				stop(NO_CALL, "no worker", i);
			}
		}
		while (seconds() - began < ends) {
			usleep(200000);
			const double at = seconds();
			if (at - spoke >= 60) {
				snprintf(when, sizeof(when), "%.0f s, part %s", at - began, part->name);
				count_line(when, units, at - spoke);
				units = atomic_load(&counts[UNITS]);
				spoke = at;
			}
		}
		atomic_store(&over, true);
		part_line(part, from, had);
		for (unsigned i = 0; i < part->workers; i++) {
			pthread_join(threads[i], NULL);
		}
	}
	atomic_store(&bypass, AS_GIVEN);
	const int damaged = last_look();
	snprintf(when, sizeof(when), "done after %.0f s", seconds() - began);
	count_line(when, units, seconds() - spoke);
	cleared();
	const bool right = atomic_load(&counts[RIGHT]) == atomic_load(&counts[UNITS]) && atomic_load(&counts[UNITS]) &&
	    !atomic_load(&counts[FAILED]) && !atomic_load(&counts[TINY_BAD]) && !atomic_load(&counts[LINKS_BAD]) &&
	    !damaged;
	printf("result: %s\n", right ? "all right" : "errors");
	return right ? 0 : 1;
}

static int
sums(unsigned most)
{
	mkdir(place, 0755);
	tree_write();
	for (unsigned which = 0; which < KINDS; which++) {
		for (unsigned id = 0; id < kinds[which].distinct && id < most; id++) {
			printf("%u %u %016llx\n", which, id, (unsigned long long)unit_sum(which, id));
			fflush(stdout);
		}
	}
	cleared();
	return 0;
}

int
main(int count, char **given)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	self = given[0];
	place = count > 2 ? given[2] : "";
	const unsigned long long first = count > 3 ? strtoull(given[3], NULL, 10) : 0;
	const unsigned long long second = count > 4 ? strtoull(given[4], NULL, 10) : 0;
	const char *const mode = count > 3 && place[0] == '/' && strlen(place) < 100 && self[0] == '/' ? given[1] : "";
	if (strcmp(mode, "run") == 0 && count == 4 + TIMES) {
		return run(given[3], &given[4]);
	}
	if (strcmp(mode, "sums") == 0) {
		return sums((unsigned)first);
	}
	alarm(UNIT_SECONDS);
	const int core = count > 5 && strcmp(mode, "run") != 0 ? atoi(given[5]) : -1;
	if (core >= 0 && !settled(core)) {
		stop(NO_CALL, "not kept on core", (unsigned long long)core);
	}
	if (count > 6 && strcmp(mode, "run") != 0 && !bypass_set(atoi(given[6]))) {
		stop(NO_CALL, "store bypass not set to", strtoull(given[6], NULL, 10));
	}
	if (strcmp(mode, "unit") == 0 && count == 8 && first < KINDS && second < kinds[first].distinct) {
		unit((unsigned)first, (unsigned)second, given[7]);
	} else if (strcmp(mode, "tiny") == 0) {
		tiny(first);
	} else if (strcmp(mode, "link") == 0) {
		link_objects(first);
	} else if (strcmp(mode, "headers") == 0) {
		for (unsigned file = (unsigned)first; file < first + FOLDER && file < FILES; file++) {
			header_read(file);
		}
	} else {
		printf("usage: load run <folder> <sums> and the seconds of the five parts, or load sums <folder> <most>, "
		    "with full paths\n");
		return 2;
	}
	return FINE;
}
