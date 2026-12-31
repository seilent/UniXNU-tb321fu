// SPDX-License-Identifier: GPL-2.0-or-later
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/misc_protos.h>
#include <libkern/crc.h>
#include <libkern/zlib.h>
#include <mach/mach_time.h>
#include <string.h>
#include "PictureRecord.h"

#define PICTURE_WINDOW_BITS 15
#define PICTURE_MEMORY_LEVEL 8
#define PICTURE_STATE_BYTES (16U * 1024U)

extern volatile uint64_t native_tb321fu_panel[4], native_tb321fu_copies_started, native_legacy_copy_count;
extern const char *boot_log_picture(struct picture_record *record, const void *data, uint32_t *block);

void native_tb321fu_picture(const char *name);
extern unsigned native_legacy_turn(void);

_Static_assert(sizeof(struct picture_record) == 104, "the TBPIC001 record");

struct picture_space {
	uint8_t *base;
	uint32_t used;
	uint32_t bytes;
};

static uint32_t
picture_ms(uint64_t abstime)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(abstime, &ns);
	return (uint32_t)(ns / 1000000);
}

static void *
picture_zalloc(void *opaque, uInt items, uInt size)
{
	struct picture_space *space = opaque;
	const uint64_t bytes = ((uint64_t)items * size + 31) & ~31ULL;
	if (bytes > space->bytes - space->used) {
		return NULL;
	}
	void *result = space->base + space->used;
	space->used += (uint32_t)bytes;
	return result;
}

static void
picture_zfree(void *opaque, void *address)
{
}

static uint32_t
picture_deflate(const uint8_t *raw, uint32_t bytes, uint8_t *packed, struct picture_space *space)
{
	z_stream stream;
	memset(&stream, 0, sizeof(stream));
	stream.zalloc = picture_zalloc;
	stream.zfree = picture_zfree;
	stream.opaque = space;
	if (deflateInit2(&stream, Z_BEST_SPEED, Z_DEFLATED, PICTURE_WINDOW_BITS, PICTURE_MEMORY_LEVEL,
	    Z_DEFAULT_STRATEGY) != Z_OK) {
		return 0;
	}
	stream.next_in = (Bytef *)(uintptr_t)raw;
	stream.avail_in = bytes;
	stream.next_out = packed;
	stream.avail_out = bytes;
	const int status = deflate(&stream, Z_FINISH);
	const uint32_t made = bytes - stream.avail_out;
	deflateEnd(&stream);
	return status == Z_STREAM_END ? made : 0;
}

static void
picture_read(uint64_t base, uint32_t width, uint32_t height, uint64_t stride, unsigned turn, uint16_t *out)
{
	for (uint32_t y = 0; y < height; y += 2) {
		const volatile uint64_t *above = (const volatile uint64_t *)(uintptr_t)(base + y * stride);
		const volatile uint64_t *below = (const volatile uint64_t *)(uintptr_t)(base + (y + 1) * stride);
		for (uint32_t x = 0; x < width / 2; x++) {
			out[picture_place(x, y / 2, width / 2, height / 2, turn)] = picture_pixel(above[x], below[x]);
		}
	}
}

void
native_tb321fu_picture(const char *name)
{
	static uint32_t number;
	uint64_t base = native_tb321fu_panel[0];
	const uint64_t stride = native_tb321fu_panel[3];
	const uint32_t width = (uint32_t)native_tb321fu_panel[1], height = (uint32_t)native_tb321fu_panel[2];
	const unsigned turn = native_legacy_turn();
	struct picture_record record;
	memset(&record, 0, sizeof(record));
	record.number = ++number;
	strlcpy(record.name, name, sizeof(record.name));
	if (!base || (base & 7) || (stride & 7) || (width & 1) || (height & 1) || !width || !height) {
		printf("tb321fu picture: %u %.31s not taken, no panel mapping of even size\n", record.number, record.name);
		return;
	}
	const uint32_t raw_bytes = width / 2 * (height / 2) * 2;
	struct picture_space space = {NULL, 0, PICTURE_STATE_BYTES};
	space.bytes += (uint32_t)zlib_deflate_memory_size(PICTURE_WINDOW_BITS, PICTURE_MEMORY_LEVEL);
	const uint32_t bytes = 2 * raw_bytes + space.bytes;
	uint8_t *raw = kalloc_data(bytes, Z_WAITOK);
	if (!raw) {
		printf("tb321fu picture: %u %.31s not taken, no memory\n", record.number, record.name);
		return;
	}
	uint8_t *packed = raw + raw_bytes;
	space.base = packed + raw_bytes;
	uint64_t start = 0, started = 0;
	for (unsigned attempt = 0; attempt < 2; attempt++) {
		start = mach_absolute_time();
		started = native_tb321fu_copies_started;
		record.copies_before = native_legacy_copy_count;
		base = native_tb321fu_panel[0];
		if (!base) {
			printf("tb321fu picture: %u %.31s not taken, the display stopped\n", record.number, record.name);
			kfree_data(raw, bytes);
			return;
		}
		picture_read(base, width, height, stride, turn, (uint16_t *)(void *)raw);
		record.copies_after = native_legacy_copy_count;
		record.torn = record.copies_after != record.copies_before || native_tb321fu_copies_started != started;
		if (!record.torn) {
			break;
		}
	}
	const uint64_t taken = mach_absolute_time();
	const uint32_t made = picture_deflate(raw, raw_bytes, packed, &space);
	const uint8_t *data = made ? packed : raw;
	memcpy(record.magic, "TBPIC001", sizeof(record.magic));
	record.uptime_ms = picture_ms(start);
	record.width = (turn ? height : width) / 2;
	record.height = (turn ? width : height) / 2;
	record.format = PictureFormat565;
	record.packing = made ? PictureDeflated : PictureStored;
	record.raw_bytes = raw_bytes;
	record.packed_bytes = made ? made : raw_bytes;
	record.crc32 = crc32(0, data, record.packed_bytes);
	const uint64_t ready = mach_absolute_time();
	uint32_t block = 0;
	const char *refusal = boot_log_picture(&record, data, &block);
	printf("tb321fu picture: %u %.31s at %u ms, raw %u packed %u, read %u ms pack %u ms, crc %08x, torn %u, block %u, "
	    "%.32s\n", record.number, record.name, record.uptime_ms, raw_bytes, record.packed_bytes,
	    picture_ms(taken - start), picture_ms(ready - taken), record.crc32, record.torn, block,
	    refusal ? refusal : "written");
	kfree_data(raw, bytes);
}
