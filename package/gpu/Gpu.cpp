// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <libkern/crypto/sha2.h>
#include <libkern/libkern.h>
#include <libkern/zlib.h>
#include <pexpert/pexpert.h>
#include "ArmSmmu4KMmio.h"
#include "ArmSmmu4KStreams.h"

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
static const uint32_t kIsEnabler22 = 0x158, kSmmuIrqs = (1u << 1) | (1u << 6), kIsEnabler10 = 0x128;
static const uint32_t kGmuIrqs = (1u << 16) | (1u << 17);
static const uint64_t kGmu = 0x03d6a000, kGmuBytes = 0x35000, kRscc = 0x03d50000, kRsccBytes = 0x10000;
static const uint64_t kGmuPdc = 0x0b280000, kPdcBytes = 0x10000, kCxMisc = 0x03d9e000, kCxMiscBytes = 0x2000;
static const uint64_t kGbifPage = 0x03d0f000, kSmmuBytes = 0x40000, kOutputLimit = 1ull << 36;
static const uint32_t kPll1 = 0x1000, kPllOpmode = 0x04, kPllL = 0x10, kPllAlpha = 0x14, kPllUser = 0x18;
static const uint32_t kPllOutctrl = 1u << 0, kPllResetN = 1u << 2, kPllLock = 1u << 31, kPllRun = 1, kPllStandby = 0;
static const uint32_t kPllOutputs = 7, kPllVoteRun = 1u << 25, kPll1L = 0x1b, kPll1Alpha = 0x1555;
static const uint32_t kPll1Config[][2] = {{kPllL, 0x1b | (0x44u << 16) | (0x44u << 24)}, {kPllAlpha, 0x1555},
                                          {0x20, 0x20485699}, {0x24, 0x00182261}, {0x28, 0x82aa299c},
                                          {0x1c, 0x00000005}, {0x30, 0x00000003}, {0x34, 0x00009000},
                                          {0x38, 0x00000034}};
static const uint32_t kGmuCmd = 0x9318, kGmuCfg = 0x931c, kGmu260 = 3u | (3u << 8) | (1u << 20);
static const uint32_t kCxGmu = 0x913c, kCxo = 0x9144, kGpuAxi = 0x154;
static const uint32_t kItcm = 0x3000, kDtcm = 0x7000, kFwVersion = 0xafe0, kHfiVersion = 0xaff0;
static const uint32_t kIcacheConfig = 0x13000, kDcacheConfig = 0x13004, kSysBusConfig = 0x1303c;
static const uint32_t kSysReset = 0x14000, kBootConfig = 0x14004, kInitResult = 0x14070, kCm3Cfg = 0x140b4;
static const uint32_t kFal = 0x143c0, kFalNext = 0x143c4, kHfiStatus = 0x14600, kQtblInfo = 0x14610;
static const uint32_t kQtblAddr = 0x14614, kHfiInit = 0x14618, kHostClear = 0x14644, kHostInfo = 0x14648;
static const uint32_t kGeneral8 = 0x14734, kGeneral9 = 0x14738, kGeneral10 = 0x1473c;
static const uint32_t kAoClear = 0x24c10, kAoStatus = 0x24c14, kAoMask = 0x24c18, kFenceRange = 0x24c44;
static const uint32_t kHostMask = 0x1464c;
static const uint32_t kAoFaults = (1u << 0) | (1u << 3) | (1u << 5), kCm3Fault = 1u << 23;
static const uint32_t kRscStatus0 = 0x010, kRscSeqStart = 0x020, kRscMatchLo = 0x024, kRscMatchHi = 0x028;
static const uint32_t kRscSlaveId = 0x02c, kRscTcsAddr = 0x034, kRscTcsData = 0x038, kRscOverride = 0x400;
static const uint32_t kRscSeqBusy = 0x404, kRscSeqMem = 0x550, kPdcEnable = 0x4500, kPdcSeqStart = 0x4520;
static const uint32_t kRscSequence[] = {0xeaaae5a0, 0xe1a1ebab, 0xa2e0a581, 0xecac82e2, 0x0020edad};
static const uint32_t kTcmRet = 0xe4, kQsbSide0 = 0x00c, kQsbSide3 = 0x018, kGbifHalt = 0x114, kGbifHaltAck = 0x118;
static const uint32_t kQsbValue = 0x00071620, kFence = (1u << 31) | (0x32u << 18) | 0x8a0, kChipId = 0x07090100;
static const uint32_t kSmr = 0x800, kS2cr = 0xc00, kSgfsr = 0x48, kSmrValid = 1u << 31, kSidMask = 0x7fff;
static const uint32_t kCbActlr = 0x04, kCbTtbr0 = 0x20, kCbTcr = 0x30, kCbFsr = 0x58, kCbFar = 0x60;
static const uint32_t kFsrFault = 0xc00001fe, kActlr = 0x32b, kGmuSid = 5, kGmuBank = 1;
static const uint32_t kGpuPage = 0x1000, kCpuPage = 0x4000, kTableBytes = 0xd000;
static const uint32_t kFirmwareMode = 0644, kFirmwareBytes = 78588;
__attribute__((used)) static const char kFirmwareName[] = "firmware/gmu_gen70900.bin";
__attribute__((used)) static const char kFirmwareSha256[] =
    "9685f62c42543befcaee68d25355e16bf55cdb0d573bddcc9f6633f59eec3f72";
static const unsigned kMaxLevel = 6, kArcLevels = 32;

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
    int cxFound, mxFound;
    Arc arc, mxArc;
    uint32_t cxIndex, mxIndex, rscIrqs;
};

struct Buffer {
    IOBufferMemoryDescriptor *memory;
    IOMemoryMap *map;
    uint8_t *cpu;
    uint64_t physical;
};

struct Extent {
    uint32_t iova, bytes;
    bool cached, privileged;
};

enum { kIcache, kDummy, kLog, kHfi, kDebug, kBuffers };

static const Extent kExtents[kBuffers] = {{0x00004000, 0x00ffc000, true, true}, {0x60000000, 0x4000, false, true},
                                          {0x60004000, 0x4000, false, false}, {0x60008000, 0x4000, false, false},
                                          {0x60400000, 0x7000, false, true}};

struct Target {
    uint32_t base, bytes, tcm;
    int buffer;
};

static const Target kTargets[] = {{0x00000000, 0x4000, kItcm, -1}, {0x10004000, 0x4000, kDtcm, -1},
                                  {0x00004000, 0x00ffc000, 0, kIcache}, {0x60000000, 0x4000, 0, kDummy}};

struct Gmu {
    Window core, rscc, misc, smmu, pdc, gbif;
    Buffer buffers[kBuffers], tables;
    ArmSmmu4KMmio mmio;
    ArmSmmu4KIo io;
    ArmSmmu4KConfig tableConfig;
    ArmSmmu4KResult tableResult;
    ArmSmmu4KContextConfig context;
    ArmSmmu4KStreamState route;
    ArmSmmu4KStream stream;
    uint32_t cb1;
    uint8_t *firmware;
};

struct Rail {
    const char *name, *step, *absent, *noProxy;
    int found;
    const Arc *arc;
    uint32_t index;
};

struct Rcg {
    uint32_t command, config, value;
    const char *rootOff, *noUpdate;
};

struct KitWords {
    const char *busy, *overlap, *mismatch, *fault;
};

static Ladder ladder;
static Gmu gmu;

extern "C" int native_ram_block_gpu_addon(const uint8_t **data, uint64_t *bytes);
extern "C" void flush_dcache64(addr64_t addr, unsigned count, int phys);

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

static uint64_t le64(const uint8_t *bytes)
{
    return (uint64_t)le32(bytes) | (uint64_t)le32(bytes + 4) << 32;
}

static uint64_t mmioRead64(const Window &window, uint32_t offset)
{
    const uint32_t low = mmioRead(window, offset);
    return (uint64_t)mmioRead(window, offset + 4) << 32 | low;
}

static void barrier()
{
    __asm__ volatile("dsb sy" ::: "memory");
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
            for (size_t slot = 0; slot < length / 2; slot++) {
                const uint16_t level = le16(db + at + 2 * slot);
                if (slot > 0 && !level) {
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

static uint32_t gicEnabled(uint32_t offset, uint32_t bits)
{
    Window gic = {};
    const uint32_t enabled = mapWindow(gic, kGicd, kPage, false) ? mmioRead(gic, offset) & bits : UINT32_MAX;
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
    state.rscIrqs = gicEnabled(kIsEnabler1, kRscIrqs);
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

static bool branchWait(const Window &window, uint32_t offset, Halt halt, uint32_t &value)
{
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

static bool branchOn(const Window &window, uint32_t offset, uint32_t bit, Halt halt, uint32_t &value)
{
    mmioWrite(window, offset, mmioRead(window, offset) | bit);
    if (halt == kHaltDelay) {
        IODelay(10);
        value = mmioRead(window, offset);
        return true;
    }
    return branchWait(window, offset, halt, value);
}

static void stepLine(unsigned level, unsigned number, const char *what, const char *fields)
{
    printf("tb321fu gpu: level %u step %u %s, %s\n", level, number, what, fields);
    IOSleep(100);
}

static const char *voteArc(Ladder &state, const Rail &rail, unsigned level, uint32_t &irq, uint32_t &status)
{
    const uint32_t major = (state.rscId >> 16) & 0xff, tcsCount = (state.rscConfig >> 12) & 0x3f;
    const uint32_t commands = (state.rscConfig >> 27) & 0x1f;
    if (major < 3 || !tcsCount || !commands) {
        return "refused (rsc layout)";
    }
    if (rail.found || ((rail.arc->address >> 16) & 0x7) != kArcSlave) {
        return rail.absent;
    }
    if (rail.arc->levels[rail.index] != kCxProxyLevel) {
        return rail.noProxy;
    }
    Window rsc = {};
    if (!mapWindow(rsc, kRscDrv2, kRscBytes, true)) {
        return "refused (rsc unmapped)";
    }
    char text[96];
    snprintf(text, sizeof(text), "%s.lvl %05x index %u, gic %x", rail.name, rail.arc->address, rail.index,
             state.rscIrqs);
    stepLine(level, 1, rail.step, text);
    state.rscIrqs = gicEnabled(kIsEnabler1, kRscIrqs);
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
    mmioWrite(rsc, kTcs + kAddr, rail.arc->address);
    mmioWrite(rsc, kTcs + kData, rail.index);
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

static const char *rcgOn(const Window &cc, const Rcg &rcg, uint32_t &command, uint32_t &config)
{
    mmioWrite(cc, rcg.command, mmioRead(cc, rcg.command) | kRootEnable);
    for (unsigned polls = 0; ((command = mmioRead(cc, rcg.command)) & kRootOff) && polls < 500; polls++) {
        IODelay(1);
    }
    if (command & kRootOff) {
        config = mmioRead(cc, rcg.config);
        mmioWrite(cc, rcg.command, mmioRead(cc, rcg.command) & ~kRootEnable);
        return rcg.rootOff;
    }
    mmioWrite(cc, rcg.config, (mmioRead(cc, rcg.config) & ~kRcgFields) | rcg.value);
    mmioWrite(cc, rcg.command, mmioRead(cc, rcg.command) | kUpdate);
    for (unsigned polls = 0; ((command = mmioRead(cc, rcg.command)) & kUpdate) && polls < 500; polls++) {
        IODelay(1);
    }
    const bool updated = !(command & kUpdate);
    mmioWrite(cc, rcg.command, mmioRead(cc, rcg.command) & ~kRootEnable);
    command = mmioRead(cc, rcg.command);
    config = mmioRead(cc, rcg.config);
    return updated ? nullptr : rcg.noUpdate;
}

static const char *levelThree(Ladder &state, char *fields, size_t size)
{
    uint32_t irq = 0, status = 0, gdscr = 0, hw = 0, elapsed = 0, hlos = 0, memnoc = 0, dvm = 0, vote = 0, ahb = 0;
    uint32_t hubCmd = 0, hubCfg = 0, smmu[5] = {};
    char text[96];
    const Rail cx = {"cx", "cx vote", "refused (cx.lvl absent)", "refused (cx.lvl has no 0x180)", state.cxFound,
                     &state.arc, state.cxIndex};
    const char *verdict = voteArc(state, cx, 3, irq, status);
    Window cc = {}, gpu = {}, gcc = {}, mmu = {};
    if (!verdict && !(mapWindow(cc, kGpuCc, kGpuCcBytes, true) && mapWindow(gpu, kGccGpuPage, kPage, true) &&
                      mapWindow(gcc, kGccVotePage, kPage, true))) {
        verdict = "refused (windows unmapped)";
    }
    if (!verdict) {
        gdscr = mmioRead(cc, kCxGdscr);
        snprintf(text, sizeof(text), "gdscr %08x hw %08x", gdscr, mmioRead(cc, kCxHwCtrl));
        stepLine(3, 2, "cx gdsc", text);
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
        stepLine(3, 3, "smmu clocks", text);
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
        stepLine(3, 4, "gpll0 vote", text);
        branchOn(gcc, 0, kGpll0Vote, kHaltDelay, vote);
        snprintf(text, sizeof(text), "cmd %08x cfg %08x div %08x", mmioRead(cc, kHubCmd), mmioRead(cc, kHubCfg),
                 mmioRead(cc, kHubDiv));
        stepLine(3, 5, "hub", text);
        const Rcg hub = {kHubCmd, kHubCfg, kHub200, "refused (hub root off)", "refused (hub no update)"};
        verdict = rcgOn(cc, hub, hubCmd, hubCfg);
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "ahb %08x, crc %08x aon %08x cxint %08x cxo %08x demet %08x", mmioRead(cc, kCcAhb),
                 mmioRead(cc, kCrcAhb), mmioRead(cc, kHubAon), mmioRead(cc, kHubCxInt), mmioRead(cc, kCxoAon),
                 mmioRead(cc, kDemet));
        stepLine(3, 6, "ahb", text);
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
        stepLine(3, 7, "smmu ids", text);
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

static bool branchUp(const Window &window, uint32_t offset, Halt halt, uint32_t &value)
{
    value = mmioRead(window, offset);
    if (value == UINT32_MAX) {
        return false;
    }
    if (!(value & kEnable)) {
        return branchOn(window, offset, kEnable, halt, value);
    }
    return halt == kHaltDelay || branchWait(window, offset, halt, value);
}

static const char *readMx(Ladder &state)
{
    Window db = {};
    uint8_t *copy = mapWindow(db, kCmdDb, kCmdDbBytes, false) ? static_cast<uint8_t *>(IOMallocData(kCmdDbBytes))
                                                              : nullptr;
    if (!copy) {
        unmapWindow(db);
        return "refused (cmd-db unmapped)";
    }
    for (uint32_t offset = 0; offset < kCmdDbBytes; offset += sizeof(uint32_t)) {
        const uint32_t word = mmioRead(db, offset);
        memcpy(copy + offset, &word, sizeof(word));
    }
    state.mxFound = findArc(copy, kCmdDbBytes, "mx.lvl", state.mxArc);
    IOFreeData(copy, kCmdDbBytes);
    unmapWindow(db);
    state.mxIndex = state.mxFound ? 0 : arcIndex(state.mxArc, kCxProxyLevel);
    return nullptr;
}

static const char *pllOn(const Window &cc, uint32_t &mode, uint32_t &opmode, uint32_t &l, uint32_t &alpha,
                         uint32_t &user, uint32_t &elapsed)
{
    if ((opmode & kPllRun) && (mode & kPllOutctrl) && (mode & kPllLock)) {
        return (l & 0xffff) == kPll1L && alpha == kPll1Alpha ? nullptr : "refused (pll1 other rate)";
    }
    if (user & kPllVoteRun) {
        return "refused (pll1 fsm)";
    }
    for (const auto &word : kPll1Config) {
        mmioWrite(cc, kPll1 + word[0], word[1]);
    }
    mmioWrite(cc, kPll1, mmioRead(cc, kPll1) & ~kPllOutctrl);
    mmioWrite(cc, kPll1 + kPllOpmode, kPllStandby);
    mmioWrite(cc, kPll1, mmioRead(cc, kPll1) | kPllResetN);
    mmioWrite(cc, kPll1, mmioRead(cc, kPll1) | kPllResetN);
    mmioWrite(cc, kPll1 + kPllOpmode, kPllRun);
    for (elapsed = 0; !((mode = mmioRead(cc, kPll1)) & kPllLock) && elapsed < 1500; elapsed++) {
        IODelay(1);
    }
    const char *verdict = nullptr;
    if (mode & kPllLock) {
        mmioWrite(cc, kPll1 + kPllUser, mmioRead(cc, kPll1 + kPllUser) | kPllOutputs);
        mmioWrite(cc, kPll1, mmioRead(cc, kPll1) | kPllOutctrl);
    } else {
        mmioWrite(cc, kPll1 + kPllOpmode, kPllStandby);
        verdict = "refused (pll1 no lock)";
    }
    barrier();
    mode = mmioRead(cc, kPll1);
    opmode = mmioRead(cc, kPll1 + kPllOpmode);
    l = mmioRead(cc, kPll1 + kPllL);
    alpha = mmioRead(cc, kPll1 + kPllAlpha);
    user = mmioRead(cc, kPll1 + kPllUser);
    return verdict;
}

static const char *levelFour(Ladder &state, char *fields, size_t size)
{
    uint32_t irq = 0, status = 0, mode = 0, opmode = 0, l = 0, alpha = 0, user = 0, elapsed = 0;
    uint32_t command = 0, config = 0, cxGmu = 0, cxo = 0, axi = 0, cxInt = 0, demet = 0;
    char text[96];
    const char *verdict = readMx(state);
    if (!verdict) {
        const Rail mx = {"mx", "mx vote", "refused (mx.lvl absent)", "refused (mx.lvl has no 0x180)", state.mxFound,
                         &state.mxArc, state.mxIndex};
        verdict = voteArc(state, mx, 4, irq, status);
    }
    Window cc = {}, gpu = {};
    if (!verdict && !(mapWindow(cc, kGpuCc, kGpuCcBytes, true) && mapWindow(gpu, kGccGpuPage, kPage, true))) {
        verdict = "refused (windows unmapped)";
    }
    if (!verdict) {
        mode = mmioRead(cc, kPll1);
        opmode = mmioRead(cc, kPll1 + kPllOpmode);
        l = mmioRead(cc, kPll1 + kPllL);
        alpha = mmioRead(cc, kPll1 + kPllAlpha);
        user = mmioRead(cc, kPll1 + kPllUser);
        snprintf(text, sizeof(text), "mode %08x opmode %08x l %08x user %08x", mode, opmode, l, user);
        stepLine(4, 2, "pll1", text);
        verdict = pllOn(cc, mode, opmode, l, alpha, user, elapsed);
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "cmd %08x cfg %08x", mmioRead(cc, kGmuCmd), mmioRead(cc, kGmuCfg));
        stepLine(4, 3, "gmu rcg", text);
        const Rcg rcg = {kGmuCmd, kGmuCfg, kGmu260, "refused (gmu rcg root off)", "refused (gmu rcg no update)"};
        verdict = rcgOn(cc, rcg, command, config);
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "cxgmu %08x cxo %08x axi %08x memnoc %08x cxint %08x demet %08x",
                 mmioRead(cc, kCxGmu), mmioRead(cc, kCxo), mmioRead(gpu, kGpuAxi), mmioRead(gpu, kMemnocGfx),
                 mmioRead(cc, kHubCxInt), mmioRead(cc, kDemet));
        stepLine(4, 4, "gmu branches", text);
        const bool gmuOn = branchUp(cc, kCxGmu, kHaltVoted, cxGmu);
        const bool cxoOn = branchUp(cc, kCxo, kHaltVoted, cxo);
        branchUp(gpu, kGpuAxi, kHaltDelay, axi);
        cxInt = mmioRead(cc, kHubCxInt);
        demet = mmioRead(cc, kDemet);
        if (!gmuOn) {
            verdict = "refused (cx gmu off)";
        } else if (!cxoOn) {
            verdict = "refused (cxo off)";
        }
    }
    unmapWindow(cc);
    unmapWindow(gpu);
    snprintf(fields, size, "mx %08x %08x, pll1 %08x %08x %08x %08x %08x %u us, gmu rcg %08x %08x, branches %08x %08x "
             "%08x %08x %08x", irq, status, mode, opmode, l, alpha, user, elapsed, command, config, cxGmu, cxo, axi,
             cxInt, demet);
    return verdict ? verdict : "ok";
}

static const char *kitRefusal(ArmSmmu4KStatus status, const KitWords &words)
{
    switch (status) {
    case ArmSmmu4KSuccess:
        return nullptr;
    case ArmSmmu4KBusy:
        return words.busy;
    case ArmSmmu4KOverlap:
        return words.overlap;
    case ArmSmmu4KStateMismatch:
        return words.mismatch;
    case ArmSmmu4KFault:
        return words.fault;
    case ArmSmmu4KTimeout:
        return "refused (smmu sync timeout)";
    case ArmSmmu4KIoError:
        return "refused (smmu io)";
    default:
        return "refused (smmu layout)";
    }
}

static bool bufferOn(Buffer &buffer, uint32_t bytes, bool cached)
{
    const uint32_t capacity = (bytes + kCpuPage - 1) & ~(kCpuPage - 1);
    const IOOptionBits cache = cached ? kIOMapDefaultCache : kIOMapWriteCombineCache;
    const IOOptionBits options = static_cast<IOOptionBits>(kIODirectionInOut) |
                                 static_cast<IOOptionBits>(kIOMemoryMapperNone) |
                                 static_cast<IOOptionBits>(kIOMemoryPageable) | cache;
    buffer.memory = IOBufferMemoryDescriptor::inTaskWithOptions(nullptr, options, capacity, kCpuPage);
    if (buffer.memory && buffer.memory->prepare() != kIOReturnSuccess) {
        OSSafeReleaseNULL(buffer.memory);
    }
    if (!buffer.memory) {
        return false;
    }
    buffer.map = buffer.memory->createMappingInTask(kernel_task, 0, kIOMapAnywhere | cache);
    buffer.cpu = buffer.map ? reinterpret_cast<uint8_t *>(buffer.map->getVirtualAddress()) : nullptr;
    if (!buffer.cpu || buffer.map->getLength() != capacity) {
        return false;
    }
    for (uint32_t offset = 0; offset < capacity; offset += kGpuPage) {
        IOByteCount segment = 0;
        const uint64_t page = buffer.memory->getPhysicalSegment(offset, &segment, kIOMemoryMapperNone);
        if (!page || (page & (kGpuPage - 1)) || segment < kGpuPage || page > kOutputLimit - kGpuPage) {
            return false;
        }
        if (!cached) {
            flush_dcache64(page, kGpuPage, true);
        }
    }
    memset(buffer.cpu, 0, capacity);
    barrier();
    return true;
}

static bool tablesOn(Buffer &tables)
{
    const IOOptionBits options = static_cast<IOOptionBits>(kIODirectionInOut) |
                                 static_cast<IOOptionBits>(kIOMemoryMapperNone) |
                                 static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous);
    tables.memory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, options, kTableBytes,
                                                                     (kOutputLimit - 1) & ~(uint64_t)(kCpuPage - 1));
    if (tables.memory && tables.memory->prepare() != kIOReturnSuccess) {
        OSSafeReleaseNULL(tables.memory);
    }
    if (!tables.memory) {
        return false;
    }
    IOByteCount contiguous = 0;
    tables.cpu = static_cast<uint8_t *>(tables.memory->getBytesNoCopy());
    tables.physical = tables.memory->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
    if (!tables.cpu || !tables.physical || (tables.physical & (kGpuPage - 1)) || contiguous < kTableBytes ||
        tables.physical > kOutputLimit - kTableBytes) {
        return false;
    }
    memset(tables.cpu, 0, kTableBytes);
    return true;
}

static void bufferOff(Buffer &buffer)
{
    OSSafeReleaseNULL(buffer.map);
    if (buffer.memory) {
        buffer.memory->complete();
        OSSafeReleaseNULL(buffer.memory);
    }
    buffer = {};
}

static void gmuOff()
{
    for (auto &buffer : gmu.buffers) {
        bufferOff(buffer);
    }
    bufferOff(gmu.tables);
    unmapWindow(gmu.core);
    unmapWindow(gmu.rscc);
    unmapWindow(gmu.misc);
    unmapWindow(gmu.smmu);
}

static void firmwareOff()
{
    if (gmu.firmware) {
        IOFreeData(gmu.firmware, kFirmwareBytes);
        gmu.firmware = nullptr;
    }
}

static const char *memoryOn()
{
    size_t capacity = 0, count = 0, leaves = 0;
    for (const auto &extent : kExtents) {
        capacity += extent.bytes / kGpuPage;
    }
    for (unsigned index = 0; index < kBuffers; index++) {
        if (!bufferOn(gmu.buffers[index], kExtents[index].bytes, kExtents[index].cached)) {
            return "refused (no memory)";
        }
    }
    auto *ranges = static_cast<ArmSmmu4KRange *>(IOMallocData(capacity * sizeof(ArmSmmu4KRange)));
    if (!ranges || !tablesOn(gmu.tables)) {
        if (ranges) {
            IOFreeData(ranges, capacity * sizeof(ArmSmmu4KRange));
        }
        return "refused (no memory)";
    }
    for (unsigned index = 0; index < kBuffers; index++) {
        const Extent &extent = kExtents[index];
        const unsigned permissions = ArmSmmu4KRead | ArmSmmu4KWrite | ArmSmmu4KExecute |
                                     (extent.privileged ? ArmSmmu4KPrivileged : 0);
        const size_t first = count;
        for (uint32_t offset = 0; offset < extent.bytes; offset += kGpuPage) {
            IOByteCount segment = 0;
            const uint64_t page =
                gmu.buffers[index].memory->getPhysicalSegment(offset, &segment, kIOMemoryMapperNone);
            if (count > first && ranges[count - 1].physical + ranges[count - 1].bytes == page) {
                ranges[count - 1].bytes += kGpuPage;
            } else {
                ranges[count++] = {extent.iova + offset, page, kGpuPage, permissions, 0, 2};
            }
            leaves++;
        }
    }
    gmu.tableConfig = {32, 36, gmu.tables.physical, leaves};
    const ArmSmmu4KStatus built = ArmSmmu4KBuild(&gmu.tableConfig, ranges, count,
                                                 reinterpret_cast<uint64_t *>(gmu.tables.cpu), kTableBytes / kGpuPage,
                                                 &gmu.tableResult);
    IOFreeData(ranges, capacity * sizeof(ArmSmmu4KRange));
    if (built != ArmSmmu4KSuccess) {
        return "refused (tables)";
    }
    flush_dcache64(reinterpret_cast<addr64_t>(gmu.tables.cpu), kTableBytes, false);
    barrier();
    return nullptr;
}

static const char *levelFive(Ladder &, char *fields, size_t size)
{
    static const KitWords check = {"refused (smmu busy)", "refused (sid 5 routed)", "refused (smmu policy)",
                                   "refused (smmu global fault)"};
    static const KitWords program = {"refused (cb1 enabled)", "refused (sid 5 routed)", "refused (cb1 readback)",
                                     "refused (gmu smmu fault)"};
    static const KitWords attach = {"refused (smmu busy)", "refused (sid 5 routed)", "refused (route readback)",
                                    "refused (gmu smmu fault)"};
    char text[96];
    uint32_t id0 = 0, id1 = 0, id2 = 0, smr = 0, s2cr = 0, sgfsr = 0, sctlr = 0, tcr = 0, actlr = 0, fsr = 0;
    uint64_t ttbr0 = 0, far = 0;
    unsigned slot = 0, slots = 0, kitStatus = 0, kitPhase = 0;
    bool bankRead = false, programmed = false;
    const char *verdict = nullptr;
    if (!(mapWindow(gmu.core, kGmu, kGmuBytes, true) && mapWindow(gmu.rscc, kRscc, kRsccBytes, true) &&
          mapWindow(gmu.misc, kCxMisc, kCxMiscBytes, true))) {
        verdict = "refused (gmu unmapped)";
    }
    if (!verdict) {
        const uint32_t reset = mmioRead(gmu.core, kSysReset), hfi = mmioRead(gmu.core, kHfiStatus);
        const uint32_t init = mmioRead(gmu.core, kInitResult), tcm = mmioRead(gmu.misc, kTcmRet);
        const uint32_t busy = mmioRead(gmu.rscc, kRscSeqBusy);
        snprintf(text, sizeof(text), "reset %08x hfi %08x init %08x tcm %08x ao %08x info %08x busy %08x", reset, hfi,
                 init, tcm, mmioRead(gmu.core, kAoStatus), mmioRead(gmu.core, kHostInfo), busy);
        stepLine(5, 1, "gmu hold", text);
        if (reset > 1 || (hfi & 1) || init || tcm == 1 || busy) {
            verdict = "refused (gmu busy)";
        } else {
            mmioWrite(gmu.core, kSysReset, 1);
            barrier();
            if (mmioRead(gmu.core, kSysReset) != 1) {
                verdict = "refused (cm3 not held)";
            }
        }
    }
    if (!verdict && !mapWindow(gmu.smmu, kSmmu, kSmmuBytes, true)) {
        verdict = "refused (smmu unmapped)";
    }
    bool routed = false;
    if (!verdict) {
        id0 = mmioRead(gmu.smmu, 0x20);
        id1 = mmioRead(gmu.smmu, 0x24);
        id2 = mmioRead(gmu.smmu, 0x28);
        slots = id0 & 0xff;
        slot = slots;
        for (unsigned index = 0; index < slots; index++) {
            const uint32_t entry = mmioRead(gmu.smmu, kSmr + 4 * index);
            if (!(entry & kSmrValid)) {
                slot = slot == slots ? index : slot;
            } else if (!((kGmuSid ^ (entry & kSidMask)) & ~((entry >> 16) & kSidMask) & kSidMask)) {
                routed = true;
            }
        }
        smr = slot < slots ? mmioRead(gmu.smmu, kSmr + 4 * slot) : 0;
        s2cr = slot < slots ? mmioRead(gmu.smmu, kS2cr + 4 * slot) : 0;
        sgfsr = mmioRead(gmu.smmu, kSgfsr);
        const uint32_t irqs = gicEnabled(kIsEnabler22, kSmmuIrqs);
        snprintf(text, sizeof(text), "slot %u smr %08x s2cr %08x, sgfsr %08x", slot, smr, s2cr, sgfsr);
        stepLine(5, 2, "smmu bank", text);
        const uint32_t pages = 1u << (((id1 >> 28) & 7) + 1), stride = (id1 >> 31) ? 0x10000 : 0x1000;
        gmu.cb1 = (pages + kGmuBank) * stride;
        if (irqs == UINT32_MAX) {
            verdict = "refused (gicd unmapped)";
        } else if (routed) {
            verdict = "refused (sid 5 routed)";
        } else if (slot == slots) {
            verdict = "refused (no free slot)";
        } else if (irqs) {
            verdict = "refused (smmu irq enabled)";
        } else if ((id1 & 0xff) <= kGmuBank || gmu.cb1 > kSmmuBytes - 0x1000) {
            verdict = "refused (smmu layout)";
        } else {
            bankRead = true;
            if (mmioRead(gmu.smmu, gmu.cb1) & 1) {
                verdict = "refused (cb1 enabled)";
            }
        }
    }
    if (!verdict) {
        gmu.mmio = {gmu.smmu.base, kSmmuBytes};
        gmu.stream = {slot, static_cast<uint16_t>(kGmuSid)};
        ArmSmmu4KStreamResult streams = {};
        ArmSmmu4KStatus status = ArmSmmu4KBindMmio(&gmu.mmio, &gmu.io);
        if (status == ArmSmmu4KSuccess) {
            status = ArmSmmu4KCheckFaultedStreams(&gmu.io, &gmu.stream, 1, kGmuBank, &streams);
        }
        kitStatus = status;
        kitPhase = streams.phase;
        verdict = kitRefusal(status, check);
    }
    if (!verdict) {
        uint32_t total = 0;
        for (const auto &extent : kExtents) {
            total += extent.bytes;
        }
        snprintf(text, sizeof(text), "buffers %u bytes %08x, tables %u", (unsigned)kBuffers, total,
                 kTableBytes / kGpuPage);
        stepLine(5, 3, "gmu memory", text);
        verdict = memoryOn();
    }
    ArmSmmu4KContextImage image = {};
    if (!verdict) {
        gmu.context = {&gmu.tableConfig, nullptr, &gmu.tableResult, nullptr, id0, id2, 1, 1, 0, 1, 0};
        if (ArmSmmu4KEncodeContext(&gmu.context, &image) != ArmSmmu4KSuccess) {
            verdict = "refused (smmu layout)";
        }
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "ttbr0 %016llx tcr %08x mair %08x, actlr %08x", (unsigned long long)image.ttbr0,
                 image.tcr, image.mair0, mmioRead(gmu.smmu, gmu.cb1 + kCbActlr));
        stepLine(5, 4, "cb1 program", text);
        programmed = true;
        mmioWrite(gmu.smmu, gmu.cb1 + kCbActlr, kActlr);
        barrier();
        ArmSmmu4KProgramResult result = {};
        const ArmSmmu4KStatus status = ArmSmmu4KProgramDisabledContext(&gmu.io, kGmuBank, &gmu.context, 100000,
                                                                       &result);
        kitStatus = status;
        kitPhase = result.phase;
        verdict = kitRefusal(status, program);
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "slot %u smr %08x s2cr %08x", slot, mmioRead(gmu.smmu, kSmr + 4 * slot),
                 mmioRead(gmu.smmu, kS2cr + 4 * slot));
        stepLine(5, 5, "sid route", text);
        ArmSmmu4KStreamResult result = {};
        const ArmSmmu4KStatus status = ArmSmmu4KAttachStreams(&gmu.io, &gmu.route, &gmu.stream, 1, kGmuBank,
                                                              &gmu.context, &result);
        kitStatus = status;
        kitPhase = result.phase;
        verdict = kitRefusal(status, attach);
        if (!verdict && ((mmioRead(gmu.smmu, gmu.cb1 + kCbFsr) & kFsrFault) || mmioRead(gmu.smmu, kSgfsr))) {
            verdict = "refused (gmu smmu fault)";
        }
    }
    if (gmu.smmu.base) {
        sgfsr = mmioRead(gmu.smmu, kSgfsr);
        smr = slot < slots ? mmioRead(gmu.smmu, kSmr + 4 * slot) : 0;
        s2cr = slot < slots ? mmioRead(gmu.smmu, kS2cr + 4 * slot) : 0;
    }
    if (bankRead) {
        sctlr = mmioRead(gmu.smmu, gmu.cb1);
        tcr = mmioRead(gmu.smmu, gmu.cb1 + kCbTcr);
        ttbr0 = mmioRead64(gmu.smmu, gmu.cb1 + kCbTtbr0);
        actlr = mmioRead(gmu.smmu, gmu.cb1 + kCbActlr);
        fsr = mmioRead(gmu.smmu, gmu.cb1 + kCbFsr);
        far = mmioRead64(gmu.smmu, gmu.cb1 + kCbFar);
    }
    if (verdict && !programmed) {
        gmuOff();
    }
    snprintf(fields, size, "cb1 %08x %08x %016llx, actlr %08x, slot %u smr %08x s2cr %08x, fsr %08x far %016llx "
             "sgfsr %08x, kit %u %u", sctlr, tcr, (unsigned long long)ttbr0, actlr, slot, smr, s2cr, fsr,
             (unsigned long long)far, sgfsr, kitStatus, kitPhase);
    return verdict ? verdict : "ok";
}

static voidpf inflateAlloc(voidpf, uInt items, uInt size)
{
    const size_t bytes = (size_t)items * size + 16;
    uint8_t *block = static_cast<uint8_t *>(IOMalloc(bytes));
    if (!block) {
        return Z_NULL;
    }
    memcpy(block, &bytes, sizeof(bytes));
    return block + 16;
}

static void inflateFree(voidpf, voidpf address)
{
    uint8_t *block = static_cast<uint8_t *>(address) - 16;
    size_t bytes = 0;
    memcpy(&bytes, block, sizeof(bytes));
    IOFree(block, bytes);
}

static bool inflateEntry(const uint8_t *packed, uint64_t packedBytes, uint8_t *data, uint32_t bytes)
{
    z_stream stream = {};
    stream.zalloc = inflateAlloc;
    stream.zfree = inflateFree;
    stream.next_in = const_cast<Bytef *>(packed);
    stream.avail_in = (uInt)packedBytes;
    stream.next_out = data;
    stream.avail_out = bytes;
    if (inflateInit(&stream) != Z_OK) {
        return false;
    }
    const int result = inflate(&stream, Z_FINISH);
    inflateEnd(&stream);
    return result == Z_STREAM_END && stream.total_out == bytes && !stream.avail_in;
}

static const char *firmwareRead(const uint8_t *addon, uint64_t bytes, uint32_t entries)
{
    uint64_t at = 24;
    for (uint32_t index = 0; index < entries; index++) {
        if (at > bytes || bytes - at < 24) {
            return "refused (firmware absent)";
        }
        const uint32_t length = le32(addon + at), mode = le32(addon + at + 4);
        const uint64_t size = le64(addon + at + 8), packed = le64(addon + at + 16), name = at + 24;
        const uint64_t data = name + ((length + 7ull) & ~7ull);
        if (length < 2 || data > bytes || packed > bytes - data) {
            return "refused (firmware absent)";
        }
        at = data + ((packed + 7) & ~7ull);
        if (length != sizeof(kFirmwareName) || memcmp(addon + name, kFirmwareName, sizeof(kFirmwareName)) != 0) {
            continue;
        }
        if (mode != kFirmwareMode || size != kFirmwareBytes) {
            return "refused (firmware not pinned)";
        }
        gmu.firmware = static_cast<uint8_t *>(IOMallocData(kFirmwareBytes));
        if (!gmu.firmware) {
            return "refused (no memory)";
        }
        if (!inflateEntry(addon + data, packed, gmu.firmware, kFirmwareBytes)) {
            firmwareOff();
            return "refused (firmware not pinned)";
        }
        uint8_t digest[SHA256_DIGEST_LENGTH];
        SHA256_CTX hash;
        SHA256_Init(&hash);
        SHA256_Update(&hash, gmu.firmware, kFirmwareBytes);
        SHA256_Final(digest, &hash);
        char hex[2 * SHA256_DIGEST_LENGTH + 1];
        for (unsigned byte = 0; byte < SHA256_DIGEST_LENGTH; byte++) {
            snprintf(hex + 2 * byte, 3, "%02x", digest[byte]);
        }
        if (strcmp(hex, kFirmwareSha256) != 0) {
            firmwareOff();
            return "refused (firmware not pinned)";
        }
        return nullptr;
    }
    return "refused (firmware absent)";
}

static bool firmwareBlocks(bool load)
{
    for (uint32_t at = 0; at < kFirmwareBytes;) {
        if (kFirmwareBytes - at < 16) {
            return false;
        }
        const uint32_t address = le32(gmu.firmware + at), bytes = le32(gmu.firmware + at + 4);
        const uint8_t *data = gmu.firmware + at + 16;
        if (bytes > kFirmwareBytes - at - 16) {
            return false;
        }
        at += 16 + bytes;
        if (!bytes) {
            continue;
        }
        const Target *target = nullptr;
        for (const auto &candidate : kTargets) {
            if (address >= candidate.base && (uint64_t)address + bytes <= (uint64_t)candidate.base + candidate.bytes) {
                target = &candidate;
                break;
            }
        }
        if (!target || (target->buffer < 0 && (address & 3))) {
            return false;
        }
        if (!load) {
            continue;
        }
        const uint32_t offset = address - target->base;
        if (target->buffer < 0) {
            for (uint32_t word = 0; word + 4 <= bytes; word += 4) {
                mmioWrite(gmu.core, target->tcm + offset + word, le32(data + word));
            }
            if (bytes & 3) {
                uint8_t tail[4] = {};
                memcpy(tail, data + (bytes & ~3u), bytes & 3);
                mmioWrite(gmu.core, target->tcm + offset + (bytes & ~3u), le32(tail));
            }
        } else {
            memcpy(gmu.buffers[target->buffer].cpu + offset, data, bytes);
        }
    }
    return true;
}

static void rscOn()
{
    mmioWrite(gmu.rscc, kRscStatus0, 1u << 24);
    mmioWrite(gmu.rscc, kRscSlaveId, 1);
    mmioWrite(gmu.rscc, kRscTcsData, 0);
    mmioWrite(gmu.rscc, kRscTcsAddr, 0);
    mmioWrite(gmu.rscc, kRscTcsData + 8, 0);
    mmioWrite(gmu.rscc, kRscTcsAddr + 8, 0);
    mmioWrite(gmu.rscc, kRscTcsData + 16, 0x80000021);
    mmioWrite(gmu.rscc, kRscTcsAddr + 16, 0);
    mmioWrite(gmu.rscc, kRscOverride, 0);
    mmioWrite(gmu.rscc, kRscSeqStart, 0x4520);
    mmioWrite(gmu.rscc, kRscMatchLo, 0x4510);
    mmioWrite(gmu.rscc, kRscMatchHi, 0x4514);
    for (unsigned word = 0; word < sizeof(kRscSequence) / sizeof(kRscSequence[0]); word++) {
        mmioWrite(gmu.rscc, kRscSeqMem + 4 * word, kRscSequence[word]);
    }
    mmioWrite(gmu.pdc, kPdcSeqStart, 0);
    mmioWrite(gmu.pdc, kPdcEnable, 0x80000001);
    barrier();
}

static void hfiTable()
{
    const uint32_t iova = kExtents[kHfi].iova;
    const uint32_t words[] = {0, 6 * 4 + 2 * 12 * 4, 6, 12, 2, 2,
                              1, iova + 0x1000, 10u << 8, 0x1000 >> 2, 0, 0, 1, 1, 1, 0, 0, 0,
                              1, iova + 0x2000, (10u << 8) | 1, 0x1000 >> 2, 0, 0, 1, 1, 1, 0, 0, 0};
    memcpy(gmu.buffers[kHfi].cpu, words, sizeof(words));
    barrier();
}

static void loadOn()
{
    mmioWrite(gmu.core, kFalNext, 1);
    mmioWrite(gmu.core, kFal, 1);
    mmioWrite(gmu.misc, kTcmRet, 1);
    firmwareBlocks(true);
    flush_dcache64(reinterpret_cast<addr64_t>(gmu.buffers[kIcache].cpu), kExtents[kIcache].bytes, false);
    barrier();
    mmioWrite(gmu.core, kInitResult, 0);
    mmioWrite(gmu.core, kBootConfig, 2);
    hfiTable();
    mmioWrite(gmu.core, kQtblAddr, kExtents[kHfi].iova);
    mmioWrite(gmu.core, kQtblInfo, 1);
    mmioWrite(gmu.core, kFenceRange, kFence);
    mmioWrite(gmu.core, kCm3Cfg, 0x4052);
    mmioWrite(gmu.core, kGeneral10, kChipId);
    mmioWrite(gmu.core, kGeneral8,
              (kExtents[kLog].iova & 0xfffff000u) | ((kExtents[kLog].bytes / kGpuPage - 1) & 0xff));
    barrier();
}

static void faultReads(uint32_t *set)
{
    set[0] = mmioRead(gmu.core, kAoStatus);
    set[1] = mmioRead(gmu.core, kHostInfo);
    set[2] = mmioRead(gmu.smmu, gmu.cb1 + kCbFsr);
    set[3] = mmioRead(gmu.smmu, gmu.cb1 + kCbFar);
    set[4] = mmioRead(gmu.smmu, kSgfsr);
}

static const char *levelSix(Ladder &, char *fields, size_t size)
{
    char text[96];
    uint32_t version = 0, hfiVersion = 0, init = 0, status = 0, elapsed = 0, halt = 0, ack = 0;
    uint32_t early[5] = {}, late[5] = {};
    bool released = false, noInit = false, noStart = false;
    const uint8_t *addon = nullptr;
    uint64_t addonBytes = 0;
    const bool found = native_ram_block_gpu_addon(&addon, &addonBytes) && addon && addonBytes >= 24 &&
                       memcmp(addon, "NGPUADD2", 8) == 0 && le64(addon + 16) == addonBytes;
    const uint32_t entries = found ? le32(addon + 8) : 0;
    snprintf(text, sizeof(text), "addon %u bytes, entries %u", (unsigned)addonBytes, entries);
    stepLine(6, 1, "firmware", text);
    const char *verdict = found ? firmwareRead(addon, addonBytes, entries) : "refused (firmware absent)";
    if (!verdict && !firmwareBlocks(false)) {
        firmwareOff();
        verdict = "refused (firmware block)";
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "status0 %08x seq busy %08x", mmioRead(gmu.rscc, kRscStatus0),
                 mmioRead(gmu.rscc, kRscSeqBusy));
        stepLine(6, 2, "rscc", text);
        if (mapWindow(gmu.pdc, kGmuPdc, kPdcBytes, true)) {
            rscOn();
        } else {
            firmwareOff();
            verdict = "refused (pdc unmapped)";
        }
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "reset %08x tcm %08x init %08x", mmioRead(gmu.core, kSysReset),
                 mmioRead(gmu.misc, kTcmRet), mmioRead(gmu.core, kInitResult));
        stepLine(6, 3, "load", text);
        loadOn();
        firmwareOff();
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "qtbl %08x info %08x fence %08x cfg %08x", mmioRead(gmu.core, kQtblAddr),
                 mmioRead(gmu.core, kQtblInfo), mmioRead(gmu.core, kFenceRange), mmioRead(gmu.core, kCm3Cfg));
        stepLine(6, 4, "gbif", text);
        if (mapWindow(gmu.gbif, kGbifPage, kPage, true)) {
            halt = mmioRead(gmu.gbif, kGbifHalt);
            ack = mmioRead(gmu.gbif, kGbifHaltAck);
            for (uint32_t side = kQsbSide0; side <= kQsbSide3; side += 4) {
                mmioWrite(gmu.gbif, side, kQsbValue);
            }
            barrier();
        } else {
            verdict = "refused (gbif unmapped)";
        }
    }
    uint32_t irqs = 0;
    if (!verdict) {
        version = mmioRead(gmu.core, kFwVersion);
        irqs = gicEnabled(kIsEnabler10, kGmuIrqs);
        snprintf(text, sizeof(text), "halt %08x ack %08x, side0 %08x side3 %08x, version %08x, gic %x", halt, ack,
                 mmioRead(gmu.gbif, kQsbSide0), mmioRead(gmu.gbif, kQsbSide3), version, irqs);
        stepLine(6, 5, "cm3 start", text);
        if (irqs == UINT32_MAX) {
            verdict = "refused (gicd unmapped)";
        } else if (irqs) {
            verdict = "refused (gmu irq enabled)";
        }
    }
    if (!verdict) {
        mmioWrite(gmu.core, kSysBusConfig, 1);
        mmioWrite(gmu.core, kIcacheConfig, 1);
        mmioWrite(gmu.core, kDcacheConfig, 1);
        const bool old = version <= 0x20010004;
        const uint32_t mask = old ? UINT32_MAX : 0x1ff, value = old ? 0xbabeface : 0x100;
        mmioWrite(gmu.core, kAoMask, UINT32_MAX);
        mmioWrite(gmu.core, kHostMask, UINT32_MAX);
        mmioWrite(gmu.core, kAoClear, UINT32_MAX);
        mmioWrite(gmu.core, kHostClear, UINT32_MAX);
        mmioWrite(gmu.core, kSysReset, 1);
        mmioWrite(gmu.core, kGeneral9, 0);
        barrier();
        mmioWrite(gmu.core, kSysReset, 0);
        barrier();
        released = true;
        for (unsigned waited = 0; ((init = mmioRead(gmu.core, kInitResult)) & mask) != value && waited < 10000;
             waited += 100) {
            IODelay(100);
            elapsed += 100;
        }
        noInit = (init & mask) != value;
    }
    if (released && !noInit) {
        snprintf(text, sizeof(text), "init %08x ao %08x info %08x", init, mmioRead(gmu.core, kAoStatus),
                 mmioRead(gmu.core, kHostInfo));
        stepLine(6, 6, "hfi start", text);
        mmioWrite(gmu.core, kHfiInit, 1);
        barrier();
        for (unsigned waited = 0; !((status = mmioRead(gmu.core, kHfiStatus)) & 1) && waited < 10000; waited += 100) {
            IODelay(100);
            elapsed += 100;
        }
        noStart = !(status & 1);
    }
    if (released) {
        faultReads(early);
        IOSleep(1000);
        faultReads(late);
        hfiVersion = mmioRead(gmu.core, kHfiVersion);
        const bool smmuFault = (early[2] & kFsrFault) || early[4] || (late[2] & kFsrFault) || late[4];
        const bool gmuFault = (early[0] & kAoFaults) || (early[1] & kCm3Fault) || (late[0] & kAoFaults) ||
                              (late[1] & kCm3Fault);
        if (smmuFault) {
            verdict = "refused (gmu smmu fault)";
        } else if (gmuFault) {
            verdict = "refused (gmu fault)";
        } else if (noInit) {
            verdict = "refused (cm3 no init)";
        } else if (noStart) {
            verdict = "refused (hfi no start)";
        }
    }
    snprintf(fields, size, "fw %08x hfi %08x, init %08x status %08x, gmu %08x %08x, smmu %08x %08x %08x, 1 s gmu %08x "
             "%08x, smmu %08x %08x %08x, %u us", version, hfiVersion, init, status, early[0], early[1], early[2],
             early[3], early[4], late[0], late[1], late[2], late[3], late[4], elapsed);
    return verdict ? verdict : "ok";
}

static void runLadder(void *, wait_result_t)
{
    static const char *(*const levels[kMaxLevel])(Ladder &, char *, size_t) = {levelOne, levelTwo, levelThree,
                                                                                 levelFour, levelFive, levelSix};
    char fields[224];
    IOSleep(10000);
    for (unsigned level = 1; level <= ladder.last; level++) {
        if (level != 3) {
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
