// SPDX-License-Identifier: GPL-2.0-or-later
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/proc_internal.h>
#include <mach/mach_types.h>
#include <mach/shared_region.h>
#include <mach/thread_status.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kdp/kdp_dyld.h>
#include <mach-o/loader.h>
#include <pexpert/pexpert.h>

#define TRACE_VA_MASK ((1ULL << 47) - 1)
#define TRACE_FRAMES 32
#define TRACE_IMAGES 1024
#define TRACE_CHUNK 110
#define TRACE_TEXT 256

struct trace_image {
	uint64_t load;
	uint64_t text_size;
	uint64_t slide;
	uint64_t path;
	uint64_t crash_info;
};

void native_initproc_trace(proc_t p);

static struct trace_image images[TRACE_IMAGES];
static unsigned image_count;
static uint64_t cache_base;
static uint8_t commands[32768] __attribute__((aligned(8)));
static char path_buf[MAXPATHLEN];
static char text_buf[TRACE_TEXT + 1];

static void
trace_text(const char *head, char *text)
{
	for (char *c = text; *c; c++) {
		if ((unsigned char)*c < 0x20) {
			*c = ' ';
		}
	}
	size_t length = strlen(text);
	size_t at = 0;
	do {
		size_t take = length - at > TRACE_CHUNK ? TRACE_CHUNK : length - at;
		printf("%s %s%.*s\n", at ? "initproc-trace+" : "initproc-trace:", at ? "" : head, (int)take, text + at);
		at += take;
	} while (at < length);
}

static char *
trace_path(uint64_t address)
{
	size_t done = 0;
	if (!address || copyinstr((user_addr_t)address, path_buf, sizeof(path_buf), &done) != 0) {
		strlcpy(path_buf, "?", sizeof(path_buf));
	}
	return path_buf;
}

static const char *
trace_image_read(struct trace_image *image)
{
	struct mach_header_64 header;
	if (copyin((user_addr_t)image->load, &header, sizeof(header)) != 0 || header.magic != MH_MAGIC_64) {
		return "header unreadable";
	}
	if (header.sizeofcmds > sizeof(commands)) {
		return "load commands past the buffer";
	}
	if (copyin((user_addr_t)(image->load + sizeof(header)), commands, header.sizeofcmds) != 0) {
		return "load commands unreadable";
	}
	uint32_t at = 0;
	uint64_t crash_vmaddr = 0;
	int text_found = 0;
	for (uint32_t i = 0; i < header.ncmds && sizeof(struct load_command) <= header.sizeofcmds - at; i++) {
		const struct load_command *command = (const struct load_command *)(const void *)(commands + at);
		if (command->cmdsize < sizeof(struct load_command) || command->cmdsize > header.sizeofcmds - at) {
			return "load command size out of range";
		}
		if (command->cmd == LC_SEGMENT_64 && command->cmdsize >= sizeof(struct segment_command_64)) {
			const struct segment_command_64 *segment = (const struct segment_command_64 *)(const void *)command;
			if (strncmp(segment->segname, "__TEXT", sizeof(segment->segname)) == 0) {
				image->text_size = segment->vmsize;
				image->slide = image->load - segment->vmaddr;
				text_found = 1;
			}
			const struct section_64 *sections = (const struct section_64 *)(const void *)(segment + 1);
			uint32_t room = (command->cmdsize - sizeof(*segment)) / sizeof(struct section_64);
			for (uint32_t s = 0; s < segment->nsects && s < room; s++) {
				if (strncmp(sections[s].sectname, "__crash_info", sizeof(sections[s].sectname)) == 0 &&
				    sections[s].size >= 40) {
					crash_vmaddr = sections[s].addr;
				}
			}
		}
		at += command->cmdsize;
	}
	if (!text_found) {
		return "no __TEXT segment";
	}
	if (crash_vmaddr) {
		image->crash_info = crash_vmaddr + image->slide;
	}
	return NULL;
}

static void
trace_images_load(uint64_t infos_address)
{
	struct user64_dyld_all_image_infos infos;
	image_count = 0;
	cache_base = 0;
	if (!infos_address || copyin((user_addr_t)infos_address, &infos, sizeof(infos)) != 0) {
		printf("initproc-trace: no dyld image infos at %#llx\n", infos_address);
		return;
	}
	cache_base = infos.sharedCacheBaseAddress & TRACE_VA_MASK;
	printf("initproc-trace: dyld infos version %u, %u images, cache base %#llx slide %#llx\n", infos.version,
	    infos.infoArrayCount, infos.sharedCacheBaseAddress, infos.sharedCacheSlide);
	for (uint32_t i = 0; i < infos.infoArrayCount; i++) {
		if (image_count == TRACE_IMAGES) {
			printf("initproc-trace: images %u to %u not read, past %u\n", i, infos.infoArrayCount - 1, TRACE_IMAGES);
			break;
		}
		struct user64_dyld_image_info info;
		if (copyin((user_addr_t)(infos.infoArray + i * sizeof(info)), &info, sizeof(info)) != 0) {
			printf("initproc-trace: image %u entry unreadable\n", i);
			break;
		}
		struct trace_image *image = &images[image_count];
		*image = (struct trace_image){ .load = info.imageLoadAddress & TRACE_VA_MASK,
			                       .path = info.imageFilePath & TRACE_VA_MASK };
		const char *skipped = trace_image_read(image);
		if (skipped) {
			printf("initproc-trace: image %u at %#llx skipped: %s\n", i, image->load, skipped);
			continue;
		}
		image_count++;
	}
	if (image_count) {
		char head[64];
		snprintf(head, sizeof(head), "main image at %#llx text %#llx ", images[0].load, images[0].text_size);
		trace_text(head, trace_path(images[0].path));
	}
}

static void
trace_address(const char *what, unsigned index, uint64_t address)
{
	char head[96];
	for (unsigned i = 0; i < image_count; i++) {
		if (address >= images[i].load && address - images[i].load < images[i].text_size) {
			snprintf(head, sizeof(head), "%s %u %#llx = %#llx in ", what, index, address, address - images[i].load);
			trace_text(head, trace_path(images[i].path));
			return;
		}
	}
	if (cache_base && address >= SHARED_REGION_BASE_ARM64 &&
	    address - SHARED_REGION_BASE_ARM64 < SHARED_REGION_SIZE_ARM64 && address >= cache_base) {
		printf("initproc-trace: %s %u %#llx = cache + %#llx\n", what, index, address, address - cache_base);
		return;
	}
	printf("initproc-trace: %s %u %#llx unresolved\n", what, index, address);
}

static void
trace_crash_info(void)
{
	for (unsigned i = 0; i < image_count; i++) {
		uint64_t fields[5];
		if (!images[i].crash_info || copyin((user_addr_t)images[i].crash_info, fields, sizeof(fields)) != 0) {
			continue;
		}
		const uint64_t messages[2] = { fields[1] & TRACE_VA_MASK, fields[4] & TRACE_VA_MASK };
		for (unsigned m = 0; m < 2; m++) {
			size_t done = 0;
			if (!messages[m]) {
				continue;
			}
			int error = copyinstr((user_addr_t)messages[m], text_buf, sizeof(text_buf), &done);
			if (error != 0 && error != ENAMETOOLONG) {
				continue;
			}
			text_buf[TRACE_TEXT] = '\0';
			char head[32];
			snprintf(head, sizeof(head), "message%s ", m ? "2" : "");
			trace_text("crash_info ", trace_path(images[i].path));
			trace_text(head, text_buf);
		}
	}
}

void
native_initproc_trace(proc_t p)
{
	unsigned enabled = 0;
	if (!PE_parse_boot_argn("initproc-trace", &enabled, sizeof(enabled)) || enabled != 1) {
		return;
	}
	if (current_proc() != p) {
		printf("initproc-trace: pid %d is not the current process\n", proc_getpid(p));
		return;
	}
	arm_thread_state64_t state;
	mach_msg_type_number_t count = ARM_THREAD_STATE64_COUNT;
	if (thread_getstatus(current_thread(), ARM_THREAD_STATE64, (thread_state_t)&state, &count) != KERN_SUCCESS) {
		printf("initproc-trace: pid %d, no thread state\n", proc_getpid(p));
		return;
	}
	uint64_t pc = state.pc & TRACE_VA_MASK, lr = state.lr & TRACE_VA_MASK;
	uint64_t fp = state.fp & TRACE_VA_MASK, sp = state.sp & TRACE_VA_MASK;
	printf("initproc-trace: pid %d pc %#llx lr %#llx fp %#llx sp %#llx\n", proc_getpid(p), pc, lr, fp, sp);
	trace_images_load(task_get_all_image_info_addr(proc_task(p)));
	trace_address("pc", 0, pc);
	if (lr >= 4) {
		trace_address("lr call", 0, lr - 4);
	}
	for (unsigned frame = 1; frame <= TRACE_FRAMES && fp && !(fp & 0xf); frame++) {
		uint64_t pair[2];
		if (copyin((user_addr_t)fp, pair, sizeof(pair)) != 0) {
			printf("initproc-trace: frame %u at %#llx unreadable\n", frame, fp);
			break;
		}
		uint64_t next = pair[0] & TRACE_VA_MASK, ret = pair[1] & TRACE_VA_MASK;
		if (ret < 4) {
			break;
		}
		trace_address("frame call", frame, ret - 4);
		if (next <= fp) {
			break;
		}
		fp = next;
	}
	trace_crash_info();
	printf("initproc-trace: done\n");
}
