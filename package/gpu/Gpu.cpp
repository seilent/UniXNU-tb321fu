// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>

static const uint64_t kGccVotePage = 0x00152000, kGccGpuPage = 0x00171000, kGpuCc = 0x03d90000, kSmmu = 0x03da0000;
static const uint64_t kRscDrv2 = 0x17a20000, kCmdDb = 0x81c60000, kGicd = 0x17100000;
static const uint64_t kPage = 0x1000, kGpuCcBytes = 0x9800, kRscBytes = 0x10000, kCmdDbBytes = 0x20000;
static const uint32_t kCfgAhb = 0x004, kMemnocGfx = 0x010, kSnocDvmGfx = 0x018, kGpll0Vote = 1u << 15;
static const uint32_t kCxGdscr = 0x9108, kCxHwCtrl = 0x9168, kGxGdscr = 0x905c, kCcAhb = 0x911c, kSmmuVote = 0x7000;
static const uint32_t kHubCmd = 0x93ec, kHubCfg = 0x93f0, kHubDiv = 0x942c;
static const uint32_t kCrcAhb = 0x9120, kHubAon = 0x93e8, kHubCxInt = 0x9148, kCxoAon = 0x9004, kDemet = 0x900c;
static const uint32_t kUpdate = 1u << 0, kRootEnable = 1u << 1, kRootOff = 1u << 31;
static const uint32_t kRcgFields = 0x1fu | (7u << 8) | (3u << 12) | (1u << 20), kHub200 = 5u | (5u << 8) | (1u << 20);
static const uint32_t kEnable = 1u << 0, kClockOff = 1u << 31, kHwcg = 1u << 1, kNocFsm = 7u << 28, kNocOn = 2u << 28;
static const uint32_t kCollapse = 1u << 0, kRetainFf = 1u << 11, kPowerOn = 1u << 31;
static const uint32_t kGdscFields = (1u << 1) | (1u << 2) | (0xfffu << 12);
static const uint32_t kGdscWaits = (2u << 20) | (8u << 16) | (8u << 12);
static const uint32_t kTcs = 0xd00, kIrqEnable = 0x00, kIrqStatus = 0x04, kIrqClear = 0x08;
static const uint32_t kControl = 0x24, kStatus = 0x28, kCmdEnable = 0x2c, kMsgId = 0x34, kAddr = 0x38, kData = 0x3c;
static const uint32_t kCmdStatus = 0x40, kAmcMode = 1u << 16, kAmcTrigger = 1u << 24;
static const uint32_t kMsgWrite = 8u | (1u << 8) | (1u << 16), kIssued = 1u << 8, kCompleted = 1u << 16;
static const uint32_t kCxProxyLevel = 0x180, kArcSlave = 3, kIsEnabler1 = 0x104, kRscIrqs = 7u << 3;
static const unsigned kMaxLevel = 3, kArcLevels = 32;

struct Window {
    IOMemoryDescriptor *descriptor;
    IOMemoryMap *map;
    volatile uint8_t *base;
};

struct Arc {
    uint32_t address;
    uint16_t levels[kArcLevels];
    unsigned count;
};

struct Ladder {
    unsigned last;
    uint32_t cfg, memnoc, dvm, vote;
    bool ccReadable;
    uint32_t cx, cxHw, gx, ahb, smmuVote, hubCmd, hubCfg;
    uint32_t rscId, rscConfig, irqEnable, irqStatus, tcsControl, tcsStatus, tcsEnable;
    int cxFound;
    Arc arc;
    uint32_t cxIndex, rscIrqs;
};

static Ladder ladder;

static uint32_t mmioRead(const Window &window, uint32_t offset)
{
    uint32_t value;
    __asm__ volatile("ldr %w0, [%1]" : "=r"(value) : "r"(window.base + offset) : "memory");
    return value;
}

static void mmioWrite(const Window &window, uint32_t offset, uint32_t value)
{
    __asm__ volatile("str %w0, [%1]" : : "r"(value), "r"(window.base + offset) : "memory");
}

static bool mmioWriteSync(const Window &window, uint32_t offset, uint32_t value)
{
    mmioWrite(window, offset, value);
    for (unsigned polls = 0; polls < 1000; polls++) {
        if (mmioRead(window, offset) == value) {
            return true;
        }
        IODelay(1);
    }
    return false;
}

static void unmapWindow(Window &window)
{
    OSSafeReleaseNULL(window.map);
    OSSafeReleaseNULL(window.descriptor);
    window.base = nullptr;
}

static bool mapWindow(Window &window, uint64_t physical, uint64_t bytes, bool writable)
{
    window.descriptor = IOMemoryDescriptor::withPhysicalAddress(physical, bytes,
                                                                writable ? kIODirectionInOut : kIODirectionIn);
    window.map = window.descriptor ? window.descriptor->map(kIOMapInhibitCache | (writable ? 0 : kIOMapReadOnly))
                                   : nullptr;
    window.base = window.map ? reinterpret_cast<volatile uint8_t *>(window.map->getVirtualAddress()) : nullptr;
    if (!window.base) {
        unmapWindow(window);
        return false;
    }
    return true;
}

static uint16_t le16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | bytes[1] << 8);
}

static uint32_t le32(const uint8_t *bytes)
{
    return (uint32_t)le16(bytes) | (uint32_t)le16(bytes + 2) << 16;
}

static int findArc(const uint8_t *db, size_t bytes, const char *name, Arc &arc)
{
    static const uint8_t magic[] = {0xdb, 0x30, 0x03, 0x0c};
    const size_t data = 144;
    if (bytes < data || memcmp(db + 4, magic, sizeof(magic)) != 0) {
        return -1;
    }
    char id[8] = {};
    strlcpy(id, name, sizeof(id));
    for (unsigned slave = 0; slave < 8; slave++) {
        const uint8_t *header = db + 8 + 16 * slave;
        if (!le16(header)) {
            break;
        }
        const size_t entries = data + le16(header + 2), aux = data + le16(header + 4), count = le16(header + 6);
        if (entries > bytes || count * 24 > bytes - entries) {
            return -3;
        }
        for (size_t index = 0; index < count; index++) {
            const uint8_t *entry = db + entries + 24 * index;
            if (memcmp(entry, id, sizeof(id)) != 0) {
                continue;
            }
            const size_t length = le16(entry + 20), at = aux + le16(entry + 22);
            arc.address = le32(entry + 16);
            if (!arc.address || at > bytes || length > bytes - at) {
                return -3;
            }
            if (length / 2 > kArcLevels) {
                return -5;
            }
            arc.count = 0;
            for (size_t index = 0; index < length / 2; index++) {
                const uint16_t level = le16(db + at + 2 * index);
                if (index > 0 && !level) {
                    break;
                }
                arc.levels[arc.count++] = level;
            }
            return arc.count ? 0 : -4;
        }
    }
    return -2;
}

static uint32_t arcIndex(const Arc &arc, uint32_t level)
{
    for (unsigned index = 0; index < arc.count; index++) {
        if (level <= arc.levels[index]) {
            return index;
        }
    }
    return arc.count - 1;
}

static bool readCc(Ladder &state)
{
    Window cc = {};
    if (!mapWindow(cc, kGpuCc, kGpuCcBytes, false)) {
        return false;
    }
    state.cx = mmioRead(cc, kCxGdscr);
    state.cxHw = mmioRead(cc, kCxHwCtrl);
    state.gx = mmioRead(cc, kGxGdscr);
    state.ahb = mmioRead(cc, kCcAhb);
    state.smmuVote = mmioRead(cc, kSmmuVote);
    state.hubCmd = mmioRead(cc, kHubCmd);
    state.hubCfg = mmioRead(cc, kHubCfg);
    unmapWindow(cc);
    return true;
}

static bool cfgOn(uint32_t branch)
{
    return branch != UINT32_MAX && (branch & kEnable) && ((branch & kHwcg) || !(branch & kClockOff));
}

static void ccText(const Ladder &state, char *text, size_t size)
{
    if (!state.ccReadable) {
        strlcpy(text, "off", size);
        return;
    }
    snprintf(text, size, "%08x %08x %08x %08x %08x %08x %08x", state.cx, state.cxHw, state.gx, state.ahb,
             state.smmuVote, state.hubCmd, state.hubCfg);
}

static uint32_t rscIrqs()
{
    Window gic = {};
    const uint32_t enabled = mapWindow(gic, kGicd, kPage, false) ? mmioRead(gic, kIsEnabler1) & kRscIrqs : UINT32_MAX;
    unmapWindow(gic);
    return enabled;
}

static const char *levelOne(Ladder &state, char *fields, size_t size)
{
    Window gpu = {}, vote = {}, rsc = {}, db = {};
    const char *verdict = "ok";
    if (mapWindow(gpu, kGccGpuPage, kPage, false) && mapWindow(vote, kGccVotePage, kPage, false)) {
        state.cfg = mmioRead(gpu, kCfgAhb);
        state.memnoc = mmioRead(gpu, kMemnocGfx);
        state.dvm = mmioRead(gpu, kSnocDvmGfx);
        state.vote = mmioRead(vote, 0);
        state.ccReadable = cfgOn(state.cfg) && readCc(state);
    } else {
        verdict = "refused (gcc unmapped)";
    }
    unmapWindow(gpu);
    unmapWindow(vote);
    if (mapWindow(rsc, kRscDrv2, kRscBytes, false)) {
        state.rscId = mmioRead(rsc, 0);
        state.rscConfig = mmioRead(rsc, 0x0c);
        state.irqEnable = mmioRead(rsc, kTcs + kIrqEnable);
        state.irqStatus = mmioRead(rsc, kTcs + kIrqStatus);
        state.tcsControl = mmioRead(rsc, kTcs + kControl);
        state.tcsStatus = mmioRead(rsc, kTcs + kStatus);
        state.tcsEnable = mmioRead(rsc, kTcs + kCmdEnable);
    }
    unmapWindow(rsc);
    state.rscIrqs = rscIrqs();
    state.cxFound = -1;
    uint8_t *copy = nullptr;
    if (mapWindow(db, kCmdDb, kCmdDbBytes, false)) {
        copy = static_cast<uint8_t *>(IOMallocData(kCmdDbBytes));
    }
    if (copy) {
        for (uint32_t offset = 0; offset < kCmdDbBytes; offset += sizeof(uint32_t)) {
            const uint32_t word = mmioRead(db, offset);
            memcpy(copy + offset, &word, sizeof(word));
        }
        state.cxFound = findArc(copy, kCmdDbBytes, "cx.lvl", state.arc);
        IOFreeData(copy, kCmdDbBytes);
    }
    unmapWindow(db);
    state.cxIndex = state.cxFound ? 0 : arcIndex(state.arc, kCxProxyLevel);
    char cc[72];
    ccText(state, cc, sizeof(cc));
    snprintf(fields, size, "gcc %08x %08x %08x %08x, cc %s, rsc %08x %08x %08x %08x %08x %08x %08x, gic %x, cx %d %05x "
             "%u/%u %04x",
             state.cfg, state.memnoc, state.dvm, state.vote, cc, state.rscId, state.rscConfig, state.irqEnable,
             state.irqStatus, state.tcsControl, state.tcsStatus, state.tcsEnable, state.rscIrqs, state.cxFound,
             state.arc.address, state.cxIndex, state.arc.count, state.cxFound ? 0u : state.arc.levels[state.cxIndex]);
    return verdict;
}

static const char *levelTwo(Ladder &state, char *fields, size_t size)
{
    Window gpu = {};
    if (!mapWindow(gpu, kGccGpuPage, kPage, true)) {
        strlcpy(fields, "nothing read", size);
        return "refused (gcc unmapped)";
    }
    state.ccReadable = false;
    state.cfg = mmioRead(gpu, kCfgAhb);
    if (state.cfg != UINT32_MAX && !(state.cfg & kEnable)) {
        mmioWrite(gpu, kCfgAhb, state.cfg | kEnable);
        for (unsigned polls = 0; polls < 200 && !cfgOn(state.cfg = mmioRead(gpu, kCfgAhb)); polls++) {
            IODelay(1);
        }
    }
    const char *verdict = nullptr;
    uint32_t again = 0;
    if (state.cfg == UINT32_MAX || !(state.cfg & kEnable)) {
        verdict = "refused (cfg ahb off)";
    } else if (!(state.ccReadable = readCc(state))) {
        verdict = "refused (cc unmapped)";
    } else {
        again = mmioRead(gpu, kCfgAhb);
        if (state.cx == UINT32_MAX || again == UINT32_MAX) {
            verdict = "refused (reads ffffffff)";
        }
    }
    unmapWindow(gpu);
    if (!state.ccReadable) {
        snprintf(fields, size, "cfg %08x", state.cfg);
        return verdict;
    }
    char words[72];
    ccText(state, words, sizeof(words));
    snprintf(fields, size, "cfg %08x, cc %s, cfg again %08x", state.cfg, words, again);
    return verdict ? verdict : "ok";
}

enum Halt { kHaltDelay, kHaltVoted, kHaltVotedHwcg };

static bool branchOn(const Window &window, uint32_t offset, uint32_t bit, Halt halt, uint32_t &value)
{
    mmioWrite(window, offset, mmioRead(window, offset) | bit);
    if (halt == kHaltDelay) {
        IODelay(10);
        value = mmioRead(window, offset);
        return true;
    }
    for (unsigned polls = 0; polls < 200; polls++) {
        value = mmioRead(window, offset);
        if (value == UINT32_MAX) {
            return false;
        }
        if ((halt == kHaltVotedHwcg && (value & kHwcg)) || !(value & kClockOff) || (value & kNocFsm) == kNocOn) {
            return true;
        }
        IODelay(1);
    }
    return false;
}

static void stepLine(unsigned number, const char *what, const char *fields)
{
    printf("tb321fu gpu: level 3 step %u %s, %s\n", number, what, fields);
    IOSleep(100);
}

static const char *voteCx(Ladder &state, uint32_t &irq, uint32_t &status)
{
    const uint32_t major = (state.rscId >> 16) & 0xff, tcsCount = (state.rscConfig >> 12) & 0x3f;
    const uint32_t commands = (state.rscConfig >> 27) & 0x1f;
    if (major < 3 || !tcsCount || !commands) {
        return "refused (rsc layout)";
    }
    if (state.cxFound || ((state.arc.address >> 16) & 0x7) != kArcSlave) {
        return "refused (cx.lvl absent)";
    }
    if (state.arc.levels[state.cxIndex] != kCxProxyLevel) {
        return "refused (cx.lvl has no 0x180)";
    }
    Window rsc = {};
    if (!mapWindow(rsc, kRscDrv2, kRscBytes, true)) {
        return "refused (rsc unmapped)";
    }
    char text[96];
    snprintf(text, sizeof(text), "cx.lvl %05x index %u, gic %x", state.arc.address, state.cxIndex, state.rscIrqs);
    stepLine(1, "cx vote", text);
    state.rscIrqs = rscIrqs();
    if (state.rscIrqs) {
        unmapWindow(rsc);
        return state.rscIrqs == UINT32_MAX ? "refused (gicd unmapped)" : "refused (apps_rsc irq enabled)";
    }
    state.irqEnable = mmioRead(rsc, kTcs + kIrqEnable);
    state.irqStatus = mmioRead(rsc, kTcs + kIrqStatus);
    state.tcsControl = mmioRead(rsc, kTcs + kControl);
    state.tcsStatus = mmioRead(rsc, kTcs + kStatus);
    state.tcsEnable = mmioRead(rsc, kTcs + kCmdEnable);
    if (!(state.irqEnable & 1u) || (state.irqStatus & 1u) || !state.tcsStatus || (state.tcsControl & kAmcTrigger) ||
        state.tcsEnable) {
        unmapWindow(rsc);
        return "refused (tcs0 busy)";
    }
    mmioWrite(rsc, kTcs + kMsgId, kMsgWrite);
    mmioWrite(rsc, kTcs + kAddr, state.arc.address);
    mmioWrite(rsc, kTcs + kData, state.cxIndex);
    mmioWrite(rsc, kTcs + kCmdEnable, mmioRead(rsc, kTcs + kCmdEnable) | 1u);
    uint32_t control = mmioRead(rsc, kTcs + kControl) & ~kAmcTrigger;
    if (!mmioWriteSync(rsc, kTcs + kControl, control) || !mmioWriteSync(rsc, kTcs + kControl, control & ~kAmcMode) ||
        !mmioWriteSync(rsc, kTcs + kControl, kAmcMode)) {
        mmioWrite(rsc, kTcs + kCmdEnable, 0);
        unmapWindow(rsc);
        return "refused (tcs0 control stuck)";
    }
    mmioWrite(rsc, kTcs + kControl, kAmcMode | kAmcTrigger);
    for (unsigned waited = 0; waited < 1000000 && !((irq = mmioRead(rsc, kTcs + kIrqStatus)) & 1u); waited += 10) {
        IODelay(10);
    }
    status = mmioRead(rsc, kTcs + kCmdStatus);
    if (!(irq & 1u)) {
        unmapWindow(rsc);
        return "refused (vote no done)";
    }
    control = mmioRead(rsc, kTcs + kControl) & ~kAmcTrigger;
    mmioWriteSync(rsc, kTcs + kControl, control);
    mmioWriteSync(rsc, kTcs + kControl, control & ~kAmcMode);
    mmioWrite(rsc, kTcs + kCmdEnable, 0);
    mmioWrite(rsc, kTcs + kIrqClear, 1u);
    unmapWindow(rsc);
    return (status & (kIssued | kCompleted)) == (kIssued | kCompleted) ? nullptr : "refused (vote not completed)";
}

static const char *hubOn(const Window &cc, uint32_t &command, uint32_t &config)
{
    mmioWrite(cc, kHubCmd, mmioRead(cc, kHubCmd) | kRootEnable);
    for (unsigned polls = 0; ((command = mmioRead(cc, kHubCmd)) & kRootOff) && polls < 500; polls++) {
        IODelay(1);
    }
    if (command & kRootOff) {
        config = mmioRead(cc, kHubCfg);
        mmioWrite(cc, kHubCmd, mmioRead(cc, kHubCmd) & ~kRootEnable);
        return "refused (hub root off)";
    }
    mmioWrite(cc, kHubCfg, (mmioRead(cc, kHubCfg) & ~kRcgFields) | kHub200);
    mmioWrite(cc, kHubCmd, mmioRead(cc, kHubCmd) | kUpdate);
    for (unsigned polls = 0; ((command = mmioRead(cc, kHubCmd)) & kUpdate) && polls < 500; polls++) {
        IODelay(1);
    }
    const bool updated = !(command & kUpdate);
    mmioWrite(cc, kHubCmd, mmioRead(cc, kHubCmd) & ~kRootEnable);
    command = mmioRead(cc, kHubCmd);
    config = mmioRead(cc, kHubCfg);
    return updated ? nullptr : "refused (hub no update)";
}

static const char *levelThree(Ladder &state, char *fields, size_t size)
{
    uint32_t irq = 0, status = 0, gdscr = 0, hw = 0, elapsed = 0, hlos = 0, memnoc = 0, dvm = 0, vote = 0, ahb = 0;
    uint32_t hubCmd = 0, hubCfg = 0, smmu[5] = {};
    char text[96];
    const char *verdict = voteCx(state, irq, status);
    Window cc = {}, gpu = {}, gcc = {}, mmu = {};
    if (!verdict && !(mapWindow(cc, kGpuCc, kGpuCcBytes, true) && mapWindow(gpu, kGccGpuPage, kPage, true) &&
                      mapWindow(gcc, kGccVotePage, kPage, true))) {
        verdict = "refused (windows unmapped)";
    }
    if (!verdict) {
        gdscr = mmioRead(cc, kCxGdscr);
        snprintf(text, sizeof(text), "gdscr %08x hw %08x", gdscr, mmioRead(cc, kCxHwCtrl));
        stepLine(2, "cx gdsc", text);
        mmioWrite(cc, kCxGdscr, (gdscr & ~kGdscFields) | kGdscWaits);
        mmioWrite(cc, kCxGdscr, mmioRead(cc, kCxGdscr) & ~kCollapse);
        IODelay(1);
        while (!((hw = mmioRead(cc, kCxHwCtrl)) & kPowerOn) && elapsed < 2000) {
            IODelay(1);
            elapsed++;
        }
        IODelay(1);
        if (hw != UINT32_MAX && (hw & kPowerOn)) {
            mmioWrite(cc, kCxGdscr, mmioRead(cc, kCxGdscr) | kRetainFf);
        } else {
            verdict = "refused (gdsc off)";
        }
        gdscr = mmioRead(cc, kCxGdscr);
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "hlos %08x memnoc %08x dvm %08x", mmioRead(cc, kSmmuVote),
                 mmioRead(gpu, kMemnocGfx), mmioRead(gpu, kSnocDvmGfx));
        stepLine(3, "smmu clocks", text);
        const bool voted = branchOn(cc, kSmmuVote, kEnable, kHaltVoted, hlos);
        const bool memnocOn = branchOn(gpu, kMemnocGfx, kEnable, kHaltVotedHwcg, memnoc);
        branchOn(gpu, kSnocDvmGfx, kEnable, kHaltDelay, dvm);
        if (!voted) {
            verdict = "refused (smmu vote off)";
        } else if (!memnocOn) {
            verdict = "refused (memnoc off)";
        }
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "vote %08x", mmioRead(gcc, 0));
        stepLine(4, "gpll0 vote", text);
        branchOn(gcc, 0, kGpll0Vote, kHaltDelay, vote);
        snprintf(text, sizeof(text), "cmd %08x cfg %08x div %08x", mmioRead(cc, kHubCmd), mmioRead(cc, kHubCfg),
                 mmioRead(cc, kHubDiv));
        stepLine(5, "hub", text);
        verdict = hubOn(cc, hubCmd, hubCfg);
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "ahb %08x, crc %08x aon %08x cxint %08x cxo %08x demet %08x", mmioRead(cc, kCcAhb),
                 mmioRead(cc, kCrcAhb), mmioRead(cc, kHubAon), mmioRead(cc, kHubCxInt), mmioRead(cc, kCxoAon),
                 mmioRead(cc, kDemet));
        stepLine(6, "ahb", text);
        branchOn(cc, kCcAhb, kEnable, kHaltDelay, ahb);
        if (ahb == UINT32_MAX || (ahb & kClockOff)) {
            verdict = "refused (ahb off)";
        }
    }
    unmapWindow(cc);
    unmapWindow(gpu);
    unmapWindow(gcc);
    if (!verdict && mapWindow(mmu, kSmmu, kPage, false)) {
        snprintf(text, sizeof(text), "ahb %08x hlos %08x", ahb, hlos);
        stepLine(7, "smmu ids", text);
        smmu[1] = mmioRead(mmu, 0x20);
        if (!smmu[1] || smmu[1] == UINT32_MAX) {
            verdict = "refused (smmu no id)";
        } else {
            smmu[2] = mmioRead(mmu, 0x24);
            smmu[3] = mmioRead(mmu, 0x28);
            smmu[0] = mmioRead(mmu, 0x00);
            smmu[4] = mmioRead(mmu, 0x48);
        }
    } else if (!verdict) {
        verdict = "refused (smmu unmapped)";
    }
    unmapWindow(mmu);
    snprintf(fields, size, "vote %08x %08x, gdsc %08x %08x %u us, clocks %08x %08x %08x %08x, hub %08x %08x, ahb %08x, "
             "smmu %08x %08x %08x %08x %08x", irq, status, gdscr, hw, elapsed, hlos, memnoc, dvm, vote, hubCmd, hubCfg,
             ahb, smmu[0], smmu[1], smmu[2], smmu[3], smmu[4]);
    return verdict ? verdict : "ok";
}

static void runLadder(void *, wait_result_t)
{
    static const char *(*const levels[kMaxLevel])(Ladder &, char *, size_t) = {levelOne, levelTwo, levelThree};
    char fields[224];
    IOSleep(10000);
    for (unsigned level = 1; level <= ladder.last; level++) {
        if (level < 3) {
            printf("tb321fu gpu: level %u start\n", level);
            IOSleep(100);
        }
        fields[0] = '\0';
        const char *verdict = levels[level - 1](ladder, fields, sizeof(fields));
        printf("tb321fu gpu: level %u %s, %s\n", level, verdict, fields);
        if (strncmp(verdict, "ok", 3) != 0) {
            break;
        }
    }
    thread_terminate(current_thread());
}

extern "C" void native_tb321fu_gpu_start(void)
{
    unsigned level = 0;
    if (!PE_parse_boot_argn("tb321fu-gpu", &level, sizeof(level)) || !level) {
        return;
    }
    if (level > kMaxLevel) {
        printf("tb321fu gpu: tb321fu-gpu=%u is not a level of 1 to %u\n", level, kMaxLevel);
        return;
    }
    ladder.last = level;
    thread_t thread = nullptr;
    if (kernel_thread_start(runLadder, nullptr, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        printf("tb321fu gpu: no ladder thread\n");
    }
}
