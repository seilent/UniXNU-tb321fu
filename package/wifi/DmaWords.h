// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "PcieWords.h"

namespace wifi {

struct StreamRow {
    uint32_t slot, value;
};

struct DmaWindow {
    uint8_t *cpu;
    uint32_t iova, bytes;
};

static const uint32_t kPageBytes = 4096, kWindowIova = 0x10000000, kWindowBytes = 0x6000000;
static const uint32_t kWindowPages = kWindowBytes / kPageBytes, kFirstLeaf = 2 * 512;
static const uint64_t kLeafBits = 0xf47, kOutputEnd = 1ull << 36;

static const Field kStreamBypass = {0x2c00, 1u << 0, 0};
static const uint32_t kStreamTable = 0x2000, kStreamSlots = 256, kStreams = 2;
static constexpr uint32_t kStreamDevice[kStreams] = {0x0000, 0x0100};

static const uint32_t kMessageTarget = 0x60100000, kMessageStatus = 0x830, kMessageLine = 32 + 141;
static const uint32_t kMessageMask = 0x82c, kMessageEnable = 0x828, kMessageVectors = 1;
static const Field kMessageSet[] = {{kMessageMask, kWhole, kWhole},
                                    {kMessageEnable, kWhole, 0},
                                    {kMessageStatus, kWhole, kWhole},
                                    {0x820, kWhole, kMessageTarget},
                                    {0x824, kWhole, 0},
                                    {kMessageEnable, kWhole, kMessageVectors}};
static const Field kMessageOpen = {kMessageMask, kWhole, ~kMessageVectors};
static const uint32_t kLinePending = 0x200 + 4 * (kMessageLine / 32),
                      kLineClear = kLinePending + 0x80, kLineBit = 1u << kMessageLine % 32;

static constexpr uint32_t streamHash(uint32_t device)
{
    uint32_t hash = 0;
    for (uint32_t shift = 16; shift; shift -= 8) {
        hash ^= device >> (shift - 8) & 0xff;
        for (unsigned bit = 0; bit < 8; bit++) {
            hash = (hash << 1 ^ (hash & 0x80 ? 7u : 0u)) & 0xff;
        }
    }
    return hash;
}

static_assert(streamHash(kStreamDevice[0]) != streamHash(kStreamDevice[1]), "each device has a slot of its own");

static constexpr StreamRow streamRow(uint32_t index)
{
    return {streamHash(kStreamDevice[index]), kStreamDevice[index] << 16 | index << 8};
}

static constexpr uint32_t streamValue(uint32_t slot)
{
    for (uint32_t index = 0; index < kStreams; index++) {
        if (streamRow(index).slot == slot) {
            return streamRow(index).value;
        }
    }
    return 0;
}

static inline bool pageRight(uint64_t physical)
{
    return physical && physical < kOutputEnd && !(physical & (kPageBytes - 1));
}

static inline uint64_t leafWord(uint64_t physical)
{
    return physical | kLeafBits;
}

static inline bool lineArmed(uint32_t readback)
{
    return (readback & 7) == 3;
}

extern DmaWindow window;

const char *windowOn(void);
uint32_t portGet(uint32_t offset);
void portPut(uint32_t offset, uint32_t value);
const char *messagesOn(void);
const char *messagesTest(void);
bool messagesPending(void);
void messagesCall(void);
bool messagesWait(uint32_t ms);
uint32_t messagesTake(void);
uint32_t messagesKept(void);
void messagesOff(void);

}
