// SPDX-License-Identifier: MIT
#pragma once
#include "Rtc.h"

#define TB321FU_KEY_PON		0x013U
#define TB321FU_KEY_SUBTYPE	0x05U
#define TB321FU_KEY_GEN3	0x09U
#define TB321FU_KEY_STATUS	0x10U
#define TB321FU_KEY_DOWN	0x80U
#define TB321FU_KEY_LOOK_MS	100U
#define TB321FU_KEY_UNREAD_MS	1000U
#define TB321FU_KEY_BLIND_MS	500U
#define TB321FU_KEY_HOLD_MS	2000U
#define TB321FU_KEY_ORDERLY_MS	12000U

enum tb321fu_key_end {
	TB321FU_PRESS_NONE,
	TB321FU_PRESS_SHORT,
	TB321FU_PRESS_RESTART,
	TB321FU_PRESS_RESET,
};

struct tb321fu_key {
	uint64_t since, seen;
	bool released, down, asked, reset;
};

static inline const char *
tb321fu_key_find(const struct tb321fu_rtc_io *io, uint32_t *place, uint32_t *subtype)
{
	*place = *subtype = 0;
	if (io->read(io->context, TB321FU_RTC_CORE) >> 28 != 7) {
		return "refused (arbiter version)";
	}
	if (!tb321fu_rtc_place(io, TB321FU_KEY_PON, place)) {
		return "refused (peripheral absent)";
	}
	if (!tb321fu_rtc_bytes(io, *place, TB321FU_KEY_SUBTYPE, 1, subtype)) {
		return "refused (subtype unread)";
	}
	return *subtype == TB321FU_KEY_GEN3 ? NULL : "refused (another subtype)";
}

static inline bool
tb321fu_key_read(const struct tb321fu_rtc_io *io, uint32_t place, bool *down)
{
	uint32_t status = 0;
	const bool read = tb321fu_rtc_bytes(io, place, TB321FU_KEY_STATUS, 1, &status);

	*down = (status & TB321FU_KEY_DOWN) != 0;
	return read;
}

static inline enum tb321fu_key_end
tb321fu_key_step(struct tb321fu_key *press, uint64_t now, bool read, bool down)
{
	const uint64_t blind = now - press->seen;

	press->seen = now;
	if (press->asked) {
		if (press->reset || now - press->since < TB321FU_KEY_ORDERLY_MS) {
			return TB321FU_PRESS_NONE;
		}
		press->reset = true;
		return TB321FU_PRESS_RESET;
	}
	if (!read) {
		press->down = false;
		return TB321FU_PRESS_NONE;
	}
	if (!down) {
		const bool pressed = press->down;

		press->released = true;
		press->down = false;
		return pressed ? TB321FU_PRESS_SHORT : TB321FU_PRESS_NONE;
	}
	if (!press->released) {
		return TB321FU_PRESS_NONE;
	}
	if (!press->down || blind > TB321FU_KEY_BLIND_MS) {
		press->down = true;
		press->since = now;
		return TB321FU_PRESS_NONE;
	}
	if (now - press->since < TB321FU_KEY_HOLD_MS) {
		return TB321FU_PRESS_NONE;
	}
	press->asked = true;
	press->since = now;
	return TB321FU_PRESS_RESTART;
}
