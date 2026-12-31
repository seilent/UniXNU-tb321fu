// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <kern/debug.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include "PanelWords.h"
#include "gpu/Gpu.h"

using namespace tb321fu;

extern "C" volatile uint64_t native_tb321fu_panel[4];
extern "C" void native_tb321fu_panel_start(IOMemoryMap *mapping, uint32_t width, uint32_t height);
extern "C" void native_tb321fu_panel_report(void);
extern "C" void native_tb321fu_panel_stop(void);
extern "C" volatile void *native_legacy_panel_begin(volatile void *boot, unsigned *buffer);
extern "C" void native_legacy_panel_show(void);

static const uint64_t kDisplay = 0x0ae01000, kBusClocks = 0x00124000, kDisplayClocks = 0x0af08000, kSmmu = 0x15000000;
static const uint32_t kDisplayBytes = 0x8f000, kClockBytes = 0x4000, kSmmuBytes = 0x100000;
static const uint32_t kBusClock = 0x3004, kPower = 0x1000, kRegisterClock = 0xa4, kCoreClock = 0xc;
static const uint32_t kWidth = 1600, kHeight = 2560, kPixelBytes = 4;
static const uint32_t kLateMs = 50, kHashMs = 60000, kSignMs = 2, kSteadyMs = 40, kSpread = 5;

static Window display, busClocks, displayClocks, smmu, half;
static panel::Reads reads;
static panel::Wanted wanted;
static panel::Plan plan;
static panel::Signs signs;
static IOLock *sleeper;
static uint64_t buffers[2], grants, shownTime, longestWait, longestLatch, waits, switches, spread[kSpread];
static uint64_t looks[2], wrong[2];
static uint32_t flip, span, shown, single, target, shownAt, lines, refreshUs, faultWord, eventsWord;
static bool two, pending, signing, hashed, counts;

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
        printf("tb321fu panel: link %u, config %08x across %08x down %08x counting %x running %x, frame %u line %u, "
               "signature control %08x\n", i + 1, link.config, link.across, link.down, link.counting, link.running,
               linkRead(i, panel::kFrames), linkRead(i, panel::kLine), linkRead(i, panel::kSignControl));
    }
    eventsWord = mmioRead(display, panel::kEvents);
    printf("tb321fu panel: events %08x\n", eventsWord);
}

static void countersStart(void)
{
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        const uint32_t before = reads.link[i].counting;
        if ((before & panel::kCounts) != panel::kCounts) {
            linkWrite(i, panel::kCounting, panel::kCounts);
            barrier();
            IOSleep(kSteadyMs);
            reads.link[i].counting = linkRead(i, panel::kCounting);
            printf("tb321fu panel: link %u counters were off, %x, now %x\n", i + 1, before, reads.link[i].counting);
        }
    }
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

static void rateRead(void)
{
    const uint32_t across = reads.link[0].across >> 16;
    lines = across ? reads.link[0].down / across : 0;
    uint64_t begun = 0, ended = 0;
    const uint64_t first = refreshPlace(&begun);
    reads.half[0] = hashOf(buffers[1]);
    IOSleep(1000);
    reads.half[1] = hashOf(buffers[1]);
    const uint64_t last = refreshPlace(&ended), passed = microseconds(ended - begun);
    if (lines && passed && last > first) {
        reads.milliHertz = (uint32_t)((last - first) * 1000000000ULL / (passed * lines));
        refreshUs = reads.milliHertz ? 1000000000U / reads.milliHertz : 0;
    }
    printf("tb321fu panel: %u lines a refresh, %u mHz over %llu us, free half %016llx then %016llx\n", lines,
           reads.milliHertz, (unsigned long long)passed, (unsigned long long)reads.half[0],
           (unsigned long long)reads.half[1]);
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
    if (!bankRead() || !mapWindow(display, kDisplay, kDisplayBytes, flip == 2 || counts)) {
        printf("tb321fu panel: display not read\n");
        return false;
    }
    pipesRead();
    controlsRead();
    if (counts) {
        countersStart();
    }
    rateRead();
    return true;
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
    uint64_t masks, par;
    __asm__ volatile("mrs %0, daif\n\tmsr daifset, #3\n\tat s1e1r, %2\n\tisb\n\tmrs %1, par_el1\n\tmsr daif, %0"
                     : "=&r"(masks), "=&r"(par) : "r"(buffers[1]) : "memory");
    printf("tb321fu panel: second buffer map, par %llx, attribute %02x\n", (unsigned long long)par,
           (uint32_t)(par >> 56));
    return true;
}

static void sourcesWrite(uint32_t buffer)
{
    const uint32_t base = buffer ? wanted.other : wanted.first;
    for (uint32_t i = 0; i < plan.count; i++) {
        mmioWrite(display, plan.registers[i].offset, base + plan.registers[i].add);
    }
    barrier();
    mmioWrite(display, plan.flush, plan.mask);
    barrier();
}

static bool panelFree(void)
{
    const uint32_t flush = mmioRead(display, plan.flush);
    return panel::freed(flush, plan.mask, linkRead(0, panel::kFrames), shownAt);
}

static bool panelReads(uint32_t buffer)
{
    const uint32_t base = buffer ? wanted.other : wanted.first;
    for (uint32_t i = 0; i < plan.count; i++) {
        const panel::Register &one = plan.registers[i];
        if (mmioRead(display, plan.reads ? one.reading : one.offset) == base + one.add) {
            return true;
        }
    }
    return false;
}

static void show(uint32_t buffer)
{
    shownAt = linkRead(0, panel::kFrames);
    __atomic_store_n(&shown, buffer, __ATOMIC_RELAXED);
    shownTime = mach_absolute_time();
    pending = true;
    sourcesWrite(buffer);
    __atomic_store_n(&native_tb321fu_panel[0], buffers[buffer], __ATOMIC_RELEASE);
}

static void signsStart(void)
{
    for (uint32_t i = 0; i < panel::kLinks; i++) {
        linkWrite(i, panel::kSignControl, panel::kSignClear);
        barrier();
        linkWrite(i, panel::kSignControl, panel::kSignRun);
    }
    barrier();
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

static bool signsWait(uint32_t (&sign)[panel::kLinks])
{
    uint32_t frame = 0;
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
    for (;;) {
        IOSleep(kSignMs);
        uint32_t frame = 0, sign[panel::kLinks] = {};
        if (signsRead(frame, sign)) {
            panel::signStep(signs, frame, sign, __atomic_load_n(&grants, __ATOMIC_RELAXED),
                            __atomic_load_n(&single, __ATOMIC_RELAXED) != 0);
        }
    }
}

static const char *rehearse(void)
{
    const volatile uint64_t *from = reinterpret_cast<const volatile uint64_t *>(buffers[0]);
    volatile uint64_t *to = reinterpret_cast<volatile uint64_t *>(buffers[1]);
    for (uint32_t i = 0; i < wanted.bytes / sizeof(*from); i++) {
        to[i] = from[i];
    }
    barrier();
    uint32_t before[panel::kLinks] = {}, after[panel::kLinks] = {};
    if (signing) {
        signsStart();
        IOSleep(kSteadyMs);
        if (!signsWait(before)) {
            return "no signature comes";
        }
    }
    show(1);
    for (uint32_t i = 0; i < kLateMs && !panelFree(); i++) {
        IOSleep(1);
    }
    const uint64_t took = microseconds(mach_absolute_time() - shownTime);
    if (!panelFree()) {
        return "the switch did not latch";
    }
    pending = false;
    IOSleep(kSteadyMs);
    const uint32_t faults = mmioRead(smmu, bankWord(kCbFsr)), events = mmioRead(display, panel::kEvents);
    if (signing && !signsWait(after)) {
        return "no signature comes after the switch";
    }
    printf("tb321fu panel: rehearsal, latched within %llu us, faults %08x events %08x, signature %08x %08x then %08x "
           "%08x\n", (unsigned long long)took, faults, events, before[0], before[1], after[0], after[1]);
    if (!panelReads(1) || panelReads(0)) {
        return "the panel reads another buffer";
    }
    if (faults != faultWord) {
        return "the display's bank has a fault";
    }
    if (events & ~eventsWord & panel::kUnderruns) {
        return "a link ran dry";
    }
    return (linkRead(0, panel::kRunning) & linkRead(1, panel::kRunning) & 1) ? nullptr : "a link stopped";
}

static void panelSleep(uint32_t us)
{
    uint64_t deadline = 0;
    clock_interval_to_deadline(us, kMicrosecondScale, &deadline);
    IOLockLock(sleeper);
    IOLockSleepDeadline(sleeper, &sleeper, deadline, THREAD_UNINT);
    IOLockUnlock(sleeper);
}

static void settle(void)
{
    if (!pending) {
        return;
    }
    const uint64_t begun = mach_absolute_time();
    uint64_t told = 0;
    bool slept = false;
    while (!panelFree()) {
        const uint64_t late = microseconds(mach_absolute_time() - shownTime) / 1000;
        if (late >= kLateMs + 1000 * told) {
            told++;
            printf("tb321fu panel: the switch waits %llu ms, flush %08x frame %u of %u line %u running %x, "
                   "faults %08x\n",
                   (unsigned long long)late, mmioRead(display, plan.flush), linkRead(0, panel::kFrames), shownAt,
                   linkRead(0, panel::kLine), linkRead(0, panel::kRunning), mmioRead(smmu, bankWord(kCbFsr)));
        }
        panelSleep(panel::untilRefresh(linkRead(0, panel::kLine), lines, refreshUs));
        slept = true;
    }
    pending = false;
    if (slept) {
        const uint64_t now = mach_absolute_time();
        waits++;
        longestWait = now - begun > longestWait ? now - begun : longestWait;
        longestLatch = now - shownTime > longestLatch ? now - shownTime : longestLatch;
    }
}

static void look(void)
{
    const bool bad = (mmioRead(display, plan.flush) & plan.mask) || panelReads(target);
    looks[single]++;
    wrong[single] += bad;
}

volatile void *native_legacy_panel_begin(volatile void *boot, unsigned *buffer)
{
    *buffer = 0;
    if (!two) {
        return boot;
    }
    settle();
    const bool one = panel::oneBuffer((uint32_t)(uptimeMs() / 1000), span);
    __atomic_store_n(&single, one, __ATOMIC_RELAXED);
    target = one ? shown : 1 - shown;
    look();
    if (one) {
        __atomic_fetch_add(&grants, 1, __ATOMIC_RELAXED);
    }
    *buffer = target;
    return reinterpret_cast<volatile void *>(buffers[target]);
}

void native_legacy_panel_show(void)
{
    if (!two || single) {
        return;
    }
    look();
    const uint32_t last = shownAt;
    __atomic_fetch_add(&grants, 1, __ATOMIC_RELAXED);
    show(target);
    const uint32_t refreshes = shownAt - last;
    spread[refreshes && refreshes < kSpread ? refreshes - 1 : kSpread - 1]++;
    switches++;
}

void native_tb321fu_panel_start(IOMemoryMap *mapping, uint32_t width, uint32_t height)
{
    flip = argument("fb-flip");
    counts = argument("fb-flip-count") == 1;
    if (!flip || display.base) {
        return;
    }
    const uint64_t first = mapping->getPhysicalAddress(), bytes = mapping->getLength();
    const char *fault = nullptr;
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
        wanted = {(uint32_t)first, (uint32_t)(first + bytes), (uint32_t)bytes, kWidth * kPixelBytes, kWidth, kHeight};
        buffers[0] = mapping->getVirtualAddress();
        sleeper = IOLockAlloc();
        if (!sleeper || !halfMap(wanted.other)) {
            fault = "the free half is not mapped";
        } else if (!readAll()) {
            fault = "the display is not read";
        } else {
            fault = panel::judge(reads, wanted, plan);
        }
    }
    printf("tb321fu panel: fb-flip=%u, %s, pipes %03x flush %05x mask %08x sources %u, reading words %u\n", flip,
           fault ? fault : "as expected", plan.lit, plan.flush, plan.mask, plan.count, plan.reads);
    if (flip != 2) {
        return;
    }
    if (fault) {
        panic("tb321fu panel: fb-flip=2 refused, %s", fault);
    }
    span = argument("fb-flip-one");
    signing = argument("fb-flip-sign") == 1;
    fault = rehearse();
    thread_t thread = nullptr;
    if (!fault && signing) {
        if (kernel_thread_start(signsWatch, nullptr, &thread) == KERN_SUCCESS) {
            thread_deallocate(thread);
        } else {
            fault = "no thread for the signature";
        }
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
    if (two) {
        settle();
        two = false;
        show(0);
    }
}

void native_tb321fu_panel_report(void)
{
    if (flip == 1 && display.base && !hashed && uptimeMs() >= kHashMs) {
        hashed = true;
        const uint64_t hash = hashOf(buffers[1]);
        printf("tb321fu panel: free half at %llu ms %016llx, unchanged %u\n", (unsigned long long)uptimeMs(),
               (unsigned long long)hash, hash == reads.half[0]);
    }
    if (!two) {
        return;
    }
    printf("tb321fu panel: switches %u, refreshes a frame 1 %u 2 %u 3 %u 4 %u more %u, waits %u longest %u us, latched "
           "after %u us at most\n", (uint32_t)switches, (uint32_t)spread[0], (uint32_t)spread[1], (uint32_t)spread[2],
           (uint32_t)spread[3], (uint32_t)spread[4], (uint32_t)waits, (uint32_t)microseconds(longestWait),
           (uint32_t)microseconds(longestLatch));
    printf("tb321fu panel: writes into the shown buffer, two buffers %llu of %llu looks, one buffer %llu of %llu, "
           "address %s\n",
           (unsigned long long)wrong[0], (unsigned long long)looks[0], (unsigned long long)wrong[1],
           (unsigned long long)looks[1], plan.reads ? "read" : "not measured");
    if (signing) {
        printf("tb321fu panel: signature, refreshes %llu missed %llu changes %llu, without a switch %llu with two "
               "buffers, %llu with one\n", (unsigned long long)signs.refreshes, (unsigned long long)signs.missed,
               (unsigned long long)signs.changes, (unsigned long long)signs.loose[0],
               (unsigned long long)signs.loose[1]);
    } else {
        printf("tb321fu panel: signature, off\n");
    }
    const uint32_t events = mmioRead(display, panel::kEvents);
    printf("tb321fu panel: events %08x, ran dry %s, bank faults %08x\n", events,
           eventsWord & panel::kUnderruns ? "before the start" : events & panel::kUnderruns ? "yes" : "no",
           mmioRead(smmu, bankWord(kCbFsr)));
}
