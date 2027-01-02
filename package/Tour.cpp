// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include "Heat.h"
#include "Rows.h"
#include "gpu/Gpu.h"
#include "network/LinkRule.h"
#include "TourScript.h"

extern "C" volatile uint64_t native_legacy_half_rows[11], native_legacy_half_copies[13], native_legacy_copy_count;
extern "C" volatile uint64_t native_legacy_gpu_waits[3], native_legacy_maps[12], native_legacy_copy_sums[9];
extern "C" volatile uint64_t native_legacy_frame_gaps[8], native_legacy_begins[7], native_adreno_owner_time[4];
extern "C" volatile uint32_t native_legacy_swap_rejected_count;
extern "C" void native_tb321fu_copy_time(uint64_t *ticks, uint64_t *peak, int restart);
extern "C" void native_tb321fu_tasks_swap_times(uint64_t *thread, uint64_t *server, uint32_t cores[8], int *priority);
extern "C" void native_tb321fu_tasks_placed(uint64_t placed[6], int restart);
extern "C" int native_tb321fu_tasks_taken(uint64_t taken[4]);
extern "C" void native_tb321fu_tasks_bins(uint64_t bins[13]);
extern "C" void native_tb321fu_tasks_mark_ahead(void);
extern "C" void native_tb321fu_tasks_crowd(int open);
extern "C" void native_tb321fu_tasks_mark_lines(const char *name);
extern "C" void native_tb321fu_mark_row(const char *row);
extern "C" unsigned native_legacy_turn(void);
extern "C" uint32_t native_tb321fu_mark_row_read(uint32_t index, char *row, size_t bytes);
extern "C" void native_tb321fu_heat_read(int hottest[3], uint32_t *valid, uint32_t *sensors);
extern "C" void native_tb321fu_picture(const char *name);
extern "C" void native_tb321fu_tour_start(void);
extern "C" uint32_t native_tb321fu_tour_touch(uint32_t now, uint16_t *x, uint16_t *y);
extern "C" bool native_tb321fu_tour_framed(void);
extern "C" uint32_t native_tb321fu_touch_reports(void);
extern "C" int native_tb321fu_tour_size(int *value, int set);
extern "C" int native_tb321fu_note(const char *text);
extern "C" void native_wifi_settings_read(uint32_t which);
extern "C" void native_tb321fu_tasks_held(const char *when);
extern "C" void native_tb321fu_tasks_slow_watch(uint32_t ms);
extern "C" void native_tb321fu_tasks_slow_rows(const char *name);
extern "C" void native_tb321fu_clocks_mark(const char *name);
extern "C" unsigned native_tb321fu_scroll_reads(void);
extern "C" void native_tb321fu_frames_prepare(void);
extern "C" void native_tb321fu_frames_ask(const char *name, int timed);
extern "C" void native_tb321fu_frames_tell(uint32_t ms, int last);
extern "C" int native_tb321fu_tour_window(const char *text);
extern "C" {
volatile uint32_t native_tb321fu_mark_open;
extern char (*native_tb321fu_rows)[RowBytes];
}

static const char *const kScripts[] = {"tour/tour.txt", "tour/kept.txt", "tour/restart.txt", "tour/shutdown.txt",
                                       "tour/safari.txt", "tour/load.txt"};
static const char *const kWideScript = "tour/wide.txt";
static const char *scriptName;
static volatile bool scriptSized;
static bool sizeFirst, earlyTouches;
static const uint32_t kScriptMode = 0644, kScriptBytes = 4096, kAddonMs = 300000;
static const uint32_t kHeldEarlyMs = 62000, kHeldMs = 100000;
static const uint32_t kSlowWatchMs = 3000, kFramesLastMs = 3000, kTimedMs = 4500;
static const char *const kSlowMark = "scroll-a";
static bool scrollReads;
static const int kHot = 900, kCut = 1000, kNoHeat = -9999;
static_assert(kHot < tour::kEarlyHot && tour::kEarlyHot < kCut);

struct Counts {
    uint64_t time, frames, rows, copier, convert, flush, waited, thread, server, gpu, gaps[8], placed[6],
        taken[4], bins[13], maps[12], sums[9], begins[7], panel[9];
    uint32_t rejected, reports, cores[8], buffers;
    int priority, takes;
};

extern "C" uint32_t native_tb321fu_panel_times(uint64_t (&times)[9]);

static uint32_t markRowCount, noteCount;

static tour::Script script;
static const tour::Step *touching;
static tour::Window window;
static_assert(sizeof(window) == sizeof(uint64_t), "the window's place is read at once");

static uint32_t microseconds(uint64_t abstime)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(abstime, &ns);
    return static_cast<uint32_t>(ns / 1000);
}

static uint32_t milliseconds(uint64_t abstime)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(abstime, &ns);
    return static_cast<uint32_t>(ns / 1000000);
}

static uint32_t uptimeMs(void)
{
    return milliseconds(mach_absolute_time());
}

static void countsRead(Counts &counts, bool restart, uint32_t &peak)
{
    uint64_t ticks = 0, longest = 0;
    native_tb321fu_copy_time(&ticks, &longest, restart);
    peak = milliseconds(longest);
    counts.time = mach_absolute_time();
    counts.frames = native_legacy_copy_count;
    counts.rows = native_legacy_half_rows[0];
    counts.copier = native_legacy_half_rows[5] + ticks + native_legacy_half_rows[8];
    counts.convert = native_legacy_half_rows[9];
    counts.flush = native_legacy_half_rows[7];
    counts.waited = native_legacy_half_copies[5] + native_legacy_gpu_waits[1];
    counts.gpu = native_adreno_owner_time[1];
    counts.rejected = native_legacy_swap_rejected_count;
    counts.reports = native_tb321fu_touch_reports();
    for (unsigned index = 0; index < 8; index++) {
        counts.gaps[index] = native_legacy_frame_gaps[index];
    }
    for (unsigned index = 0; index < 12; index++) {
        counts.maps[index] = native_legacy_maps[index];
    }
    for (unsigned index = 0; index < 9; index++) {
        counts.sums[index] = native_legacy_copy_sums[index];
    }
    if (restart) {
        native_legacy_begins[6] = 0;
    }
    for (unsigned index = 0; index < 7; index++) {
        counts.begins[index] = native_legacy_begins[index];
    }
    counts.buffers = native_tb321fu_panel_times(counts.panel);
    native_tb321fu_tasks_swap_times(&counts.thread, &counts.server, counts.cores, &counts.priority);
    native_tb321fu_tasks_placed(counts.placed, restart);
    counts.takes = native_tb321fu_tasks_taken(counts.taken);
    native_tb321fu_tasks_bins(counts.bins);
}

static void markLines(const char *name, const Counts &from, const Counts &to, uint32_t peak,
                      const tb321fu::HeatWatch &watch)
{
    printf("tb321fu mark: %.24s, over %u ms, frames %u rows %llu copier %u convert %u flush %u waited %u ms, "
           "longest copy %u, swap thread %u windowserver %u ms, gpu %llu ms, rejected %u\n", name,
           milliseconds(to.time - from.time), static_cast<uint32_t>(to.frames - from.frames),
           static_cast<unsigned long long>(to.rows - from.rows), milliseconds(to.copier - from.copier),
           milliseconds(to.convert - from.convert), milliseconds(to.flush - from.flush),
           milliseconds(to.waited - from.waited), peak, milliseconds(to.thread - from.thread),
           milliseconds(to.server - from.server), static_cast<unsigned long long>((to.gpu - from.gpu) / 1000),
           to.rejected - from.rejected);
    uint32_t gaps[8], cores[8];
    for (unsigned index = 0; index < 8; index++) {
        gaps[index] = static_cast<uint32_t>(to.gaps[index] - from.gaps[index]);
        cores[index] = to.cores[index] - from.cores[index];
    }
    printf("tb321fu mark: %.24s, gaps under 17 %u 25 %u 34 %u 50 %u 67 %u 100 %u 200 %u over %u, "
           "swap cores %u %u %u %u %u %u %u %u, priority %d\n", name, gaps[0], gaps[1], gaps[2], gaps[3], gaps[4],
           gaps[5], gaps[6], gaps[7], cores[0], cores[1], cores[2], cores[3], cores[4], cores[5], cores[6], cores[7],
           to.priority);
    printf("tb321fu mark: %.24s, on chosen %u, wake %u us longest %u us, signals over 1 ms %u 10 ms %u longest %u us\n",
           name, static_cast<uint32_t>(to.placed[0] - from.placed[0]), microseconds(to.placed[1] - from.placed[1]),
           microseconds(to.placed[2]), static_cast<uint32_t>(to.placed[3] - from.placed[3]),
           static_cast<uint32_t>(to.placed[4] - from.placed[4]), microseconds(to.placed[5]));
    int hottest[3];
    uint32_t valid = 0, sensors = 0;
    native_tb321fu_heat_read(hottest, &valid, &sensors);
    printf("tb321fu mark: %.24s, heat cpu %d gpu %d ddr %d, valid %u of %u, most cpu %d gpu %d at %u.%u, reads %u over "
           "%d %u, lowest running %u %u %u %u MHz\n", name, hottest[0], hottest[1], hottest[2], valid, sensors,
           watch.most[0], watch.most[1], watch.place >> 8, watch.place & 0xff, watch.reads, kHot, watch.hot,
           watch.lowest[0], watch.lowest[1], watch.lowest[2], watch.lowest[3]);
    uint32_t frames[4], spent[4], submits[4];
    for (unsigned index = 0; index < 4; index++) {
        frames[index] = static_cast<uint32_t>(to.bins[index] - from.bins[index]);
        const uint32_t share = frames[index] ? frames[index] : 1;
        spent[index] = microseconds(to.bins[4 + index] - from.bins[4 + index]) / share;
        submits[index] = static_cast<uint32_t>((to.bins[8 + index] - from.bins[8 + index]) * 10 / share);
    }
    printf("tb321fu mark: %.24s, frames 0 %u 1 %u 2 %u more %u periods of 60 Hz after the last, swap thread %u %u %u "
           "%u us, submits %u %u %u %u tenths, unread %u, touch reports %u\n", name, frames[0], frames[1], frames[2],
           frames[3], spent[0], spent[1], spent[2], spent[3], submits[0], submits[1], submits[2], submits[3],
           static_cast<uint32_t>(to.bins[12] - from.bins[12]), to.reports - from.reports);
}

static void mapRows(const char *name, const Counts &from, const Counts &to)
{
    char row[RowBytes];
    uint32_t drops = 0;
    for (unsigned index = 2; index < 9; index++) {
        drops += static_cast<uint32_t>(to.maps[index] - from.maps[index]);
    }
    snprintf(row, sizeof(row), "%.24s, maps new %u used %u freed %u other drops %u", name,
             static_cast<uint32_t>(to.maps[0] - from.maps[0]), static_cast<uint32_t>(to.maps[9] - from.maps[9]),
             static_cast<uint32_t>(to.maps[1] - from.maps[1]), drops);
    native_tb321fu_mark_row(row);
    uint64_t sums[9];
    for (unsigned index = 0; index < 9; index++) {
        sums[index] = to.sums[index] - from.sums[index];
    }
    snprintf(row, sizeof(row), "%.24s, copies %u rows %u converted %u, whole %u flush %u hash %u convert %u checks %u "
             "map %u us", name, static_cast<uint32_t>(sums[0]), static_cast<uint32_t>(sums[1]),
             static_cast<uint32_t>(sums[2]), microseconds(sums[3]), microseconds(sums[4]), microseconds(sums[5]),
             microseconds(sums[6]), microseconds(sums[7]), microseconds(sums[8]));
    native_tb321fu_mark_row(row);
    uint32_t begins[6];
    for (unsigned index = 0; index < 6; index++) {
        begins[index] = static_cast<uint32_t>(to.begins[index] - from.begins[index]);
    }
    snprintf(row, sizeof(row), "%.24s, copies begun %u, 17 ms or more apart %u 18 %u 25 %u, late wakes %u mean %u "
             "worst %u us", name, begins[0], begins[1], begins[2], begins[3], begins[4],
             begins[4] ? begins[5] / begins[4] : 0, static_cast<uint32_t>(to.begins[6]));
    native_tb321fu_mark_row(row);
}

static void takenRow(const char *name, const Counts &from, const Counts &to)
{
    if (!to.takes) {
        return;
    }
    char row[RowBytes];
    uint32_t taken[4];
    for (unsigned index = 0; index < 4; index++) {
        taken[index] = static_cast<uint32_t>(to.taken[index] - from.taken[index]);
    }
    snprintf(row, sizeof(row), "%.24s, cores asked %u came %u elsewhere %u slice %u, swaps on cores 0 and 1 %u", name,
             taken[0], taken[1], taken[2], taken[3],
             to.cores[0] - from.cores[0] + to.cores[1] - from.cores[1]);
    native_tb321fu_mark_row(row);
}

static void panelRow(const char *name, const Counts &from, const Counts &to)
{
    if (!to.buffers) {
        return;
    }
    char row[RowBytes];
    uint64_t panel[9];
    for (unsigned index = 0; index < 9; index++) {
        panel[index] = to.panel[index] - from.panel[index];
    }
    const uint64_t copies = to.sums[0] - from.sums[0], rows = to.sums[2] - from.sums[2];
    snprintf(row, sizeof(row), "%.24s, panel buffers %u, copies %u before the latch %u, rows a copy %u, waits for the "
             "latch %u of %u us, for the turn %u of %u us, refreshes to 2 %u 3 %u more %u", name, to.buffers,
             static_cast<uint32_t>(panel[0]), static_cast<uint32_t>(panel[1]),
             static_cast<uint32_t>(copies ? rows / copies : 0), static_cast<uint32_t>(panel[2]),
             microseconds(panel[3]), static_cast<uint32_t>(panel[4]), microseconds(panel[5]),
             static_cast<uint32_t>(panel[6]), static_cast<uint32_t>(panel[7]), static_cast<uint32_t>(panel[8]));
    native_tb321fu_mark_row(row);
}

static void heatRow(const char *name, const tb321fu::HeatWatch &watch)
{
    char row[RowBytes];
    const tb321fu::HeatPoint &first = watch.first, &last = watch.last;
    snprintf(row, sizeof(row), "%.24s, hottest start %s %u.%u %d end %s %u.%u %d, most cpu %d gpu %d, reads %u over "
             "%d %u", name, first.group, first.place >> 8, first.place & 0xff, first.heat, last.group,
             last.place >> 8, last.place & 0xff, last.heat, watch.most[0], watch.most[1], watch.reads, kHot, watch.hot);
    native_tb321fu_mark_row(row);
}

static bool coolEnough(const char *step, int limit)
{
    int hottest[3];
    uint32_t valid = 0, sensors = 0;
    native_tb321fu_heat_read(hottest, &valid, &sensors);
    if (hottest[0] == kNoHeat || hottest[1] == kNoHeat) {
        printf("tb321fu tour: skipped %.24s, no heat\n", step);
        return false;
    }
    if (hottest[0] >= limit || hottest[1] >= limit) {
        printf("tb321fu tour: skipped %.24s, cpu %d gpu %d\n", step, hottest[0], hottest[1]);
        return false;
    }
    return true;
}

static void sleepUntil(uint32_t at)
{
    for (uint32_t now = uptimeMs(); now < at; now = uptimeMs()) {
        IOSleep(at - now > 1000 ? 1000 : at - now);
    }
}

static void touchCut(void)
{
    const tour::Step *cut = __atomic_exchange_n(&touching, static_cast<const tour::Step *>(nullptr), __ATOMIC_ACQ_REL);
    if (cut && tour::movesAt(*cut, uptimeMs())) {
        tour::Window unknown = {0, 0, 1, 1};
        __atomic_store(&window, &unknown, __ATOMIC_RELEASE);
        printf("tb321fu tour: window not known after a cut drag\n");
    }
}

static void markWait(const tour::Step &mark, uint32_t end, tb321fu::HeatWatch &watch)
{
    for (bool open = true; open; open = uptimeMs() < end) {
        const uint32_t now = uptimeMs();
        if (now < end) {
            IOSleep(end - now > 1000 ? 1000 : end - now);
        }
        int hottest[3];
        tb321fu::heatWatch(watch, false, hottest);
        if (hottest[0] >= kCut || hottest[1] >= kCut) {
            touchCut();
            printf("tb321fu tour: cut %.24s at %u ms, cpu %d gpu %d\n", mark.name, uptimeMs(), hottest[0], hottest[1]);
            return;
        }
    }
}

static void touchStep(const tour::Step &step)
{
    char name[tour::kNameBytes];
    snprintf(name, sizeof(name), "%s-%u", step.kind == tour::kTap ? "tap" : "drag", step.at);
    const bool blind = sizeFirst && !__atomic_load_n(&scriptSized, __ATOMIC_ACQUIRE);
    if (blind && !tour::isLastCornerTap(script, step)) {
        printf("tb321fu tour: skipped %.24s, display size not set\n", name);
        return;
    }
    if (!coolEnough(name, tour::touchLimit(step, earlyTouches, kHot))) {
        return;
    }
    if (uptimeMs() - step.at >= step.length / 2) {
        printf("tb321fu tour: skipped %.24s, late\n", name);
        return;
    }
    const tour::Step *touch = &step;
    if (step.inside) {
        static tour::Step aimed[2];
        static unsigned turns;
        tour::Window place;
        __atomic_load(&window, &place, __ATOMIC_ACQUIRE);
        tour::Step &next = aimed[turns % 2];
        if (!tour::aim(step, place, native_legacy_turn() != 0, next)) {
            printf("tb321fu tour: skipped %.24s, not in the window at %d %d, %d by %d\n", name, place.x, place.y,
                   place.width, place.height);
            return;
        }
        turns++;
        touch = &next;
    }
    if (blind) {
        printf("tb321fu tour: %.24s in the top left corner, display size not set\n", name);
    }
    __atomic_store_n(&touching, touch, __ATOMIC_RELEASE);
    printf("tb321fu tour: %.24s at %u ms\n", name, uptimeMs());
}

static bool scriptRead(void)
{
    uint8_t *text = nullptr;
    uint32_t bytes = 0;
    const char *fault = nullptr;
    while ((fault = tb321fu::addonText(scriptName, strlen(scriptName) + 1, kScriptMode, kScriptBytes, text, bytes)) &&
           strcmp(fault, "no addon") == 0 && uptimeMs() < kAddonMs) {
        IOSleep(1000);
    }
    if (fault) {
        printf("tb321fu tour: not started (%.32s)\n", fault);
        return false;
    }
    fault = tour::scriptParse(reinterpret_cast<const char *>(text), bytes, script, native_legacy_turn() != 0);
    IOFreeData(text, kScriptBytes);
    if (fault) {
        printf("tb321fu tour: not started (line %u, %.40s)\n", script.line, fault);
        return false;
    }
    printf("tb321fu tour: %u steps of %u bytes, the first at %u ms\n", script.count, bytes, script.steps[0].at);
    return true;
}

static void markAhead(unsigned index, const tour::Step *&walked)
{
    const uint32_t at = script.steps[index].at;
    while (index < script.count && script.steps[index].at == at && script.steps[index].kind != tour::kMark) {
        index++;
    }
    if (index == script.count || script.steps[index].at != at || walked == &script.steps[index]) {
        return;
    }
    sleepUntil(at > 1000 ? at - 1000 : 0);
    native_tb321fu_tasks_mark_ahead();
    walked = &script.steps[index];
}

static void marksRead(const char *name, unsigned next)
{
    if (!scrollReads) {
        return;
    }
    if (tour::wordIs(name, kSlowMark)) {
        native_tb321fu_tasks_slow_rows(name);
    }
    native_tb321fu_frames_tell(0, 0);
    native_tb321fu_frames_ask(name, next == script.count || script.steps[next].at >= uptimeMs() + kTimedMs);
}

static void tourMain(void *, wait_result_t)
{
    if (!scriptRead()) {
        thread_terminate(current_thread());
        return;
    }
    static Counts from, to;
    const tour::Step *mark = nullptr, *walked = nullptr;
    static tb321fu::HeatWatch watch;
    uint32_t markEnd = 0, peak = 0;
    unsigned next = scriptName == kWideScript ? tour::firstStep(script, earlyTouches) : 0;
    if (next) {
        printf("tb321fu tour: %u early steps left out\n", next);
    }
    while (next < script.count || mark) {
        const bool closing = mark && (next == script.count || markEnd <= script.steps[next].at);
        if (closing) {
            markWait(*mark, markEnd, watch);
            countsRead(to, false, peak);
            native_tb321fu_tasks_crowd(0);
            __atomic_store_n(&native_tb321fu_mark_open, 0, __ATOMIC_RELEASE);
            if (scrollReads) {
                native_tb321fu_clocks_mark(mark->name);
            }
            markLines(mark->name, from, to, peak, watch);
            mapRows(mark->name, from, to);
            takenRow(mark->name, from, to);
            panelRow(mark->name, from, to);
            heatRow(mark->name, watch);
            native_tb321fu_tasks_mark_lines(mark->name);
            marksRead(mark->name, next);
            mark = nullptr;
            continue;
        }
        if (!mark) {
            markAhead(next, walked);
        }
        const tour::Step &step = script.steps[next++];
        const uint32_t now = uptimeMs();
        if (scrollReads) {
            native_tb321fu_frames_tell(step.at > now ? step.at - now : 0, 0);
        }
        sleepUntil(step.at);
        if (step.kind == tour::kPicture) {
            native_tb321fu_picture(step.name);
        } else if (step.kind == tour::kMark) {
            mark = &step;
            markEnd = step.at + step.length;
            __atomic_store_n(&native_tb321fu_mark_open, 1, __ATOMIC_RELEASE);
            int hottest[3];
            tb321fu::heatWatch(watch, true, hottest);
            countsRead(from, true, peak);
            native_tb321fu_tasks_crowd(1);
            if (scrollReads && tour::wordIs(step.name, kSlowMark)) {
                native_tb321fu_tasks_slow_watch(kSlowWatchMs);
            }
        } else {
            touchStep(step);
        }
    }
    if (scrollReads) {
        native_tb321fu_frames_tell(kFramesLastMs, 1);
    }
    printf("tb321fu tour: done at %u ms\n", uptimeMs());
    thread_terminate(current_thread());
}

static void heldMain(void *, wait_result_t)
{
    sleepUntil(kHeldEarlyMs);
    native_tb321fu_tasks_held(" at 62 s");
    sleepUntil(kHeldMs);
    native_tb321fu_tasks_held("");
    thread_terminate(current_thread());
}

void native_tb321fu_mark_row(const char *row)
{
    const uint32_t count = markRowCount;
    if (native_tb321fu_rows) {
        strlcpy(native_tb321fu_rows[count % MarkRows], row, RowBytes);
        __atomic_store_n(&markRowCount, count + 1, __ATOMIC_RELEASE);
    }
    printf("tb321fu mark: %s\n", row);
}

uint32_t native_tb321fu_mark_row_read(uint32_t index, char *row, size_t bytes)
{
    const uint32_t count = __atomic_load_n(&markRowCount, __ATOMIC_ACQUIRE), kept = count < MarkRows ? count : MarkRows;
    const uint32_t noted = __atomic_load_n(&noteCount, __ATOMIC_ACQUIRE);
    const uint32_t all = kept + (noted < NoteRows ? noted : NoteRows), at = all ? index % all : 0;
    if (at < kept) {
        snprintf(row, bytes, "[mark] %s", native_tb321fu_rows[(count - kept + at) % MarkRows]);
    } else if (all) {
        snprintf(row, bytes, "[note] %s", native_tb321fu_rows[MarkRows + at - kept]);
    }
    return all;
}

static const struct {
    const char *text;
    uint32_t which;
} kSettings[] = {{"once, updates read: ", network::kUpdatesRead}, {"once, assistants read: ", network::kSwitchesRead}};

int native_tb321fu_note(const char *text)
{
    if (!text[0]) {
        return EINVAL;
    }
    for (const auto &setting : kSettings) {
        if (!strncmp(text, setting.text, strlen(setting.text))) {
            native_wifi_settings_read(setting.which);
        }
    }
    if (!native_tb321fu_rows) {
        printf("tb321fu note: %s\n", text);
        return ENOMEM;
    }
    const uint32_t at = __atomic_fetch_add(&noteCount, 1, __ATOMIC_ACQ_REL);
    if (at >= NoteRows) {
        return ENOSPC;
    }
    strlcpy(native_tb321fu_rows[MarkRows + at], text, RowBytes);
    printf("tb321fu note: %s\n", text);
    return 0;
}

int native_tb321fu_tour_size(int *value, int set)
{
    if (!set) {
        *value = __atomic_load_n(&scriptSized, __ATOMIC_ACQUIRE);
        return 0;
    }
    if (!sizeFirst) {
        return EPERM;
    }
    if (*value != 0 && *value != 1) {
        return EINVAL;
    }
    __atomic_store_n(&scriptSized, *value == 1, __ATOMIC_RELEASE);
    printf("tb321fu tour: display size set %d at %u ms\n", *value, uptimeMs());
    return 0;
}

int native_tb321fu_tour_window(const char *text)
{
    if (!sizeFirst) {
        return EPERM;
    }
    tour::Window place;
    if (!tour::windowParse(text, static_cast<uint32_t>(strlen(text)), place)) {
        return EINVAL;
    }
    __atomic_store(&window, &place, __ATOMIC_RELEASE);
    printf("tb321fu tour: window at %d %d, %d by %d, at %u ms\n", place.x, place.y, place.width, place.height,
           uptimeMs());
    return 0;
}

uint32_t native_tb321fu_tour_touch(uint32_t now, uint16_t *x, uint16_t *y)
{
    const tour::Step *step = __atomic_load_n(&touching, __ATOMIC_ACQUIRE);
    return step && tour::touchPlace(*step, now, *x, *y) ? tour::touchEvery(*step) : 0;
}

bool native_tb321fu_tour_framed(void)
{
    const tour::Step *step = __atomic_load_n(&touching, __ATOMIC_ACQUIRE);
    return step && step->framed;
}

void native_tb321fu_tour_start(void)
{
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("tb321fu-tour", &enabled, sizeof(enabled)) || enabled < 1 || enabled > 6) {
        return;
    }
    if (enabled == 5 && !native_legacy_turn()) {
        printf("tb321fu tour: not started (%.32s)\n", "script 5 needs fb-turn");
        return;
    }
    sizeFirst = enabled > 1;
    unsigned early = 0;
    earlyTouches = enabled == 3 && native_legacy_turn() &&
                   PE_parse_boot_argn("tb321fu-tour-early", &early, sizeof(early)) && early == 1;
    scrollReads = native_tb321fu_scroll_reads() != 0;
    if (scrollReads) {
        native_tb321fu_frames_prepare();
    }
    scriptName = enabled == 3 && native_legacy_turn() ? kWideScript : kScripts[enabled - 1];
    thread_t thread = nullptr, held = nullptr;
    if (kernel_thread_start(heldMain, nullptr, &held) == KERN_SUCCESS) {
        thread_deallocate(held);
    } else {
        printf("tb321fu tour: no thread for the waits\n");
    }
    const kern_return_t status = kernel_thread_start(tourMain, nullptr, &thread);
    if (status != KERN_SUCCESS) {
        printf("tb321fu tour: not started (no thread, %d)\n", status);
        return;
    }
    thread_deallocate(thread);
}
