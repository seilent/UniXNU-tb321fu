// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IORegistryEntry.h>
#include <kern/clock.h>
#include <kern/debug.h>
#include <kern/thread.h>
#include <libkern/c++/OSData.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include "PanelWords.h"
#include "gpu/Gpu.h"

using namespace tb321fu;

extern "C" volatile uint64_t native_tb321fu_panel[4];
extern "C" void native_tb321fu_panel_start(IOMemoryMap *mapping, uint32_t width, uint32_t height);
extern "C" void native_tb321fu_panel_report(void);
extern "C" void native_tb321fu_panel_stop(void);
extern "C" bool native_legacy_panel_two(void);
extern "C" volatile void *native_legacy_panel_begin(volatile void *boot, unsigned *buffer, const volatile bool *ending);
extern "C" void native_legacy_panel_show(const volatile bool *ending);
extern "C" bool native_legacy_panel_due(void);
extern "C" void native_legacy_panel_compare(const void *made, const volatile void *panel, uint64_t length,
                                            uint64_t rowBytes);
extern "C" uint32_t native_tb321fu_panel_times(uint64_t (&times)[9]);
extern "C" void flush_dcache64(addr64_t addr, unsigned count, int phys);
extern "C" boolean_t pmap_valid_address(uint64_t addr);
extern "C" bool ml_memory_probe(vm_offset_t va);

static const uint64_t kDisplay = 0x0ae01000, kBusClocks = 0x00124000, kDisplayClocks = 0x0af08000, kSmmu = 0x15000000;
static const uint32_t kDisplayBytes = 0x8f000, kClockBytes = 0x4000, kSmmuBytes = 0x100000;
static const uint32_t kBusClock = 0x3004, kPower = 0x1000, kRegisterClock = 0xa4, kCoreClock = 0xc;
static const uint32_t kWidth = 1600, kHeight = 2560, kPixelBytes = 4, kPageBytes = 0x1000;
static const uint64_t kColors = 0x00ffffff00ffffffULL;
static const uint32_t kLateMs = 50, kHashMs = 60000, kSignMs = 2, kSteadyMs = 40, kSpread = 5, kFollow = 8,
                      kTries = 5, kStaleLines = 8;

static Window display, busClocks, displayClocks, smmu, half, third;
static panel::Reads reads;
static panel::Wanted wanted;
static panel::Plan plan;
static panel::Signs signs;
static IOLock *sleeper;
static uint64_t buffers[panel::kBuffers], grants, shownTime, longestWait, longestLatch, waits, switches;
static uint64_t spread[kSpread];
static uint64_t looks[2], wrong[2], copies, comparedAt, compared, uncompared, stale, compareTime, held, longestHold;
static uint64_t edges, copiesBegun, ahead, waitTime, holdTime;
static uint32_t asked, used = 2, leaving = 1, signsBefore[panel::kLinks];
static bool signsOn;
static uint32_t flip, span, shown, single, target, shownAt, firstAt, stay, lastLine, lines, refreshUs, compare,
    faultWord, eventsWord;
static bool two, pending, signing, hashed, stopped;

static uint32_t linkRead(uint32_t link, uint32_t offset)
{
    return mmioRead(display, panel::kLink + link * panel::kLinkStep + offset);
}

static void linkWrite(uint32_t link, uint32_t offset, uint32_t value)
{
    mmioWrite(display, panel::kLink + link * panel::kLinkStep + offset, value);
}

static uint64_t microseconds(uint64_t abstime)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(abstime, &ns);
    return ns / 1000;
}

static uint64_t uptimeMs(void)
{
    return microseconds(mach_absolute_time()) / 1000;
}

static unsigned argument(const char *name)
{
    unsigned value = 0;
    PE_parse_boot_argn(name, &value, sizeof(value));
    return value;
}

static uint64_t hashOf(uint64_t address)
{
    const volatile uint64_t *words = reinterpret_cast<const volatile uint64_t *>(address);
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (uint32_t i = 0; i < wanted.bytes / sizeof(*words); i++) {
        hash = (hash ^ words[i]) * 0x100000001b3ULL;
    }
    return hash;
}

static void pipesRead(void)
{
    for (uint32_t i = 0; i < panel::kPipes; i++) {
        panel::Pipe &pipe = reads.pipe[i];
        const uint32_t base = panel::kPipe[i];
        pipe.source = mmioRead(display, base + panel::kSource);
        pipe.second = mmioRead(display, base + panel::kSecond);
        pipe.stride = mmioRead(display, base + panel::kStride);
        pipe.format = mmioRead(display, base + panel::kFormat);
        pipe.size = mmioRead(display, base + panel::kSize);
        pipe.place = mmioRead(display, base + panel::kPlace);
        pipe.outSize = mmioRead(display, base + panel::kOutSize);
        pipe.outPlace = mmioRead(display, base + panel::kOutPlace);
        pipe.rects = mmioRead(display, base + panel::kRects);
        pipe.secondSize = mmioRead(display, base + panel::kSecondSize);
        pipe.secondPlace = mmioRead(display, base + panel::kSecondPlace);
        pipe.secondFormat = mmioRead(display, base + panel::kSecondFormat);
        pipe.reading = mmioRead(display, base + panel::kReading);
        pipe.secondReading = mmioRead(display, base + panel::kSecondReading);
        printf("tb321fu panel: pipe %05x, source %08x %08x stride %08x format %08x size %08x place %08x out %08x %08x "
               "rects %x, second %08x %08x %08x, reading %08x %08x\n", base, pipe.source, pipe.second, pipe.stride,
               pipe.format, pipe.size, pipe.place, pipe.outSize, pipe.outPlace, pipe.rects, pipe.secondSize,
               pipe.secondPlace, pipe.secondFormat, pipe.reading, pipe.secondReading);
    }
}

static void controlsRead(void)
{
    for (uint32_t i = 0; i < panel::kControls; i++) {
        panel::Control &control = reads.control[i];
        const uint32_t base = panel::kControl + i * panel::kControlStep;
        control.flush = mmioRead(display, base + panel::kFlush);
        control.links = mmioRead(display, base + panel::kLinksOn);
        control.fetch = mmioRead(display, base + panel::kFetchOn);
        printf("tb321fu panel: control %u, flush %08x links %08x fetch %08x\n", i, control.flush, control.links,
               control.fetch);
        for (uint32_t mixer = 0; mixer < panel::kMixers; mixer++) {
            uint32_t (&stage)[panel::kStages] = control.stage[mixer];
            for (uint32_t word = 0; word < panel::kStages; word++) {
                stage[word] = mmioRead(display, base + panel::stageWord(mixer, word));
            }
            printf("tb321fu panel: control %u mixer %u, stages %08x %08x %08x %08x %08x\n", i, mixer, stage[0],
                   stage[1], stage[2], stage[3], stage[4]);
        }
    }
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        panel::Link &link = reads.link[i];
        link.config = linkRead(i, panel::kConfig);
        link.across = linkRead(i, panel::kAcross);
        link.down = linkRead(i, panel::kDown);
        link.counting = linkRead(i, panel::kCounting);
        link.running = linkRead(i, panel::kRunning);
        link.fetchFrom = linkRead(i, panel::kFetchFrom);
        link.first = linkRead(i, panel::kFirst);
        link.end = linkRead(i, panel::kEnd);
        printf("tb321fu panel: link %u, config %08x across %08x down %08x counting %x running %x, picture %u to %u "
               "fetch from %u, frame %u line %u, signature control %08x\n", i + 1, link.config, link.across,
               link.down, link.counting, link.running, link.first, link.end, link.fetchFrom,
               linkRead(i, panel::kFrames), linkRead(i, panel::kLine), linkRead(i, panel::kSignControl));
    }
    eventsWord = mmioRead(display, panel::kEvents);
    printf("tb321fu panel: events %08x\n", eventsWord);
}

static uint32_t bankWord(uint32_t offset)
{
    const uint32_t pages = 1u << (((mmioRead(smmu, 0x24) >> 28) & 7) + 1);
    return (pages + (reads.bank.route & 0xff)) * 0x1000 + offset;
}

static bool bankRead(void)
{
    panel::Bank &bank = reads.bank;
    const uint32_t identity = mmioRead(smmu, 0x20), second = mmioRead(smmu, 0x24), slots = identity & 0xff;
    for (uint32_t i = 0; i < slots && !bank.found; i++) {
        const uint32_t match = mmioRead(smmu, 0x800 + 4 * i);
        if (match & panel::kValid && !((match ^ panel::kStream) & 0x7fff & ~(match >> 16))) {
            bank.found = true;
            bank.slot = i;
            bank.match = match;
            bank.route = mmioRead(smmu, 0xc00 + 4 * i);
        }
    }
    if (bank.found && (second >> 31 || bankWord(0x1000) > kSmmuBytes)) {
        printf("tb321fu panel: bank of another layout, %08x %08x\n", identity, second);
        return false;
    }
    if (bank.found && !((bank.route >> 16) & 3)) {
        bank.attributes = mmioRead(smmu, 0x1000 + 4 * (bank.route & 0xff));
        bank.control = mmioRead(smmu, bankWord(0));
        bank.faults = mmioRead(smmu, bankWord(kCbFsr));
    }
    faultWord = bank.faults;
    printf("tb321fu panel: stream %x, found %u slot %u, match %08x route %08x, bank attributes %08x control %08x "
           "faults %08x, identity %08x %08x\n", panel::kStream, bank.found, bank.slot, bank.match, bank.route,
           bank.attributes, bank.control, bank.faults, identity, second);
    return true;
}

static uint64_t refreshPlace(uint64_t *when)
{
    uint32_t frame, line;
    do {
        frame = linkRead(0, panel::kFrames);
        line = linkRead(0, panel::kLine);
        *when = mach_absolute_time();
    } while (frame != linkRead(0, panel::kFrames));
    return (uint64_t)frame * lines + line;
}

static void countersRead(uint32_t (&frames)[panel::kLinks])
{
    uint32_t line[panel::kLinks];
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        frames[i] = linkRead(i, panel::kFrames);
        line[i] = linkRead(i, panel::kLine);
    }
    IODelay(1000);
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        reads.link[i].moves = reads.link[i].moves || linkRead(i, panel::kLine) != line[i];
    }
    printf("tb321fu panel: links at frame %u %u line %u %u\n", frames[0], frames[1], line[0], line[1]);
}

static void rateRead(void)
{
    uint32_t before[panel::kLinks] = {}, after[panel::kLinks] = {};
    countersRead(before);
    const uint32_t across = reads.link[0].across >> 16;
    lines = across ? reads.link[0].down / across : 0;
    uint64_t begun = 0, ended = 0;
    const uint64_t first = refreshPlace(&begun);
    reads.half[0] = hashOf(buffers[1]);
    reads.third[0] = wanted.third ? hashOf(buffers[2]) : 0;
    IOSleep(1000);
    reads.half[1] = hashOf(buffers[1]);
    reads.third[1] = wanted.third ? hashOf(buffers[2]) : 0;
    const uint64_t last = refreshPlace(&ended), passed = microseconds(ended - begun);
    countersRead(after);
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        reads.link[i].passed = after[i] - before[i];
    }
    if (lines && passed && last > first) {
        reads.milliHertz = (uint32_t)((last - first) * 1000000000ULL / (passed * lines));
        refreshUs = reads.milliHertz ? 1000000000U / reads.milliHertz : 0;
    }
    stay = panel::stayFor(reads.milliHertz);
    lastLine = panel::lastLine(reads.link);
    printf("tb321fu panel: %u lines a refresh, %u mHz over %llu us, links passed %u %u refreshes, lines move %u %u, "
           "last line %u, free half %016llx then %016llx\n", lines, reads.milliHertz, (unsigned long long)passed,
           reads.link[0].passed, reads.link[1].passed, reads.link[0].moves, reads.link[1].moves, lastLine,
           (unsigned long long)reads.half[0], (unsigned long long)reads.half[1]);
}

static bool readAll(void)
{
    if (!mapWindow(busClocks, kBusClocks, kClockBytes, false) ||
        !mapWindow(displayClocks, kDisplayClocks, kClockBytes, false) || !mapWindow(smmu, kSmmu, kSmmuBytes, false)) {
        printf("tb321fu panel: clocks or bank not mapped\n");
        return false;
    }
    const uint32_t bus = mmioRead(busClocks, kBusClock);
    printf("tb321fu panel: bus clock %08x\n", bus);
    if (!panel::busRuns(bus)) {
        return false;
    }
    const uint32_t power = mmioRead(displayClocks, kPower), registers = mmioRead(displayClocks, kRegisterClock);
    const uint32_t core = mmioRead(displayClocks, kCoreClock);
    printf("tb321fu panel: power %08x, register clock %08x core clock %08x\n", power, registers, core);
    if (!panel::clocksRun(bus, power, registers, core)) {
        printf("tb321fu panel: a display clock or its power is off, the display is not read\n");
        return false;
    }
    if (!bankRead() || !mapWindow(display, kDisplay, kDisplayBytes, flip == 2)) {
        printf("tb321fu panel: display not read\n");
        return false;
    }
    pipesRead();
    controlsRead();
    rateRead();
    return true;
}

static void mapTell(const char *which, uint64_t address)
{
    uint64_t masks, par;
    __asm__ volatile("mrs %0, daif\n\tmsr daifset, #3\n\tat s1e1r, %2\n\tisb\n\tmrs %1, par_el1\n\tmsr daif, %0"
                     : "=&r"(masks), "=&r"(par) : "r"(address) : "memory");
    printf("tb321fu panel: %s buffer map, par %llx, attribute %02x\n", which, (unsigned long long)par,
           (uint32_t)(par >> 56));
}

static bool halfMap(uint64_t physical)
{
    const bool writable = flip == 2;
    half.descriptor = IOMemoryDescriptor::withPhysicalAddress(physical, wanted.bytes,
                                                              writable ? kIODirectionInOut : kIODirectionIn);
    half.map = half.descriptor ? half.descriptor->map(kIOMapWriteCombineCache | (writable ? 0 : kIOMapReadOnly))
                               : nullptr;
    buffers[1] = half.map ? half.map->getVirtualAddress() : 0;
    if (!buffers[1] || (buffers[1] & 7) || half.map->getLength() != wanted.bytes) {
        return false;
    }
    (void)*reinterpret_cast<const volatile uint64_t *>(buffers[1]);
    mapTell("second", buffers[1]);
    return true;
}

static bool runsRead(IORegistryEntry *chosen, const char *name, panel::Run (&runs)[panel::kRuns], uint32_t &count)
{
    const OSData *table = OSDynamicCast(OSData, chosen->getProperty(name));
    count = 0;
    if (!table) {
        return true;
    }
    if (table->getLength() > sizeof(runs) || table->getLength() % sizeof(runs[0])) {
        return false;
    }
    count = table->getLength() / sizeof(runs[0]);
    memcpy(runs, table->getBytesNoCopy(), table->getLength());
    return true;
}

static panel::Claim thirdFind(void)
{
    panel::Run runs[panel::kRuns] = {}, kept[panel::kRuns] = {};
    uint32_t count = 0, keptCount = 0;
    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    const bool read = !chosen || (runsRead(chosen, "darwinboot-memory-outside", runs, count) &&
                                  runsRead(chosen, "darwinboot-memory-outside-kept", kept, keptCount));
    OSSafeReleaseNULL(chosen);
    if (!read) {
        return {nullptr, "the table of free memory has another form", {0, 0}};
    }
    if (!count) {
        return {"no table of free memory", nullptr, {0, 0}};
    }
    panel::Claim claim = panel::claimRun(runs, count, kept, keptCount, wanted.bytes);
    for (uint32_t at = 0; !claim.absent && !claim.fault && at < wanted.bytes; at += kPageBytes) {
        if (pmap_valid_address((uint64_t)panel::kThird + at)) {
            claim = {nullptr, "the kernel holds a page of the place", {(uint64_t)panel::kThird + at, kPageBytes}};
        }
    }
    return claim;
}

static panel::Claim thirdTake(void)
{
    panel::Claim claim = thirdFind();
    if (claim.absent || claim.fault) {
        return claim;
    }
    third.descriptor = IOMemoryDescriptor::withPhysicalAddress(panel::kThird, wanted.bytes, kIODirectionInOut);
    third.map = third.descriptor ? third.descriptor->map(kIOMapWriteCombineCache) : nullptr;
    const uint64_t base = third.map ? third.map->getVirtualAddress() : 0;
    if (!base || (base & 7) || third.map->getLength() != wanted.bytes) {
        claim.fault = "the place is not mapped";
        return claim;
    }
    for (uint32_t at = 0; at < wanted.bytes; at += kPageBytes) {
        if (!ml_memory_probe(base + at)) {
            return {nullptr, "a page of the place refuses a read", {(uint64_t)panel::kThird + at, kPageBytes}};
        }
    }
    flush_dcache64(base, wanted.bytes, false);
    barrier();
    mapTell("third", base);
    buffers[2] = base;
    wanted.third = panel::kThird;
    return claim;
}

static void addressesWrite(uint32_t buffer)
{
    const uint32_t base = panel::baseOf(wanted, buffer);
    for (uint32_t i = 0; i < plan.count; i++) {
        mmioWrite(display, plan.registers[i].offset, base + plan.registers[i].add);
    }
    barrier();
}

static void sourcesWrite(uint32_t buffer)
{
    addressesWrite(buffer);
    mmioWrite(display, plan.flush, plan.mask);
    barrier();
}

static bool panelFree(void)
{
    const uint32_t flush = mmioRead(display, plan.flush);
    return panel::freed(flush, plan.mask, linkRead(0, panel::kFrames), shownAt);
}

static bool panelHolds(uint32_t buffer)
{
    for (uint32_t i = 0; i < plan.count; i++) {
        if (mmioRead(display, plan.registers[i].offset) == panel::baseOf(wanted, buffer) + plan.registers[i].add) {
            return true;
        }
    }
    return false;
}

static bool panelReads(uint32_t buffer)
{
    const uint32_t base = panel::baseOf(wanted, buffer);
    for (uint32_t i = 0; i < plan.count; i++) {
        const panel::Register &one = plan.registers[i];
        if (mmioRead(display, plan.reads ? one.reading : one.offset) == base + one.add) {
            return true;
        }
    }
    return false;
}

static void panelSleep(uint32_t us)
{
    uint64_t deadline = 0;
    clock_interval_to_deadline(us, kMicrosecondScale, &deadline);
    IOLockLock(sleeper);
    IOLockSleepDeadline(sleeper, &sleeper, deadline, THREAD_UNINT);
    IOLockUnlock(sleeper);
}

static bool panelStayed(void)
{
    return panel::stayed(linkRead(0, panel::kFrames), firstAt, stay) && linkRead(0, panel::kLine) < lastLine;
}

static bool panelTurn(void)
{
    const bool free = panelFree();
    return panel::turnCome(used, free, panelStayed());
}

static bool waitFor(bool (*done)(void), const char *what, const volatile bool *ending)
{
    const uint64_t begun = mach_absolute_time();
    uint64_t told = 0;
    while (!done()) {
        if (*ending) {
            return false;
        }
        const uint64_t late = microseconds(mach_absolute_time() - begun) / 1000;
        if (late >= kLateMs + 1000 * told) {
            told++;
            printf("tb321fu panel: the switch waits %llu ms %s, flush %08x frame %u of %u line %u running %x, "
                   "faults %08x\n", (unsigned long long)late, what, mmioRead(display, plan.flush),
                   linkRead(0, panel::kFrames), shownAt, linkRead(0, panel::kLine), linkRead(0, panel::kRunning),
                   mmioRead(smmu, bankWord(kCbFsr)));
        }
        panelSleep(panel::untilRefresh(linkRead(0, panel::kLine), lines, refreshUs));
    }
    return true;
}

static void show(uint32_t buffer)
{
    barrier();
    (void)*reinterpret_cast<const volatile uint64_t *>(buffers[buffer] + wanted.bytes - sizeof(uint64_t));
    const uint32_t frame = linkRead(0, panel::kFrames);
    leaving = buffer == shown ? leaving : shown;
    __atomic_store_n(&shown, buffer, __ATOMIC_RELAXED);
    shownTime = mach_absolute_time();
    pending = true;
    sourcesWrite(buffer);
    shownAt = linkRead(0, panel::kFrames);
    firstAt = shownAt + 1;
    edges += shownAt != frame;
    __atomic_store_n(&native_tb321fu_panel[0], buffers[buffer], __ATOMIC_RELEASE);
}

static bool signsStart(uint32_t (&before)[panel::kLinks])
{
    bool on = true;
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        before[i] = linkRead(i, panel::kSignControl);
        linkWrite(i, panel::kSignControl, panel::kSignClear);
        barrier();
        linkWrite(i, panel::kSignControl, panel::kSignRun);
        barrier();
        const uint32_t control = linkRead(i, panel::kSignControl);
        printf("tb321fu panel: signature control of link %u now %08x\n", i + 1, control);
        on = on && (control & panel::kSignOn);
    }
    return on;
}

static const char *signsEnd(void)
{
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        linkWrite(i, panel::kSignControl, signsBefore[i]);
    }
    signsOn = false;
    if (used != panel::kBuffers) {
        return nullptr;
    }
    barrier();
    IOSleep(kSteadyMs);
    const char *fault = nullptr;
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        const uint32_t control = linkRead(i, panel::kSignControl);
        printf("tb321fu panel: signature control of link %u back to %08x, reads %08x\n", i + 1, signsBefore[i],
               control);
        fault = (control ^ signsBefore[i]) & panel::kSignOn ? "the signature does not go back" : fault;
    }
    return fault;
}

static bool signsRead(uint32_t &frame, uint32_t (&sign)[panel::kLinks])
{
    frame = linkRead(0, panel::kFrames);
    if (!panel::signTime(linkRead(0, panel::kLine))) {
        return false;
    }
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        if (!(linkRead(i, panel::kSignControl) & panel::kSignReady)) {
            return false;
        }
        sign[i] = linkRead(i, panel::kSign);
    }
    return linkRead(0, panel::kFrames) == frame;
}

static bool signsWait(uint32_t &frame, uint32_t (&sign)[panel::kLinks])
{
    for (uint32_t i = 0; i < kLateMs; i++) {
        if (signsRead(frame, sign)) {
            return true;
        }
        IOSleep(1);
    }
    return false;
}

static void signsWatch(void *, wait_result_t)
{
    while (!__atomic_load_n(&stopped, __ATOMIC_ACQUIRE)) {
        uint32_t frame = 0, sign[panel::kLinks] = {};
        if (signsRead(frame, sign)) {
            panel::signStep(signs, frame, sign, __atomic_load_n(&grants, __ATOMIC_RELAXED),
                            __atomic_load_n(&single, __ATOMIC_RELAXED) != 0);
        }
        IOSleep(kSignMs);
    }
    thread_terminate(current_thread());
}

static bool switched(uint32_t buffer)
{
    show(buffer);
    for (uint32_t i = 0; i < kLateMs && !panelFree(); i++) {
        IOSleep(1);
    }
    pending = false;
    return panelFree();
}

static void follow(panel::Turn &turn)
{
    const uint32_t from = linkRead(0, panel::kFrames);
    for (uint32_t i = 0; i < 1000 && linkRead(0, panel::kFrames) - from <= kFollow; i++) {
        uint32_t frame = 0, sign[panel::kLinks] = {};
        if (signsRead(frame, sign)) {
            panel::turnStep(turn, frame, sign);
        }
        IODelay(200);
    }
}

static const char *followed(uint32_t buffer, uint32_t changes, uint32_t (&sign)[panel::kLinks])
{
    panel::Turn turn = {};
    if (!signsWait(turn.frame, turn.sign)) {
        return "no signature comes";
    }
    const uint32_t before[panel::kLinks] = {turn.sign[0], turn.sign[1]};
    if (changes) {
        show(buffer);
    }
    follow(turn);
    if (changes) {
        const bool free = panelFree();
        pending = false;
        if (!free) {
            return "the switch did not latch";
        }
    }
    if (!turn.refreshes) {
        return "no signature follows";
    }
    sign[0] = turn.sign[0];
    sign[1] = turn.sign[1];
    printf("tb321fu panel: signature %08x %08x then %08x %08x, buffer %u, changes %u %u at refresh %u %u of %u, "
           "missed %u\n", before[0], before[1], sign[0], sign[1], shown, turn.changes[0], turn.changes[1], turn.at[0],
           turn.at[1], turn.frame, turn.missed);
    return panel::turnFault(turn, changes);
}

static void markRow(uint32_t buffer)
{
    const uint64_t row = (uint64_t)(kHeight / 2) * wanted.stride;
    const volatile uint64_t *from = reinterpret_cast<const volatile uint64_t *>(buffers[0] + row);
    volatile uint64_t *to = reinterpret_cast<volatile uint64_t *>(buffers[buffer] + row);
    for (uint32_t i = 0; i < wanted.stride / sizeof(*from); i++) {
        to[i] = from[i] ^ kColors;
    }
    barrier();
}

static const char *signsFault(uint32_t (&still)[panel::kLinks], uint32_t (&before)[panel::kLinks])
{
    if (!signsStart(before)) {
        return "the signature control does not take the write";
    }
    IOSleep(kSteadyMs);
    const char *fault = nullptr;
    for (uint32_t i = 0; i < kTries; i++) {
        fault = followed(0, 0, still);
        if (!fault || strcmp(fault, "a refresh was missed")) {
            break;
        }
    }
    return fault;
}

static const char *panelSeen(const uint32_t (&still)[panel::kLinks], uint32_t buffer)
{
    uint32_t marked[panel::kLinks] = {}, back[panel::kLinks] = {};
    const char *fault = followed(buffer, 1, marked);
    if (!fault && (!panelReads(buffer) || panelReads(0))) {
        fault = "the panel reads another buffer";
    }
    if (!fault) {
        fault = followed(0, 1, back);
    }
    if (!fault && (back[0] != still[0] || back[1] != still[1])) {
        fault = "the first buffer looks different after the switch back";
    }
    return fault;
}

static void firstCopy(uint32_t buffer)
{
    const volatile uint64_t *from = reinterpret_cast<const volatile uint64_t *>(buffers[0]);
    volatile uint64_t *to = reinterpret_cast<volatile uint64_t *>(buffers[buffer]);
    for (uint32_t i = 0; i < wanted.bytes / sizeof(*from); i++) {
        to[i] = from[i];
    }
    barrier();
}

static const char *bufferFault(const uint32_t (&still)[panel::kLinks], uint32_t buffer)
{
    if (signing) {
        markRow(buffer);
        const char *fault = nullptr;
        for (uint32_t i = 0; i < kTries; i++) {
            fault = panelSeen(still, buffer);
            if (!fault || strcmp(fault, "a refresh was missed")) {
                break;
            }
            if (!switched(0)) {
                return "the switch did not latch";
            }
            IOSleep(kSteadyMs);
        }
        return fault;
    }
    if (!switched(buffer)) {
        return "the switch did not latch";
    }
    IOSleep(kSteadyMs);
    if (!panelReads(buffer) || panelReads(0)) {
        return "the panel reads another buffer";
    }
    return switched(0) ? nullptr : "the switch back did not latch";
}

static const char *rehearse(void)
{
    mmioWrite(display, panel::kEventsClear, panel::kLinkEvents);
    barrier();
    eventsWord = mmioRead(display, panel::kEvents);
    printf("tb321fu panel: events cleared, now %08x\n", eventsWord);
    if (!switched(0)) {
        return "the flush does not clear";
    }
    for (uint32_t buffer = 1; buffer < used; buffer++) {
        firstCopy(buffer);
    }
    const bool proof = signing;
    if (plan.reads) {
        addressesWrite(1);
        IOSleep(kSteadyMs);
        plan.reads = panelReads(0) && !panelReads(1);
        addressesWrite(0);
        printf("tb321fu panel: the address read %s before the flush\n", plan.reads ? "stays" : "changes");
    }
    const char *fault = nullptr;
    uint32_t still[panel::kLinks] = {};
    if (signing) {
        signsOn = true;
        fault = signsFault(still, signsBefore);
        if (fault) {
            printf("tb321fu panel: signature not usable, %s\n", fault);
            signsEnd();
            signing = false;
        }
    }
    if (proof && !signing && !plan.reads) {
        return "nothing shows what the panel reads";
    }
    if (used == panel::kBuffers && !signing) {
        return "no usable signature for three buffers";
    }
    for (uint32_t buffer = 1; buffer < used; buffer++) {
        fault = bufferFault(still, buffer);
        if (used == panel::kBuffers) {
            printf("tb321fu panel: buffer %u rehearsed, %s\n", buffer, fault ? fault : "the panel followed");
        }
        if (fault) {
            return fault;
        }
    }
    IOSleep(kSteadyMs);
    const uint32_t faults = mmioRead(smmu, bankWord(kCbFsr)), events = mmioRead(display, panel::kEvents);
    printf("tb321fu panel: rehearsed, faults %08x events %08x, a frame stays %u refreshes, last line %u of %u, "
           "address %s\n", faults, events, stay, lastLine, lines, plan.reads ? "read" : "not measured");
    if ((faults ^ faultWord) & kFsrFault) {
        return "the display's bank has a fault";
    }
    if (events & panel::kUnderruns) {
        return "a link ran dry";
    }
    return (linkRead(0, panel::kRunning) & linkRead(1, panel::kRunning) & 1) ? nullptr : "a link stopped";
}

static bool settle(const volatile bool *ending)
{
    if (!pending) {
        return true;
    }
    const uint64_t begun = mach_absolute_time();
    const bool slept = !panelFree();
    if (slept && !waitFor(panelFree, "to latch", ending)) {
        return false;
    }
    pending = false;
    if (slept) {
        const uint64_t now = mach_absolute_time();
        waits++;
        waitTime += now - begun;
        longestWait = now - begun > longestWait ? now - begun : longestWait;
        longestLatch = now - shownTime > longestLatch ? now - shownTime : longestLatch;
    }
    return true;
}

static void look(bool apart)
{
    const bool busy = apart ? panelHolds(target) : (mmioRead(display, plan.flush) & plan.mask) != 0;
    const bool bad = busy || panelReads(target);
    looks[single]++;
    wrong[single] += bad;
}

bool native_legacy_panel_two(void)
{
    return two;
}

volatile void *native_legacy_panel_begin(volatile void *boot, unsigned *buffer, const volatile bool *ending)
{
    *buffer = 0;
    if (!two) {
        return boot;
    }
    const bool apart = used == panel::kBuffers && !panel::oneBuffer((uint32_t)(uptimeMs() / 1000), span);
    if (!apart && !settle(ending)) {
        return nullptr;
    }
    const bool one = !apart && panel::oneBuffer((uint32_t)(uptimeMs() / 1000), span);
    __atomic_store_n(&single, one, __ATOMIC_RELAXED);
    target = one ? shown : panel::nextBuffer(used, shown, leaving);
    copiesBegun++;
    ahead += apart && pending && !panelFree();
    look(apart);
    if (one) {
        __atomic_fetch_add(&grants, 1, __ATOMIC_RELAXED);
    }
    *buffer = target;
    return reinterpret_cast<volatile void *>(buffers[target]);
}

void native_legacy_panel_show(const volatile bool *ending)
{
    if (!two || single) {
        return;
    }
    const uint64_t since = mach_absolute_time();
    bool (*const turn)(void) = used == panel::kBuffers ? panelTurn : panelStayed;
    if (!turn()) {
        if (!waitFor(turn, "for its turn", ending)) {
            return;
        }
        const uint64_t took = mach_absolute_time() - since;
        held++;
        holdTime += took;
        longestHold = took > longestHold ? took : longestHold;
    }
    look(false);
    const uint32_t last = shownAt;
    __atomic_fetch_add(&grants, 1, __ATOMIC_RELAXED);
    show(target);
    const uint32_t refreshes = shownAt - last;
    spread[refreshes && refreshes < kSpread ? refreshes - 1 : kSpread - 1]++;
    switches++;
}

bool native_legacy_panel_due(void)
{
    if (!two || !panel::compareDue(++copies - comparedAt, compare, target, compared, used)) {
        return false;
    }
    comparedAt = copies;
    return true;
}

void native_legacy_panel_compare(const void *made, const volatile void *panel, uint64_t length, uint64_t rowBytes)
{
    if (!made) {
        uncompared++;
        return;
    }
    const uint64_t begun = mach_absolute_time();
    const uint64_t rows = length / rowBytes, part = compared % panel::kParts, pairs = rowBytes / sizeof(uint64_t);
    const uint64_t from = part * rows / panel::kParts * pairs, end = (part + 1) * rows / panel::kParts * pairs;
    const uint64_t *want = static_cast<const uint64_t *>(made);
    const volatile uint64_t *have = static_cast<const volatile uint64_t *>(panel);
    uint64_t differ = 0, first = 0;
    for (uint64_t i = from; i < end; i++) {
        if ((have[i] ^ want[i]) & kColors) {
            first = differ ? first : i;
            differ++;
        }
    }
    compareTime += mach_absolute_time() - begun;
    compared++;
    if (differ && ++stale <= kStaleLines) {
        printf("tb321fu panel: stale, copy %llu, %llu pairs differ, first at row %llu place %llu, buffer %u\n",
               (unsigned long long)copies, (unsigned long long)differ,
               (unsigned long long)(first * sizeof(*want) / rowBytes),
               (unsigned long long)(first * sizeof(*want) % rowBytes / kPixelBytes), target);
    }
}

uint32_t native_tb321fu_panel_times(uint64_t (&times)[9])
{
    const uint64_t now[9] = {copiesBegun, ahead, waits, waitTime, held, holdTime, spread[0] + spread[1], spread[2],
                             spread[3] + spread[4]};
    memcpy(times, now, sizeof(times));
    return two && asked ? used : 0;
}

void native_tb321fu_panel_start(IOMemoryMap *mapping, uint32_t width, uint32_t height)
{
    flip = argument("fb-flip");
    if (!flip || display.base) {
        return;
    }
    const uint64_t first = mapping->getPhysicalAddress(), bytes = mapping->getLength();
    const char *fault = nullptr;
    panel::Claim claim = {};
    asked = flip == 2 ? argument("tb321fu-buffers") : 0;
    if (flip > 2) {
        fault = "no such value";
    } else if (width != kWidth || height != kHeight || bytes != (uint64_t)kWidth * kHeight * kPixelBytes ||
               first != panel::kRegion || 2 * bytes > panel::kRegionBytes) {
        fault = "another boot buffer";
    } else if (argument("fb-map") != 1 || !argument("fb-half-rate")) {
        fault = "fb-map=1 and fb-half-rate are not given";
    } else if (argument("dpu-scanout")) {
        fault = "dpu-scanout is given";
    }
    if (!fault) {
        wanted = {(uint32_t)first, (uint32_t)(first + bytes), (uint32_t)bytes, kWidth * kPixelBytes, kWidth,
                  kHeight, 0};
        buffers[0] = mapping->getVirtualAddress();
        sleeper = IOLockAlloc();
        if (!sleeper || !halfMap(wanted.other)) {
            fault = "the free half is not mapped";
        } else if (asked == panel::kBuffers && (claim = thirdTake()).fault) {
            fault = claim.fault;
        } else if (!readAll()) {
            fault = "the display is not read";
        } else {
            fault = panel::judge(reads, wanted, plan);
            if (!fault && wanted.third) {
                claim = panel::claimReads(reads, wanted);
                fault = claim.fault;
            }
        }
    }
    printf("tb321fu panel: fb-flip=%u, %s, pipes %03x flush %05x mask %08x sources %u, reading words %u\n", flip,
           fault ? fault : "as expected", plan.lit, plan.flush, plan.mask, plan.count, plan.reads);
    if (flip != 2) {
        return;
    }
    if (claim.fault) {
        panic("tb321fu panel: third buffer at %08x, %s, owner %llx %llx, hash %016llx then %016llx", panel::kThird,
              claim.fault, (unsigned long long)claim.owner.base, (unsigned long long)claim.owner.bytes,
              (unsigned long long)reads.third[0], (unsigned long long)reads.third[1]);
    }
    if (fault) {
        panic("tb321fu panel: fb-flip=2 refused, %s, fetch from %u %u", fault, reads.link[0].fetchFrom,
              reads.link[1].fetchFrom);
    }
    used = wanted.third ? panel::kBuffers : 2;
    if (asked) {
        printf("tb321fu panel: %u buffers, %u asked, third at %08x: %s, hash %016llx then %016llx\n", used, asked,
               panel::kThird, asked != panel::kBuffers ? "not asked" : claim.absent ? claim.absent : "free and cleaned",
               (unsigned long long)reads.third[0], (unsigned long long)reads.third[1]);
    }
    span = argument("fb-flip-one");
    compare = argument("fb-flip-compare");
    const bool watched = argument("fb-flip-sign") == 1;
    signing = watched || used == panel::kBuffers;
    fault = rehearse();
    signing = signing && (watched || used != panel::kBuffers);
    thread_t thread = nullptr;
    if (!fault && signing) {
        if (kernel_thread_start(signsWatch, nullptr, &thread) == KERN_SUCCESS) {
            thread_deallocate(thread);
        } else {
            fault = "no thread for the signature";
        }
    }
    if (signsOn && used == panel::kBuffers && (fault || !watched)) {
        const char *const stays = signsEnd();
        fault = fault ? fault : stays;
    }
    if (fault) {
        show(0);
        IOSleep(kLateMs);
        panic("tb321fu panel: rehearsal, %s", fault);
    }
    two = true;
}

void native_tb321fu_panel_stop(void)
{
    if (two && !stopped) {
        __atomic_store_n(&stopped, true, __ATOMIC_RELEASE);
        for (uint32_t i = 0; i < kLateMs && pending && !panelFree(); i++) {
            IOSleep(1);
        }
        printf("tb321fu panel: stopped, the first buffer %s\n", switched(0) ? "is back" : "did not latch");
    }
    __atomic_store_n(&native_tb321fu_panel[0], 0, __ATOMIC_RELEASE);
}

void native_tb321fu_panel_report(void)
{
    if (flip == 1 && display.base && !hashed && uptimeMs() >= kHashMs) {
        hashed = true;
        const uint64_t hash = hashOf(buffers[1]);
        printf("tb321fu panel: free half at %llu ms %016llx, unchanged %u\n", (unsigned long long)uptimeMs(),
               (unsigned long long)hash, hash == reads.half[0]);
    }
    if (!two || __atomic_load_n(&stopped, __ATOMIC_ACQUIRE)) {
        return;
    }
    printf("tb321fu panel: switches %u, refreshes a frame 1 %u 2 %u 3 %u 4 %u more %u\n", (uint32_t)switches,
           (uint32_t)spread[0], (uint32_t)spread[1], (uint32_t)spread[2], (uint32_t)spread[3], (uint32_t)spread[4]);
    if (used == panel::kBuffers && !span) {
        printf("tb321fu panel: latch not measured, held %u longest %u us, late flushes %u\n", (uint32_t)held,
               (uint32_t)microseconds(longestHold), (uint32_t)edges);
    } else {
        printf("tb321fu panel: waits %u longest %u us, latched after %u us at most, held %u longest %u us, late "
               "flushes %u\n", (uint32_t)waits, (uint32_t)microseconds(longestWait),
               (uint32_t)microseconds(longestLatch), (uint32_t)held, (uint32_t)microseconds(longestHold),
               (uint32_t)edges);
    }
    if (asked) {
        printf("tb321fu panel: %u buffers, copies %llu, begun before the latch %llu, waited for the latch %llu us, for "
               "the turn %llu us\n", used, (unsigned long long)copiesBegun, (unsigned long long)ahead,
               (unsigned long long)microseconds(waitTime), (unsigned long long)microseconds(holdTime));
    }
    const char *const several = used == panel::kBuffers ? "three" : "two";
    printf("tb321fu panel: writes into the shown buffer, %s buffers %llu of %llu looks, one buffer %llu of %llu, "
           "address %s\n", several,
           (unsigned long long)wrong[0], (unsigned long long)looks[0], (unsigned long long)wrong[1],
           (unsigned long long)looks[1],
           plan.reads ? "read" : used == panel::kBuffers ? "not measured, the looks prove nothing" : "not measured");
    if (signing) {
        printf("tb321fu panel: signature, refreshes %llu missed %llu pairs %llu changes %llu, "
               "without a switch %llu with %s buffers, %llu with one\n", (unsigned long long)signs.refreshes,
               (unsigned long long)signs.missed, (unsigned long long)signs.pairs, (unsigned long long)signs.changes,
               (unsigned long long)signs.loose[0], several, (unsigned long long)signs.loose[1]);
    } else {
        printf("tb321fu panel: signature, %s\n", argument("fb-flip-sign") == 1 ? "not usable" :
               used == panel::kBuffers ? "off after the rehearsal" : "off");
    }
    if (__atomic_load_n(&stopped, __ATOMIC_ACQUIRE)) {
        return;
    }
    const uint32_t events = mmioRead(display, panel::kEvents);
    printf("tb321fu panel: events %08x, ran dry %s, bank faults %08x\n", events,
           events & panel::kUnderruns ? "yes" : "no", mmioRead(smmu, bankWord(kCbFsr)));
    if (compare) {
        printf("tb321fu panel: stale copies %llu of %llu compared, not compared %llu, %llu us each\n",
               (unsigned long long)stale, (unsigned long long)compared, (unsigned long long)uncompared,
               (unsigned long long)(compared ? microseconds(compareTime) / compared : 0));
    } else {
        printf("tb321fu panel: stale copies, off\n");
    }
}
