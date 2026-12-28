// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include "Heat.h"
#include "gpu/Gpu.h"

using namespace tb321fu;

extern "C" void native_tb321fu_heat_map(void);
extern "C" void native_tb321fu_heat_report(void);
extern "C" void native_tb321fu_heat_read(int hottest[3], uint32_t *valid, uint32_t *count);
extern "C" int native_tb321fu_heat(void);
extern "C" int native_tb321fu_l3_raise(void);
extern "C" uint32_t native_tb321fu_l3_mhz(void);
extern "C" void native_tb321fu_tasks_cpu(int cpu, uint32_t ticks[3], uint32_t *idle_ms, uint64_t *visits);

static const uint64_t kTsens = 0x0c228000;
static const uint32_t kTsensBytes = 0x3000, kStatus = 0xa0, kValid = 1u << 21, kGroups = 3;
static const int kNone = -9999, kHot = 900;
enum { kCpu, kGpu, kDdr };
static const uint32_t kClockBytes = 0x1000, kEnable = 0x0, kRunning = 0x20, kControl = 0xb0, kTable = 0x100,
                      kVoted = 0x320, kRows = 40, kRowsLine = 8, kXoKhz = 19200, kFixedKhz = 300000;

static const uint64_t kL3 = 0x17d90000;
static const uint32_t kL3Vote = 0x90, kL3MostKhz = 2035200, kL3RaiseMs = 240000;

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
static uint32_t l3Table[kRows], l3Rows;
static volatile bool l3Mapped;
static volatile bool mapped, clocked;
static bool claimed;
static uint32_t tables[kClockDomains][kRows], plain[kClockDomains];

static uint32_t readHeat(int hottest[kGroups], uint32_t &at)
{
    uint32_t valid = 0;
    at = 0;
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
                    at = span.group == kCpu ? place(span.block, sensor) : at;
                }
            }
        }
    }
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
}

static bool l3Raised(void)
{
    uint32_t wanted = 0;
    return PE_parse_boot_argn("tb321fu-l3", &wanted, sizeof(wanted)) && wanted == 1;
}

static bool l3Wanted(void)
{
    uint32_t wanted = 0;
    return l3Raised() || (PE_parse_boot_argn("tb321fu-memory", &wanted, sizeof(wanted)) && wanted == 1);
}

static void l3Report(void)
{
    if (!l3Wanted()) {
        return;
    }
    if (!__atomic_load_n(&l3Mapped, __ATOMIC_ACQUIRE)) {
        printf("tb321fu clocks: l3 not read\n");
        return;
    }
    const uint32_t vote = mmioRead(l3, kL3Vote), state = mmioRead(l3, kVoted);
    printf("tb321fu clocks: l3 running %u MHz, vote %u of %u, state %u, table %u to %u MHz\n", native_tb321fu_l3_mhz(),
           vote, l3Rows, state, l3Table[0] / 1000, l3Table[l3Rows - 1] / 1000);
}

static void l3Read(void)
{
    if (!l3Wanted() || !mapWindow(l3, kL3, kClockBytes, l3Raised()) || !(mmioRead(l3, kEnable) & 1)) {
        return;
    }
    for (; l3Rows < kRows; l3Rows++) {
        l3Table[l3Rows] = rowKhz(mmioRead(l3, kTable + 4 * l3Rows));
        if (l3Rows && l3Table[l3Rows] == l3Table[l3Rows - 1]) {
            break;
        }
    }
    __atomic_store_n(&l3Mapped, true, __ATOMIC_RELEASE);
}

static bool clocksReady(void)
{
    static bool tried;
    if (tried) {
        return clocked;
    }
    tried = true;
    bool ready = true;
    for (uint32_t domain = 0; ready && domain < kClockDomains; domain++) {
        ready = mapWindow(clocks[domain], kDomains[domain].base, kClockBytes, false);
    }
    if (!ready) {
        printf("tb321fu clocks: not mapped\n");
        return false;
    }
    for (uint32_t domain = 0; domain < kClockDomains; domain++) {
        tableRead(domain);
    }
    l3Read();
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
    l3Report();
}

uint32_t native_tb321fu_l3_mhz(void)
{
    return __atomic_load_n(&l3Mapped, __ATOMIC_ACQUIRE) ? kXoKhz * (mmioRead(l3, kRunning) & 0xff) / 1000 : 0;
}

int native_tb321fu_l3_raise(void)
{
    static bool done;
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    if (done || !l3Raised() || ns < kL3RaiseMs * 1000000ull || !__atomic_load_n(&l3Mapped, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    done = true;
    uint32_t top = 0;
    for (uint32_t row = 0; row < l3Rows; row++) {
        top = l3Table[row] <= kL3MostKhz ? row : top;
    }
    const uint32_t before = mmioRead(l3, kL3Vote), from = native_tb321fu_l3_mhz();
    if (before < l3Rows && l3Table[before] >= l3Table[top]) {
        printf("tb321fu clocks: l3 vote %u stands at the top, %u MHz\n", before, from);
        return 0;
    }
    mmioWrite(l3, kL3Vote, top);
    barrier();
    IODelay(1000);
    printf("tb321fu clocks: l3 vote %u to %u, reads %u, running %u to %u MHz\n", before, top, mmioRead(l3, kL3Vote),
           from, native_tb321fu_l3_mhz());
    return 1;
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

void native_tb321fu_heat_report(void)
{
    native_tb321fu_heat_map();
    if (!__atomic_load_n(&mapped, __ATOMIC_ACQUIRE)) {
        printf("tb321fu heat: not mapped\n");
        return;
    }
    int hottest[kGroups];
    uint32_t at = 0;
    const uint32_t valid = readHeat(hottest, at);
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
    uint32_t at = 0;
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
        uint32_t at = 0;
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
    uint32_t at = 0, busy[kClockDomains];
    for (uint32_t group = 0; group < kGroups; group++) {
        hottest[group] = kNone;
    }
    if (start) {
        watch = {{kNone, kNone, kNone}, 0, 0, 0, {}, {}, {}};
    }
    if (__atomic_load_n(&mapped, __ATOMIC_ACQUIRE)) {
        readHeat(hottest, at);
    }
    watch.reads++;
    watch.hot += hottest[kCpu] >= kHot || hottest[kGpu] >= kHot;
    watch.place = hottest[kCpu] > watch.most[kCpu] ? at : watch.place;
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
