// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TB321FU_RTC_CORE	0x0c400000ULL
#define TB321FU_RTC_CORE_BYTES	0x3000U
#define TB321FU_RTC_OWNERS	0x0c42d000ULL
#define TB321FU_RTC_OWNERS_BYTES	0x1000U
#define TB321FU_RTC_CHANNELS	0x0c440000ULL
#define TB321FU_RTC_CHANNELS_BYTES	0x8000U
#define TB321FU_RTC_FEATURES	0x4U
#define TB321FU_RTC_MAP	0x2000U
#define TB321FU_RTC_CHANNEL	0x20U
#define TB321FU_RTC_STATUS	0x8U
#define TB321FU_RTC_DATA	0x18U
#define TB321FU_RTC_READ	(1U << 27)
#define TB321FU_RTC_POLLS	100000U
#define TB321FU_RTC_TRIES	4U
#define TB321FU_RTC_CLOCK	0x061U
#define TB321FU_RTC_CONTROL	0x46U
#define TB321FU_RTC_RUNS	0x80U
#define TB321FU_RTC_COUNTER	0x48U
#define TB321FU_RTC_MEMORY	0x071U
#define TB321FU_RTC_OFFSET	0xbcU
#define TB321FU_RTC_AHEAD	(10 * 365 * 86400ULL)
#define TB321FU_RTC_BEHIND	3600ULL

struct tb321fu_rtc_io {
	void *context;
	uint32_t (*read)(void *context, uint64_t address);
	void (*write)(void *context, uint64_t address, uint32_t value);
};

static inline bool
tb321fu_rtc_place(const struct tb321fu_rtc_io *io, uint32_t peripheral, uint32_t *place)
{
	const uint32_t count = io->read(io->context, TB321FU_RTC_CORE + TB321FU_RTC_FEATURES) & 0x7ff;
	bool found = false;

	if (count > 1024) {
		return false;
	}
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t map = io->read(io->context, TB321FU_RTC_CORE + TB321FU_RTC_MAP + 4 * i);

		if (map == 0 || ((map >> 8) & 0xfff) != peripheral) {
			continue;
		}
		const bool mine = (io->read(io->context, TB321FU_RTC_OWNERS + 4 * i) & 7) == 0;

		if (mine || !found) {
			*place = i;
		}
		found = true;
	}
	return found;
}

static inline bool
tb321fu_rtc_bytes(const struct tb321fu_rtc_io *io, uint32_t place, uint32_t offset, uint32_t bytes, uint32_t *value)
{
	const uint64_t channel = TB321FU_RTC_CHANNELS + TB321FU_RTC_CHANNEL * place;

	io->write(io->context, channel, TB321FU_RTC_READ | offset << 4 | (bytes - 1));
	for (uint32_t poll = 0; poll < TB321FU_RTC_POLLS; poll++) {
		const uint32_t status = io->read(io->context, channel + TB321FU_RTC_STATUS);

		if (status & 1) {
			if (status & 0xe) {
				return false;
			}
			*value = io->read(io->context, channel + TB321FU_RTC_DATA) & (bytes == 4 ? UINT32_MAX : (1U << 8 * bytes) - 1);
			return true;
		}
	}
	return false;
}

static inline bool
tb321fu_rtc_steady(const struct tb321fu_rtc_io *io, uint32_t place, uint32_t offset, uint32_t step, uint32_t *value)
{
	uint32_t last = 0;

	if (!tb321fu_rtc_bytes(io, place, offset, 4, &last)) {
		return false;
	}
	for (uint32_t tries = 0; tries < TB321FU_RTC_TRIES; tries++) {
		if (!tb321fu_rtc_bytes(io, place, offset, 4, value)) {
			return false;
		}
		if (*value - last <= step) {
			return true;
		}
		last = *value;
	}
	return false;
}

static inline const char *
tb321fu_rtc_read(const struct tb321fu_rtc_io *io, uint32_t *counter, uint32_t *offset)
{
	uint32_t clock = 0, memory = 0, control = 0;

	*counter = *offset = 0;
	if (io->read(io->context, TB321FU_RTC_CORE) >> 28 != 7) {
		return "refused (arbiter version)";
	}
	if (!tb321fu_rtc_place(io, TB321FU_RTC_CLOCK, &clock) || !tb321fu_rtc_place(io, TB321FU_RTC_MEMORY, &memory)) {
		return "refused (peripheral absent)";
	}
	if (!tb321fu_rtc_bytes(io, clock, TB321FU_RTC_CONTROL, 1, &control)) {
		return "refused (control unread)";
	}
	if (!(control & TB321FU_RTC_RUNS)) {
		return "refused (counter stopped)";
	}
	if (!tb321fu_rtc_steady(io, clock, TB321FU_RTC_COUNTER, 1, counter)) {
		return "refused (counter unread)";
	}
	if (!tb321fu_rtc_steady(io, memory, TB321FU_RTC_OFFSET, 0, offset)) {
		return "refused (offset unread)";
	}
	return *offset == 0 || *offset == UINT32_MAX ? "no offset" : NULL;
}

static inline bool
tb321fu_rtc_taken(uint64_t now, uint64_t kept, uint32_t sum)
{
	const uint64_t rtc = sum;

	return rtc >= now && rtc - now < TB321FU_RTC_AHEAD && rtc + TB321FU_RTC_BEHIND >= kept;
}
