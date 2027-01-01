// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/task.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include "FrameRuns.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "NativeLegacyRequest.h"
#pragma clang diagnostic pop
#include "Rows.h"

using namespace tb321fu;

extern "C" void flush_dcache64(addr64_t addr, unsigned count, int phys);
extern "C" uint32_t native_tb321fu_tasks_page(uint64_t at);
extern "C" int native_tb321fu_tasks_bind(int cpu);
extern "C" uint32_t native_tb321fu_tasks_mhz(void);
extern "C" void native_tb321fu_mark_row(const char *row);
extern "C" unsigned native_tb321fu_scroll_reads(void);
extern "C" void native_tb321fu_frames_prepare(void);
extern "C" void native_tb321fu_frames_ask(const char *name, int timed);
extern "C" void native_tb321fu_frames_tell(uint32_t ms, int last);
extern "C" bool native_tb321fu_frames_asked(void);
extern "C" void native_tb321fu_frames_look(const uint64_t (*frames)[3], unsigned count);

enum { kIdle, kAsked, kDone };
enum { kFrames = 4, kBuffers = 3, kRounds = 2, kNameBytes = 24 };
static const int kOrder[] = {7, 6, 5, 4, 3, 2}, kHome = 7;
static const uint32_t kCores = sizeof(kOrder) / sizeof(kOrder[0]), kTile = 256, kTileBytes = kTile * 8;
static const uint32_t kTimedBytes = 16u << 20, kUnread = UINT32_MAX;

struct Timed {
    uint32_t mhz, flush[kBuffers], read[kBuffers];
};

static uint32_t state;
static char askedName[kNameBytes];
static bool askedTimed;
static unsigned turn, looked;
static Runs found[kFrames], plain[2], timedRuns;
static IOBufferMemoryDescriptor *buffers[2];
static Timed times[kCores];
static uint32_t timedBytes, timedCount;
static volatile uint64_t mixed;

static uint32_t microseconds(uint64_t abstime)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(abstime, &ns);
    return static_cast<uint32_t>(ns / 1000);
}

static Runs runsAt(uint64_t at, uint64_t bytes)
{
    Runs runs = {};
    for (uint64_t offset = 0; offset < bytes; offset += PAGE_SIZE) {
        runsAdd(runs, (at + offset) / PAGE_SIZE, native_tb321fu_tasks_page(at + offset));
    }
    return runs;
}

unsigned native_tb321fu_scroll_reads(void)
{
    unsigned wanted = 0;
    return PE_parse_boot_argn("tb321fu-scroll-reads", &wanted, sizeof(wanted)) && wanted <= 2 ? wanted : 0;
}

void native_tb321fu_frames_prepare(void)
{
    static const IOOptionBits kBoth = kIODirectionInOut, kOneRun = kIOMemoryPhysicallyContiguous;
    static const IOOptionBits kinds[2] = {kBoth | kOneRun, kBoth};
    const vm_offset_t alignments[2] = {65536, static_cast<vm_offset_t>(PAGE_SIZE)};
    for (unsigned i = 0; i < 2; i++) {
        buffers[i] = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kinds[i], kTimedBytes,
                                                                 alignments[i]);
        if (!buffers[i]) {
            printf("tb321fu reads: no memory for buffer %u\n", i);
            continue;
        }
        memset(buffers[i]->getBytesNoCopy(), 0x3c, kTimedBytes);
    }
}

static uint64_t startOf(IOBufferMemoryDescriptor *buffer)
{
    return buffer ? reinterpret_cast<uint64_t>(buffer->getBytesNoCopy()) : 0;
}

static uint64_t readAll(uint64_t at, uint32_t bytes)
{
    uint64_t all = 0;
    for (uint32_t offset = 0; offset + kTileBytes <= bytes; offset += kTileBytes) {
        all ^= native_legacy_half_row_hash(reinterpret_cast<const uint64_t *>(at + offset), kTile);
    }
    return all;
}

static void timeOne(uint64_t at, uint32_t bytes, uint32_t &flush, uint32_t &read)
{
    flush = read = kUnread;
    for (unsigned round = 0; at && round < kRounds; round++) {
        const uint64_t begun = mach_absolute_time();
        flush_dcache64(at, bytes, false);
        const uint64_t flushed = mach_absolute_time();
        mixed = mixed ^ readAll(at, bytes);
        const uint32_t one = microseconds(flushed - begun), other = microseconds(mach_absolute_time() - flushed);
        flush = one < flush ? one : flush;
        read = other < read ? other : read;
    }
}

static void timeAll(const uint64_t (*frames)[3], unsigned count)
{
    unsigned newest = 0;
    for (unsigned i = 1; i < count; i++) {
        newest = frames[i][2] > frames[newest][2] ? i : newest;
    }
    const uint64_t frame = count ? frames[newest][0] : 0;
    timedCount = 0;
    timedBytes = !count || frames[newest][1] > kTimedBytes ? kTimedBytes : static_cast<uint32_t>(frames[newest][1]);
    timedRuns = runsAt(frame, frame ? timedBytes : 0);
    for (unsigned k = 0; k < 2; k++) {
        plain[k] = runsAt(startOf(buffers[k]), buffers[k] ? timedBytes : 0);
    }
    if (native_tb321fu_tasks_bind(kHome) != kHome) {
        return;
    }
    for (uint32_t i = 0; i < kCores; i++) {
        Timed &one = times[i];
        if (native_tb321fu_tasks_bind(kOrder[i]) != kOrder[i]) {
            memset(&one, 0xff, sizeof(one));
            continue;
        }
        timedCount++;
        native_tb321fu_tasks_mhz();
        for (unsigned k = 0; k < 2; k++) {
            timeOne(startOf(buffers[k]), timedBytes, one.flush[1 + k], one.read[1 + k]);
        }
        timeOne(frame, timedBytes, one.flush[0], one.read[0]);
        one.mhz = native_tb321fu_tasks_mhz();
    }
    native_tb321fu_tasks_bind(kHome);
}

bool native_tb321fu_frames_asked(void)
{
    return __atomic_load_n(&state, __ATOMIC_ACQUIRE) == kAsked;
}

void native_tb321fu_frames_look(const uint64_t (*frames)[3], unsigned count)
{
    if (turn < count && turn < kFrames) {
        found[turn] = runsAt(frames[turn][0], frames[turn][1]);
        turn++;
        return;
    }
    looked = turn;
    if (askedTimed) {
        timeAll(frames, count);
    }
    turn = 0;
    __atomic_store_n(&state, kDone, __ATOMIC_RELEASE);
}

void native_tb321fu_frames_ask(const char *name, int timed)
{
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != kIdle) {
        char row[RowBytes];
        snprintf(row, sizeof(row), "%.24s, frames not read, those of %.24s are still asked for", name, askedName);
        native_tb321fu_mark_row(row);
        return;
    }
    strlcpy(askedName, name, sizeof(askedName));
    askedTimed = timed != 0;
    __atomic_store_n(&state, kAsked, __ATOMIC_RELEASE);
}

static size_t runsText(char *text, size_t bytes, const char *name, const Runs &runs)
{
    return static_cast<size_t>(
        scnprintf(text, bytes, ", %s pages %u runs %u in 16 KiB %u 64 KiB %u absent %u gib %llx", name, runs.pages,
                  runs.runs, runs.fours, runs.sixteens, runs.absent, static_cast<unsigned long long>(runs.gibs)));
}

static void timesRows(void)
{
    char row[RowBytes];
    size_t used = static_cast<size_t>(scnprintf(row, sizeof(row), "%.24s, %u KiB each on %u cores", askedName,
                                                timedBytes / 1024, timedCount));
    used += runsText(row + used, sizeof(row) - used, "newest", timedRuns);
    used += runsText(row + used, sizeof(row) - used, "one run", plain[0]);
    runsText(row + used, sizeof(row) - used, "plain", plain[1]);
    native_tb321fu_mark_row(row);
    used = static_cast<size_t>(scnprintf(row, sizeof(row), "%.24s, core/mhz/flush/read us of the frame, of one run, "
                                         "of a plain buffer:", askedName));
    for (uint32_t i = 0; timedCount && i < kCores; i++) {
        const Timed &one = times[i];
        used += static_cast<size_t>(
            scnprintf(row + used, sizeof(row) - used, " %d/%d/%d/%d/%d/%d/%d/%d", kOrder[i], static_cast<int>(one.mhz),
                      static_cast<int>(one.flush[0]), static_cast<int>(one.read[0]), static_cast<int>(one.flush[1]),
                      static_cast<int>(one.read[1]), static_cast<int>(one.flush[2]), static_cast<int>(one.read[2])));
    }
    native_tb321fu_mark_row(row);
}

void native_tb321fu_frames_tell(uint32_t ms, int last)
{
    uint64_t end = 0;
    clock_interval_to_deadline(ms, kMillisecondScale, &end);
    uint32_t now = __atomic_load_n(&state, __ATOMIC_ACQUIRE);
    while (now == kAsked && ms && mach_absolute_time() < end) {
        IOSleep(10);
        now = __atomic_load_n(&state, __ATOMIC_ACQUIRE);
    }
    char row[RowBytes];
    if (now == kAsked && last) {
        snprintf(row, sizeof(row), "%.24s, frames not read, no copy since", askedName);
        native_tb321fu_mark_row(row);
    }
    if (now != kDone) {
        return;
    }
    size_t used = static_cast<size_t>(scnprintf(row, sizeof(row), "%.24s, frames kept %u", askedName, looked));
    for (unsigned i = 0; i < looked; i++) {
        used += runsText(row + used, sizeof(row) - used, i ? "next" : "first", found[i]);
    }
    native_tb321fu_mark_row(row);
    if (askedTimed) {
        timesRows();
    }
    __atomic_store_n(&state, kIdle, __ATOMIC_RELEASE);
}
