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
#define PARTS 4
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

extern char **environ;

enum { FINE, BAD_FILE = 3, BAD_MEMORY, BAD_OBJECT, BAD_READBACK, NO_CALL, NOT_THERE };
enum { UNITS, RIGHT, WRONG, DAMAGED, FAILED, KILLED, TINY, TINY_BAD, LINKS, LINKS_BAD, MINOR, MAJOR, COUNTS };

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
	const char *says;
};

static const struct kind kinds[KINDS] = {{19, 300, 32, LINK_EACH, false}, {102, 300, 12, LINK_EACH, false},
	{2, 60, 64, 5 * LINK_EACH, true}};
static const struct part parts[PARTS] = {{0, WORKERS, false, "on all cores"},
	{0, WORKERS - 1, true, "each kept on one of cores 0 to 6"}, {1, WORKERS, false, "on all cores"},
	{2, WORKERS, false, "on all cores"}};
static uint64_t wanted[KINDS][64];
static const char *place, *self;
static atomic_ullong counts[COUNTS], largest, sequence;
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
		memset(starts, 0, sizeof(starts));
		for (uint32_t i = 0; i < CHUNK_NODES; i++) {
			starts[(nodes[order[i]].key >> shift & (RADIX - 1)) + 1]++;
		}
		for (uint32_t i = 0; i < RADIX; i++) {
			starts[i + 1] += starts[i];
		}
		for (uint32_t i = 0; i < CHUNK_NODES; i++) {
			spare[starts[nodes[order[i]].key >> shift & (RADIX - 1)]++] = order[i];
		}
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
	char one[24], two[24], three[24];
	char *const arguments[] = {(char *)(uintptr_t)self, (char *)(uintptr_t)mode, (char *)(uintptr_t)place, one, two,
		three, (char *)(uintptr_t)last, NULL};
	struct rusage used = {0};
	pid_t pid = 0;
	int status = 0;
	snprintf(one, sizeof(one), "%llu", first);
	snprintf(two, sizeof(two), "%llu", second);
	snprintf(three, sizeof(three), "%d", core);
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
	char path[256];
	bool signaled = false;
	if (core >= 0 && !settled(core)) {
		printf("at %.0f s: worker not kept on core %d\n", seconds() - began, core);
		atomic_fetch_add(&counts[FAILED], 1);
		return NULL;
	}
	while (!atomic_load(&over)) {
		const unsigned long long number = atomic_fetch_add(&sequence, 1);
		const unsigned id = (unsigned)(number % kinds[now].distinct);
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
		for (unsigned i = 0; i < TINY_EACH; i++) {
			code = ran("tiny", number * TINY_EACH + i, 0, core, NULL, &signaled);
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
	unsigned long long units = 0;
	sums_read(sums);
	cleared();
	mkdir(place, 0755);
	snprintf(path, sizeof(path), "%s/object", place);
	mkdir(path, 0755);
	tree_write();
	began = spoke = seconds();
	for (unsigned now = 0; now < PARTS; now++) {
		const struct part *const part = &parts[now];
		if (atof(times[now]) <= 0) {
			continue;
		}
		ends += atof(times[now]);
		printf("%.0f s, part %u begins: %u at once, %s\n", seconds() - began, now + 1, part->workers, part->says);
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
				snprintf(when, sizeof(when), "%.0f s, part %u", at - began, now + 1);
				count_line(when, units, at - spoke);
				units = atomic_load(&counts[UNITS]);
				spoke = at;
			}
		}
		atomic_store(&over, true);
		for (unsigned i = 0; i < part->workers; i++) {
			pthread_join(threads[i], NULL);
		}
	}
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
	if (strcmp(mode, "run") == 0 && count == 4 + PARTS) {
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
	if (strcmp(mode, "unit") == 0 && count == 7 && first < KINDS && second < kinds[first].distinct) {
		unit((unsigned)first, (unsigned)second, given[6]);
	} else if (strcmp(mode, "tiny") == 0) {
		tiny(first);
	} else if (strcmp(mode, "link") == 0) {
		link_objects(first);
	} else if (strcmp(mode, "headers") == 0) {
		for (unsigned file = (unsigned)first; file < first + FOLDER && file < FILES; file++) {
			header_read(file);
		}
	} else {
		printf("usage: load run <folder> <sums> and the seconds of the four parts, or load sums <folder> <most>, "
		    "with full paths\n");
		return 2;
	}
	return FINE;
}
