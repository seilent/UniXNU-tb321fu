// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace wifi {

struct Rail {
    const char *name;
    uint32_t millivolts;
};

struct Reading {
    uint32_t millivolts, on, mode;
};

struct Switch {
    uint32_t vote, status;
};

static const unsigned kPins = 7, kRails = 10, kLevels = 3;
static const uint8_t kPin[kPins] = {16, 17, 18, 19, 94, 95, 96};
static const Rail kRail[kRails] = {{"smpi4", 852},   {"smpc2", 852},  {"smpc3", 976},  {"smpc1", 1256}, {"smpc6", 1856},
                                   {"ldob15", 1800}, {"ldoc3", 1200}, {"ldoi1", 880}, {"ldoi3", 1200}, {"clka1", 0}};
static const uint32_t kPoweredUp = 1u << 16;
static const Switch kPcieSwitch = {1u << 0, kPoweredUp}, kPhySwitch = {1u << 3, kPoweredUp};

static inline Reading reading(const uint32_t words[3])
{
    return {words[0] & 0x1fff, words[1] & 1, words[2] & 7};
}

static inline bool atVoltage(const Rail &rail, const Reading &read)
{
    return rail.millivolts && read.millivolts >= rail.millivolts;
}

static inline bool switchOn(const Switch &gate, uint32_t collapse, uint32_t status)
{
    return !(collapse & gate.vote) && status != UINT32_MAX && (status & gate.status);
}

}
