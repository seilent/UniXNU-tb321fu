// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

namespace tb321fu {

static const unsigned kClockDomains = 4, kClockCores = 8;

struct HeatPoint {
    int heat;
    const char *group;
    uint32_t place;
};

struct HeatWatch {
    HeatPoint first, last;
    int most[3];
    uint32_t place, hot, reads;
    uint32_t lowest[kClockDomains];
    uint32_t idle[kClockCores], ticks[kClockCores];
};

void heatWatch(HeatWatch &watch, bool start, int hottest[3]);

}
