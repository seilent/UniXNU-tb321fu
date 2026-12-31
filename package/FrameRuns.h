// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

namespace tb321fu {

struct Runs {
    uint32_t pages, absent, runs, fours, sixteens, last;
    uint64_t gibs;
    bool four, sixteen;
};

static constexpr bool groupGoesOn(bool whole, uint64_t place, uint32_t page, bool next, uint32_t size)
{
    return place % size ? whole && next : page && page % size == 0;
}

static constexpr void runsAdd(Runs &runs, uint64_t place, uint32_t page)
{
    const bool next = page && runs.last && page == runs.last + 1;
    runs.pages++;
    runs.absent += page ? 0 : 1;
    runs.runs += page && !next ? 1 : 0;
    runs.four = groupGoesOn(runs.four, place, page, next, 4);
    runs.sixteen = groupGoesOn(runs.sixteen, place, page, next, 16);
    runs.fours += runs.four && place % 4 == 3 ? 4 : 0;
    runs.sixteens += runs.sixteen && place % 16 == 15 ? 16 : 0;
    runs.gibs |= page ? uint64_t(1) << (page >> 18 & 63) : 0;
    runs.last = page;
}

static constexpr Runs runsOf(uint64_t place, const uint32_t *pages, uint32_t count)
{
    Runs runs = {};
    for (uint32_t i = 0; i < count; i++) {
        runsAdd(runs, place + i, pages[i]);
    }
    return runs;
}

static constexpr Runs runsFrom(uint64_t place, uint32_t page, uint32_t count)
{
    Runs runs = {};
    for (uint32_t i = 0; i < count; i++) {
        runsAdd(runs, place + i, page + i);
    }
    return runs;
}

static constexpr uint32_t kMixed[12] = {0x80000, 0x80001, 0x80002, 0x80003, 0x80005, 0x80006, 0x80007, 0x80008,
                                        0, 0x100001, 0x100002, 0x100003};
static_assert(runsOf(4, kMixed, 12).pages == 12 && runsOf(4, kMixed, 12).absent == 1 &&
              runsOf(4, kMixed, 12).runs == 3 && runsOf(4, kMixed, 12).fours == 4 &&
              runsOf(4, kMixed, 12).sixteens == 0 && runsOf(4, kMixed, 12).gibs == (1u << 2 | 1u << 4),
              "runs, whole groups of four and the GiB of a list of pages");
static_assert(runsOf(5, kMixed, 4).fours == 0 && runsOf(5, kMixed, 4).runs == 1,
              "a group has to begin at the same place");
static_assert(runsFrom(32, 0x80010, 48).runs == 1 && runsFrom(32, 0x80010, 48).sixteens == 48 &&
              runsFrom(32, 0x80014, 48).sixteens == 0 && runsFrom(32, 0x80014, 48).fours == 48 &&
              runsFrom(32, 0x80010, 47).sixteens == 32, "whole groups of sixteen");

}
