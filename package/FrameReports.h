// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

enum frame_reports { FRAME_NO_FINGER, FRAME_WITH_REPORT, FRAME_WITHOUT_REPORT };

struct frame_times {
	uint64_t lead, period, rest;
};

static inline enum frame_reports
frame_reports_of(uint64_t begin, uint64_t newest, uint64_t first, const struct frame_times *times)
{
	const uint64_t age = begin > newest ? begin - newest : 0;
	if (newest == 0 || age >= times->rest) {
		return FRAME_NO_FINGER;
	}
	const int late = first == 0 || (first > begin && first - begin >= times->lead);
	return age + times->lead >= times->period && late ? FRAME_WITHOUT_REPORT : FRAME_WITH_REPORT;
}
