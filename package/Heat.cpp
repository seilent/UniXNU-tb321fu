// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include "Heat.h"
#include "Rows.h"
#include "gpu/Gpu.h"

using namespace tb321fu;

extern "C" void native_tb321fu_heat_map(void);
extern "C" void native_tb321fu_heat_report(void);
extern "C" void native_tb321fu_heat_read(int hottest[3], uint32_t *valid, uint32_t *count);
extern "C" int native_tb321fu_heat(void);
extern "C" int native_tb321fu_note(const char *text);
extern "C" int native_tb321fu_heat_row(char *row, size_t bytes);
extern "C" int native_tb321fu_clock_row(char *row, size_t bytes);
extern "C" void native_tb321fu_clocks_mark(const char *name);
extern "C" void native_tb321fu_mark_row(const char *row);
extern "C" unsigned native_tb321fu_scroll_reads(void);
extern "C" void native_tb321fu_tasks_cpu(int cpu, uint32_t ticks[3], uint32_t *idle_ms, uint64_t *visits);
extern "C" volatile uint32_t tb321fu_wdt_longest;
extern "C" uint32_t tb321fu_kernel_bypass, tb321fu_kernel_bypass_cores;

static const uint64_t kTsens = 0x0c228000;
static const uint32_t kTsensBytes = 0x3000, kStatus = 0xa0, kValid = 1u << 21, kGroups = 3;
static const int kNone = -9999, kHot = 900;
enum { kCpu, kGpu, kDdr };
static const char *const kNames[kGroups] = {"cpu", "gpu", "ddr"};
static const uint32_t kClockBytes = 0x1000, kEnable = 0x0, kRunning = 0x20, kControl = 0xb0, kTable = 0x100,
                      kVolts = 0x200, kVoted = 0x320, kRows = 40, kRowsLine = 8, kXoKhz = 19200, kFixedKhz = 300000;
static const uint64_t kL3 = 0x17d90000;
static const uint32_t kL3Vote = 0x90, kL3MostKhz = 2035200;
static const uint64_t kMemoryClock = 0x240ba000;
static const uint32_t kMemoryClockBytes = 0x1000, kMemoryPeriod = 0x50;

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
struct Domain {
    uint64_t base;
    uint8_t first, cores;
};

static constexpr Domain kDomains[kClockDomains] = {
    {0x17d91000, 0, 2}, {0x17d92000, 5, 2}, {0x17d93000, 7, 1}, {0x17d94000, 2, 3}};

static constexpr uint32_t place(uint32_t block, uint32_t sensor)
{
    return block << 8 | sensor;
}

static constexpr uint32_t coreOf(uint32_t at)
{
    const uint32_t sensor = at & 0xff;
    return at >> 8 == 0 ? 2 + (sensor - 5) / 2 : sensor <= 3 ? 7 : sensor - 4;
}

static constexpr uint32_t rowKhz(uint32_t row)
{
    return row >> 30 ? kXoKhz * (row & 0xff) : kFixedKhz;
}

static_assert(coreOf(place(0, 5)) == 2 && coreOf(place(0, 14)) == 6 && coreOf(place(1, 3)) == 7 &&
              coreOf(place(1, 4)) == 0 && coreOf(place(1, 5)) == 1, "the cores of the CPU sensors");
static_assert(rowKhz(0x40000000u | 164) == 3148800 && rowKhz(16) == 300000, "a table row's clock");
static_assert(sensors() == 24, "ten sensors of cores 2 to 6, five of cores 7, 0 and 1, eight GPU, one DDR");

static Window tsens, clocks[kClockDomains], l3;
static volatile bool mapped, clocked, l3Mapped;
static bool claimed;
static uint32_t tables[kClockDomains][kRows], plain[kClockDomains];

struct Peak {
    int heat;
    uint32_t group, place, second;
};

static constexpr uint64_t pack(const Peak &peak)
{
    return static_cast<uint64_t>(peak.heat) << 48 | static_cast<uint64_t>(peak.group) << 40 |
           static_cast<uint64_t>(peak.place) << 24 | (peak.second & 0xffffff);
}

static constexpr Peak unpack(uint64_t word)
{
    return {static_cast<int>(word >> 48), static_cast<uint32_t>(word >> 40 & 0xff),
            static_cast<uint32_t>(word >> 24 & 0xffff), static_cast<uint32_t>(word & 0xffffff)};
}

static constexpr Peak kKept = unpack(pack({978, kGpu, place(2, 8), 4000}));
static_assert(kKept.heat == 978 && kKept.group == kGpu && kKept.place == place(2, 8) && kKept.second == 4000,
              "a peak keeps its four parts");
static uint64_t peak, latest;

static uint32_t uptimeSeconds(void)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return static_cast<uint32_t>(ns / 1000000000);
}

static void keepPeak(const int hottest[kGroups], const uint32_t at[kGroups])
{
    const uint32_t group = hottest[kGpu] > hottest[kCpu] ? kGpu : kCpu;
    __atomic_store_n(&latest, static_cast<uint64_t>(static_cast<uint32_t>(hottest[kCpu])) << 32 |
                                  static_cast<uint32_t>(hottest[kGpu]), __ATOMIC_RELAXED);
    uint64_t kept = __atomic_load_n(&peak, __ATOMIC_RELAXED);
    if (hottest[group] <= unpack(kept).heat) {
        return;
    }
    const uint64_t now = pack({hottest[group], group, at[group], uptimeSeconds()});
    while (hottest[group] > unpack(kept).heat &&
           !__atomic_compare_exchange_n(&peak, &kept, now, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
}

static uint32_t readHeat(int hottest[kGroups], uint32_t at[kGroups])
{
    uint32_t valid = 0;
    for (uint32_t group = 0; group < kGroups; group++) {
        hottest[group] = kNone;
        at[group] = 0;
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
                    at[span.group] = place(span.block, sensor);
                }
            }
        }
    }
    keepPeak(hottest, at);
    return valid;
}

static uint32_t runningMhz(uint32_t domain)
{
    return kXoKhz * (mmioRead(clocks[domain], kRunning) & 0xff) / 1000;
}

static uint32_t votedMhz(uint32_t domain)
{
    const uint32_t cores = mmioRead(clocks[domain], kControl) & 1 ? kDomains[domain].cores : 1;
    uint32_t khz = 0;
    for (uint32_t core = 0; core < cores; core++) {
        const uint32_t row = mmioRead(clocks[domain], kVoted + 4 * core);
        const uint32_t voted = row < kRows ? tables[domain][row] : 0;
        khz = voted > khz ? voted : khz;
    }
    return khz / 1000;
}

static void busyShares(uint32_t idle[kClockCores], uint32_t ticks[kClockCores], uint32_t busy[kClockDomains])
{
    for (uint32_t domain = 0; domain < kClockDomains; domain++) {
        busy[domain] = 0;
        for (uint32_t core = kDomains[domain].first; core < kDomains[domain].first + kDomains[domain].cores; core++) {
            uint32_t now[3] = {}, idleMs = 0;
            uint64_t visits = 0;
            native_tb321fu_tasks_cpu(static_cast<int>(core), now, &idleMs, &visits);
            const uint32_t all = now[0] + now[1] + now[2], passed = all - ticks[core], rested = now[0] - idle[core];
            const uint32_t share = passed && rested < passed ? 100 - 100 * rested / passed : 0;
            busy[domain] = share > busy[domain] ? share : busy[domain];
            idle[core] = now[0];
            ticks[core] = all;
        }
    }
}

static void tableRead(uint32_t domain)
{
    uint32_t rows = 0, boost = 0;
    for (; rows < kRows; rows++) {
        const uint32_t row = mmioRead(clocks[domain], kTable + 4 * rows);
        if (rows && rowKhz(row) == tables[domain][rows - 1]) {
            break;
        }
        tables[domain][rows] = rowKhz(row);
        const bool lone = (row >> 16 & 7) == 1;
        boost += lone;
        plain[domain] = !lone && rowKhz(row) > plain[domain] ? rowKhz(row) : plain[domain];
    }
    printf("tb321fu clocks: domain %u cores %02x, enabled %u control %08x, table %u rows %u boost, %u to %u MHz\n",
           domain, ((1u << kDomains[domain].cores) - 1) << kDomains[domain].first,
           mmioRead(clocks[domain], kEnable) & 1, mmioRead(clocks[domain], kControl), rows, boost,
           tables[domain][0] / 1000, tables[domain][rows - 1] / 1000);
    for (uint32_t from = 0; from < rows; from += kRowsLine) {
        const uint32_t *row = &tables[domain][from];
        printf("tb321fu clocks: domain %u from row %u, %u %u %u %u %u %u %u %u MHz\n", domain, from, row[0] / 1000,
               row[1] / 1000, row[2] / 1000, row[3] / 1000, row[4] / 1000, row[5] / 1000, row[6] / 1000, row[7] / 1000);
    }
    char volts[32 + 5 * kRows];
    size_t used = static_cast<size_t>(snprintf(volts, sizeof(volts), "clocks domain %u, mV", domain));
    for (uint32_t row = 0; row < rows; row++) {
        used += static_cast<size_t>(snprintf(volts + used, sizeof(volts) - used, " %u",
                                             mmioRead(clocks[domain], kVolts + 4 * row) & 0xfff));
    }
    native_tb321fu_note(volts);
}

static bool raised(const char *argument)
{
    uint32_t wanted = 0;
    return PE_parse_boot_argn(argument, &wanted, sizeof(wanted)) && wanted == 1;
}

static uint32_t l3Mhz(void)
{
    return __atomic_load_n(&l3Mapped, __ATOMIC_ACQUIRE) ? kXoKhz * (mmioRead(l3, kRunning) & 0xff) / 1000 : 0;
}

static void l3Raise(void)
{
    const bool wanted = raised("tb321fu-l3");
    uint32_t table[kRows] = {}, rows = 0, top = 0;
    if (!mapWindow(l3, kL3, kClockBytes, wanted) || !(mmioRead(l3, kEnable) & 1)) {
        printf("tb321fu clocks: l3 not read\n");
        return;
    }
    for (; rows < kRows; rows++) {
        table[rows] = rowKhz(mmioRead(l3, kTable + 4 * rows));
        if (rows && table[rows] == table[rows - 1]) {
            break;
        }
        top = table[rows] <= kL3MostKhz && table[rows] > table[top] ? rows : top;
    }
    __atomic_store_n(&l3Mapped, true, __ATOMIC_RELEASE);
    const uint32_t before = mmioRead(l3, kL3Vote), from = l3Mhz();
    if (wanted && before < rows && table[before] < table[top]) {
        mmioWrite(l3, kL3Vote, top);
        barrier();
        IODelay(1000);
    }
    printf("tb321fu clocks: l3 vote %u of %u, now %u, running %u to %u MHz, table %u to %u MHz\n", before, rows,
           mmioRead(l3, kL3Vote), from, l3Mhz(), table[0] / 1000, table[rows - 1] / 1000);
}

static void smallCoresRaise(void)
{
    uint32_t top = 0;
    while (top + 1 < kRows && tables[0][top] < plain[0]) {
        top++;
    }
    const uint32_t before = votedMhz(0);
    const bool sound = (mmioRead(clocks[0], kEnable) & 1) && plain[0] && tables[0][top] == plain[0];
    const uint32_t cores = !sound ? 0 : mmioRead(clocks[0], kControl) & 1 ? kDomains[0].cores : 1;
    for (uint32_t core = 0; core < cores; core++) {
        const uint32_t row = mmioRead(clocks[0], kVoted + 4 * core);
        if (row < top && tables[0][row]) {
            mmioWrite(clocks[0], kVoted + 4 * core, top);
        }
    }
    barrier();
    printf("tb321fu clocks: cores 0 and 1 asked for %u MHz, now for %u\n", before, votedMhz(0));
}

static bool clocksReady(void)
{
    static bool tried;
    if (tried) {
        return clocked;
    }
    tried = true;
    bool ready = true;
    const bool small = raised("tb321fu-small-cores");
    for (uint32_t domain = 0; ready && domain < kClockDomains; domain++) {
        ready = mapWindow(clocks[domain], kDomains[domain].base, kClockBytes, small && !domain);
    }
    if (!ready) {
        printf("tb321fu clocks: not mapped\n");
        return false;
    }
    for (uint32_t domain = 0; domain < kClockDomains; domain++) {
        tableRead(domain);
    }
    if (small) {
        smallCoresRaise();
    }
    l3Raise();
    __atomic_store_n(&clocked, true, __ATOMIC_RELEASE);
    return true;
}

static void clocksReport(void)
{
    static uint32_t idle[kClockCores], ticks[kClockCores];
    if (!clocksReady()) {
        return;
    }
    uint32_t running[kClockDomains], voted[kClockDomains], busy[kClockDomains], ceiling[kClockDomains];
    busyShares(idle, ticks, busy);
    for (uint32_t domain = 0; domain < kClockDomains; domain++) {
        running[domain] = runningMhz(domain);
        voted[domain] = votedMhz(domain);
        const uint32_t most = plain[domain] / 1000;
        ceiling[domain] = most && voted[domain] > most ? most : voted[domain];
    }
    printf("tb321fu clocks: running %u %u %u %u voted %u %u %u %u MHz, busy %u %u %u %u, "
           "ceiling %u %u %u %u\n",
           running[0], running[1], running[2], running[3], voted[0], voted[1], voted[2], voted[3], busy[0], busy[1],
           busy[2], busy[3], ceiling[0], ceiling[1], ceiling[2], ceiling[3]);
}

void native_tb321fu_heat_map(void)
{
    if (__atomic_exchange_n(&claimed, true, __ATOMIC_ACQ_REL)) {
        return;
    }
    if (mapWindow(tsens, kTsens, kTsensBytes, false)) {
        __atomic_store_n(&mapped, true, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(&claimed, false, __ATOMIC_RELEASE);
    }
}

static const char *partName(const Peak &most)
{
    return most.group == kGpu ? "gpu" : "core";
}

static uint32_t partOf(const Peak &most)
{
    return most.group == kGpu ? most.place & 0xff : most.place ? coreOf(most.place) : 0;
}

int native_tb321fu_heat_row(char *row, size_t bytes)
{
    const uint64_t last = __atomic_load_n(&latest, __ATOMIC_RELAXED);
    const Peak most = unpack(__atomic_load_n(&peak, __ATOMIC_RELAXED));
    if (!last) {
        return 0;
    }
    snprintf(row, bytes, "[heat] cpu=%d gpu=%d most=%d of=%s%u at=%u over=%u", static_cast<int>(last >> 32),
             static_cast<int>(last), most.heat, partName(most), partOf(most), most.second, tb321fu_wdt_longest);
    return 1;
}

int native_tb321fu_clock_row(char *row, size_t bytes)
{
    unsigned load = 0;
    if (!__atomic_load_n(&clocked, __ATOMIC_ACQUIRE) || !PE_parse_boot_argn("tb321fu-load", &load, sizeof(load)) ||
        load != 1) {
        return 0;
    }
    uint32_t running[kClockDomains], asked[kClockDomains];
    for (uint32_t domain = 0; domain < kClockDomains; domain++) {
        running[domain] = runningMhz(domain);
        asked[domain] = votedMhz(domain);
    }
    snprintf(row, bytes, "[clock] running=%u %u %u %u asked=%u %u %u %u l3=%u", running[0], running[1], running[2],
             running[3], asked[0], asked[1], asked[2], asked[3], l3Mhz());
    return 1;
}

void native_tb321fu_clocks_mark(const char *name)
{
    static Window memory;
    static bool tried;
    char row[RowBytes];
    if (!__atomic_load_n(&clocked, __ATOMIC_ACQUIRE)) {
        snprintf(row, sizeof(row), "%.24s, clocks not read", name);
        native_tb321fu_mark_row(row);
        return;
    }
    const uint32_t running[kClockDomains] = {runningMhz(0), runningMhz(1), runningMhz(2), runningMhz(3)};
    const uint32_t cache = l3Mhz();
    const uint32_t vote = __atomic_load_n(&l3Mapped, __ATOMIC_ACQUIRE) ? mmioRead(l3, kL3Vote) : 0;
    snprintf(row, sizeof(row), "%.24s, clocks running %u %u %u %u MHz, l3 %u MHz row %u", name, running[0], running[1],
             running[2], running[3], cache, vote);
    native_tb321fu_mark_row(row);
    if (native_tb321fu_scroll_reads() != 2) {
        return;
    }
    if (!tried) {
        tried = true;
        printf("tb321fu clocks: the memory clock's period is read at %llx\n",
               static_cast<unsigned long long>(kMemoryClock + kMemoryPeriod));
        mapWindow(memory, kMemoryClock, kMemoryClockBytes, false);
    }
    if (memory.base) {
        const uint32_t picoseconds = mmioRead(memory, kMemoryPeriod);
        snprintf(row, sizeof(row), "%.24s, memory clock %u MHz, period %u ps", name,
                 picoseconds ? 1000000 / picoseconds : 0, picoseconds);
        native_tb321fu_mark_row(row);
    }
}

static void bypassReport(void)
{
    static bool told;
    if (told) {
        return;
    }
    told = true;
    char line[64];
    snprintf(line, sizeof(line), "kernel store bypass %s, set on cores %02x", tb321fu_kernel_bypass ? "on" : "off",
             __atomic_load_n(&tb321fu_kernel_bypass_cores, __ATOMIC_RELAXED));
    printf("tb321fu %s\n", line);
    native_tb321fu_note(line);
}

void native_tb321fu_heat_report(void)
{
    bypassReport();
    native_tb321fu_heat_map();
    if (!__atomic_load_n(&mapped, __ATOMIC_ACQUIRE)) {
        printf("tb321fu heat: not mapped\n");
        return;
    }
    int hottest[kGroups];
    uint32_t places[kGroups];
    const uint32_t valid = readHeat(hottest, places), at = places[kCpu];
    printf("tb321fu heat: cpu %d gpu %d ddr %d, valid %u of %u, hottest %u.%u of core %u\n", hottest[kCpu],
           hottest[kGpu], hottest[kDdr], valid, sensors(), at >> 8, at & 0xff, at ? coreOf(at) : 0);
    clocksReport();
}

int native_tb321fu_heat(void)
{
    if (!__atomic_load_n(&mapped, __ATOMIC_ACQUIRE)) {
        return kNone;
    }
    int hottest[kGroups];
    uint32_t at[kGroups];
    readHeat(hottest, at);
    if (hottest[kCpu] == kNone || hottest[kGpu] == kNone) {
        return kNone;
    }
    return hottest[kCpu] > hottest[kGpu] ? hottest[kCpu] : hottest[kGpu];
}

void native_tb321fu_heat_read(int hottest[3], uint32_t *valid, uint32_t *count)
{
    *count = sensors();
    if (__atomic_load_n(&mapped, __ATOMIC_ACQUIRE)) {
        uint32_t at[kGroups];
        *valid = readHeat(hottest, at);
        return;
    }
    *valid = 0;
    for (uint32_t group = 0; group < kGroups; group++) {
        hottest[group] = kNone;
    }
}

void tb321fu::heatWatch(HeatWatch &watch, bool start, int hottest[3])
{
    uint32_t at[kGroups] = {}, busy[kClockDomains], warmest = kCpu;
    for (uint32_t group = 0; group < kGroups; group++) {
        hottest[group] = kNone;
    }
    if (start) {
        watch = {{}, {}, {kNone, kNone, kNone}, 0, 0, 0, {}, {}, {}};
    }
    if (__atomic_load_n(&mapped, __ATOMIC_ACQUIRE)) {
        readHeat(hottest, at);
    }
    for (uint32_t group = 0; group < kGroups; group++) {
        warmest = hottest[group] > hottest[warmest] ? group : warmest;
    }
    watch.last = {hottest[warmest], kNames[warmest], at[warmest]};
    watch.first = start ? watch.last : watch.first;
    watch.reads++;
    watch.hot += hottest[kCpu] >= kHot || hottest[kGpu] >= kHot;
    watch.place = hottest[kCpu] > watch.most[kCpu] ? at[kCpu] : watch.place;
    for (uint32_t group = 0; group < kGroups; group++) {
        watch.most[group] = hottest[group] > watch.most[group] ? hottest[group] : watch.most[group];
    }
    busyShares(watch.idle, watch.ticks, busy);
    if (start || !__atomic_load_n(&clocked, __ATOMIC_ACQUIRE)) {
        return;
    }
    for (uint32_t domain = 0; domain < kClockDomains; domain++) {
        const uint32_t mhz = runningMhz(domain);
        if (busy[domain] >= 90 && (!watch.lowest[domain] || mhz < watch.lowest[domain])) {
            watch.lowest[domain] = mhz;
        }
    }
}
