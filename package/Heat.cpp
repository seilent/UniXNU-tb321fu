// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include "gpu/Gpu.h"

using namespace tb321fu;

extern "C" void native_tb321fu_heat_report(void);
extern "C" void native_tb321fu_heat_read(int hottest[3], uint32_t *valid, uint32_t *count);
extern "C" int native_tb321fu_heat(void);

static const uint64_t kTsens = 0x0c228000;
static const uint32_t kTsensBytes = 0x3000, kStatus = 0xa0, kValid = 1u << 21, kGroups = 3;
static const int kNone = -9999;
enum { kCpu, kGpu, kDdr };

struct Span {
    uint8_t group, block, first, last;
};

static constexpr Span kSpans[] = {{kCpu, 0, 5, 14}, {kCpu, 1, 1, 5}, {kGpu, 2, 1, 8}, {kDdr, 1, 13, 13}};

static constexpr int tenths(uint32_t word)
{
    return static_cast<int>(word & 0xfff) - (word & 0x800 ? 0x1000 : 0);
}

static constexpr uint32_t sensors()
{
    uint32_t count = 0;
    for (const Span &span : kSpans) {
        count += span.last - span.first + 1u;
    }
    return count;
}

static_assert(tenths(0x00200000) == 0 && tenths(0x00200190) == 400 && tenths(0x002007ff) == 2047 &&
              tenths(0x00200fff) == -1 && tenths(0x00200800) == -2048, "a status word's low 12 bits are signed tenths");
static_assert(sensors() == 24, "ten sensors of cores 2 to 6, five of cores 7, 0 and 1, eight GPU, one DDR");

static Window tsens;
static volatile bool mapped;

static uint32_t readHeat(int hottest[kGroups])
{
    uint32_t valid = 0;
    for (uint32_t group = 0; group < kGroups; group++) {
        hottest[group] = kNone;
    }
    for (const Span &span : kSpans) {
        for (uint32_t sensor = span.first; sensor <= span.last; sensor++) {
            const uint32_t offset = 0x1000u * span.block + kStatus + 4 * sensor;
            uint32_t word = mmioRead(tsens, offset);
            for (unsigned again = 0; again < 2 && !(word & kValid); again++) {
                IODelay(1);
                word = mmioRead(tsens, offset);
            }
            if (word & kValid) {
                valid++;
                if (tenths(word) > hottest[span.group]) {
                    hottest[span.group] = tenths(word);
                }
            }
        }
    }
    return valid;
}

void native_tb321fu_heat_report(void)
{
    if (!mapped) {
        if (!mapWindow(tsens, kTsens, kTsensBytes, false)) {
            printf("tb321fu heat: not mapped\n");
            return;
        }
        __atomic_store_n(&mapped, true, __ATOMIC_RELEASE);
    }
    int hottest[kGroups];
    const uint32_t valid = readHeat(hottest);
    printf("tb321fu heat: cpu %d gpu %d ddr %d, valid %u of %u\n", hottest[kCpu], hottest[kGpu], hottest[kDdr], valid,
           sensors());
}

int native_tb321fu_heat(void)
{
    if (!__atomic_load_n(&mapped, __ATOMIC_ACQUIRE)) {
        return kNone;
    }
    int hottest[kGroups];
    readHeat(hottest);
    if (hottest[kCpu] == kNone || hottest[kGpu] == kNone) {
        return kNone;
    }
    return hottest[kCpu] > hottest[kGpu] ? hottest[kCpu] : hottest[kGpu];
}

void native_tb321fu_heat_read(int hottest[3], uint32_t *valid, uint32_t *count)
{
    *count = sensors();
    if (__atomic_load_n(&mapped, __ATOMIC_ACQUIRE)) {
        *valid = readHeat(hottest);
        return;
    }
    *valid = 0;
    for (uint32_t group = 0; group < kGroups; group++) {
        hottest[group] = kNone;
    }
}
