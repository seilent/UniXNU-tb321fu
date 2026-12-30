// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

struct wifi_result;

namespace wifi {

struct Counts {
    uint32_t interrupts, status, full, used, peak, empty, kept, control, data, sleeps;
};

bool chipLinked(void);
uint32_t registerGet(uint32_t offset);
void registerPut(uint32_t offset, uint32_t value);
uint32_t configGet(uint32_t offset);
void configPut(uint32_t offset, uint32_t value);

const char *driverStart(unsigned level, wifi_result &found);
const char *driverStop(void);
Counts driverCounts(void);
enum class Watch { Gone, Report, Minute };
Watch driverWatch(void);

}
