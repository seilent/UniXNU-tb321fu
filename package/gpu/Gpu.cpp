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
#include "Gpu.h"
#include "NativeAdrenoCpInit.h"
#include "NativeAdrenoGpuContext.h"
#include "../touch/TouchProtocol.h"
#include "../wifi/PcieWords.h"

using namespace tb321fu;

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
static const uint32_t kCmdStatus = 0x40, kResponse = 0x44, kAmcMode = 1u << 16, kAmcTrigger = 1u << 24;
static const uint32_t kMsgRead = 8u | (1u << 8), kMsgWrite = kMsgRead | (1u << 16);
static const uint32_t kIssued = 1u << 8, kCompleted = 1u << 16, kVrmSlave = 4;
static const uint32_t kCmdStride = 0x18, kRespReq = 1u << 8, kRscMajor = 3;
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
static const uint32_t kQtblAddr = 0x14614, kHfiInit = 0x14618, kHostClear = 0x14644;
static const uint32_t kGeneral8 = 0x14734, kGeneral9 = 0x14738, kGeneral10 = 0x1473c;
static const uint32_t kAoClear = 0x24c10, kAoMask = 0x24c18, kFenceRange = 0x24c44;
static const uint32_t kHostMask = 0x1464c;
static const uint32_t kAoFaults = (1u << 0) | (1u << 3) | (1u << 5), kCm3Fault = 1u << 23;
static const uint32_t kRscStatus0 = 0x010, kRscSeqStart = 0x020, kRscMatchLo = 0x024, kRscMatchHi = 0x028;
static const uint32_t kRscSlaveId = 0x02c, kRscTcsAddr = 0x034, kRscTcsData = 0x038, kRscOverride = 0x400;
static const uint32_t kRscSeqBusy = 0x404, kRscSeqMem = 0x550, kPdcEnable = 0x4500, kPdcSeqStart = 0x4520;
static const uint32_t kRscSequence[] = {0xeaaae5a0, 0xe1a1ebab, 0xa2e0a581, 0xecac82e2, 0x0020edad};
static const uint32_t kTcmRet = 0xe4, kQsbSide0 = 0x00c, kQsbSide3 = 0x018, kGbifHalt = 0x114, kGbifHaltAck = 0x118;
static const uint32_t kQsbValue = 0x00071620, kFence = (1u << 31) | (0x32u << 18) | 0x8a0, kChipId = 0x07090100;
static const uint32_t kSmr = 0x800, kS2cr = 0xc00, kSmrValid = 1u << 31, kSidMask = 0x7fff;
static const uint32_t kCbActlr = 0x04, kCbTtbr0 = 0x20, kCbTcr = 0x30;
static const uint32_t kActlr = 0x32b, kGmuSid = 5, kGmuBank = 1;
static const uint32_t kGpuPage = 0x1000, kCpuPage = 0x4000, kTableBytes = 0xd000;
static const uint32_t kFirmwareMode = 0644, kFirmwareBytes = 78588;
__attribute__((used)) static const char kFirmwareName[] = "firmware/gmu_gen70900.bin";
__attribute__((used)) static const char kFirmwareSha256[] =
    "9685f62c42543befcaee68d25355e16bf55cdb0d573bddcc9f6633f59eec3f72";
static const unsigned kMaxLevel = 10, kArcLevels = 32;

static const uint32_t kGxCfgGdscr = 0x9060, kGdscDone = 1u << 16;
static const uint32_t kOobSet = 1u << 30, kFenceCtrl = 0x24c40, kFenceStatus = 0x24c4c;
static const uint32_t kCxBusyStatus = 0x24c30, kCxBusyMask = 0x24c38, kUnmaskedStatus = 0x24c54, kSwFuse = 0x1000;
static const uint32_t kCgcMode = 0x24c24, kCgcDelay = 0x24c28, kCgcHyst = 0x24c2c;
static const uint32_t kPowerEnable = 0x14100, kPowerSelect0 = 0x14104, kPowerSelect1 = 0x14108;
static const uint32_t kHfiQueueDwords = 1024, kHfiAckDwords = 19, kHfiErrorId = 100, kHfiPerfTable = 4;
static const uint32_t kHfiBwTable = 3, kHfiCoreFwStart = 14, kHfiStart = 10, kHfiPerfVote = 30;
static const uint32_t kGpuLevels = 12, kGmuLevels = 3, kBwLevels = 7, kBcms = 4, kDdrBcms = 3, kAcv = 2, kBcmSlave = 5;
static const uint32_t kPerfDwords = 59, kBwDwords = 160, kPerfmode = 1u << 2, kPerfmodeBw = 10687500;
static const uint32_t kAbShare = 25, kMaxAbVote = 0xfffe, kAbEnable = 1u << 8;
static const uint32_t kGpuOpp[kGpuLevels][3] = {{0, 0, 0},
                                                {231000, 52, 2136718},
                                                {310000, 56, 2136718},
                                                {366000, 60, 6074218},
                                                {422000, 64, 8171875},
                                                {500000, 80, 8171875},
                                                {578000, 128, 8171875},
                                                {629000, 144, 10687500},
                                                {680000, 192, 12449218},
                                                {720000, 224, 12449218},
                                                {770000, 256, 12449218},
                                                {834000, 320, 14398437}};
static const uint32_t kGmuOpp[kGmuLevels][2] = {{0, 0}, {260000, 64}, {625000, 128}};
static const uint32_t kBandwidths[kBwLevels] = {0, 2136718, 6074218, 8171875, 10687500, 12449218, 14398437};
static const uint32_t kBusWidths[kDdrBcms] = {16, 4, 1};
static const uint64_t kGpu = 0x03d00000, kGpuBytes = 0x40000, kTrapBase = 0x1fffffffff000ull;
static const uint32_t kRRbbmGbifHalt = 0x16, kRTsbCntl = 0xf803, kRTsbBase = 0xf800, kRTsbSize = 0xf802;
static const uint32_t kRClockGlobal = 0xad, kRCgcLoad = 0x11e, kRCgcTrig = 0x11f, kRCgcStatus = 0x122, kRQos = 0x11;
static const uint32_t kRUcheGbif = 0xe3a, kRBusyMasked = 0x50b, kRTrapBase = 0xe09, kRWriteThru = 0xe07;
static const uint32_t kRGmemMin = 0xe0b, kRGmemMax = 0xe0d, kRCacheWays = 0xe17, kRCpAhb = 0x98d, kRPerfCntl = 0x500;
static const uint32_t kRRbNc = 0x8e08, kRTpl1Nc = 0xb604, kRSpNc = 0xae02, kRAperture = 0xa00;
static const uint32_t kRGrasNc = 0x8602, kRUcheMode = 0xe01, kRRbbmNc = 0x534, kRHangCntl = 0x1f, kRClientPf = 0xe19;
static const uint32_t kRProtectCntl = 0x84f, kRProtect = 0x850, kRCmdqConfig = 0xe3c, kRApriv = 0x844;
static const uint32_t kRBvApriv = 0xad0, kRLpacApriv = 0xb31, kRRbCmpEco = 0x8e28, kRTpl1Eco = 0xb602;
static const uint32_t kRStatus3 = 0x213, kRSqeBase = 0x830, kRBvRptrAddr = 0xa98, kRSqeCntl = 0x808;
static const uint32_t kProtect[] = {0x13fc0000, 0x160050b, 0x8000050e, 0x80000510, 0x80000534, 0x27405fb, 0x87a40699,
                                    0x802008a0, 0x809008ab, 0x800408de, 0x52c08e7, 0x81340900, 0x82c8098d,
                                    0x86f80a41, 0x80040df0, 0x80000e01, 0x80200e07, 0x830c3c00, 0x7ffc3cc4,
                                    0x873c8630, 0x80008e00, 0x80008e08, 0x807c8e50, 0x8a008e80, 0x876c9624,
                                    0x80009e40, 0x80349e64, 0x861c9e78, 0x873ca630, 0x8000ae02, 0x803cae50,
                                    0x800cae66, 0x800cae6f, 0x800cb604, 0xbffcec00, 0x7ffcfc00, 0x814d8400, 0x118454,
                                    0xfffd8459, 0xfffda459, 0xfffdc459, 0x910df400, 0x1edf844, 0x8001f860,
                                    0x80a9f878, 0, 0, 0x8001f8c0};
static const uint32_t kPwrupRegs[] = {0xe09, 0xe0a, 0xe07, 0xe08, 0xe0b, 0xe0c, 0xe0d, 0xe0e, 0xe17, 0xe01, 0x8e08,
                                      0x8e28, 0x8e50, 0xe3a, 0xe19, 0xb602};
static const uint32_t kIfpcRegs[] = {0xb608, 0xb609, 0xb60a, 0xb60b, 0xb60c, 0x500, 0xb604, 0xae02, 0x843, 0x84f,
                                     0x850, 0x851, 0x852, 0x853, 0x854, 0x855, 0x856, 0x857, 0x858, 0x859, 0x85a,
                                     0x85b, 0x85c, 0x85d, 0x85e, 0x85f, 0x860, 0x861, 0x862, 0x863, 0x864, 0x865,
                                     0x866, 0x867, 0x868, 0x869, 0x86a, 0x86b, 0x86c, 0x86d, 0x86e, 0x86f, 0x870,
                                     0x871, 0x872, 0x873, 0x874, 0x875, 0x876, 0x877, 0x878, 0x879, 0x87a, 0x87b,
                                     0x87c, 0x87d, 0x87e, 0x87f};
static const uint32_t kCpInitDwords = 10, kCpAsid = 2, kCb0Irq = 1u << 5, kGpuIrq = 1u << 12;
static const size_t kCpBytes[kCpBuffers] = {0x15000, GpuRingBytes, GpuPageBytes, GpuPageBytes, GpuPageBytes};
static const uint64_t kScmGpuInitRegs = 0x42002801, kScmIsAvailable = 0x42000601, kScmApertureCall = 0x02000c1b;
static const uint64_t kScmSmc64 = 0x40000000, kScmInterrupted = 1, kGpuInitRegs = 0x9;
static const int64_t kScmBusy = -12;
static const uint32_t kSqeMode = 0644, kSqeBytes = 85364;
__attribute__((used)) static const char kSqeName[] = "firmware/gen70900_sqe.fw";
__attribute__((used)) static const char kSqeSha256[] =
    "f756bafe5f69a87161c7c53385386374a791861a574c244e845baba677993842";
static const uint32_t kZapMode = 0644, kZapBytes = 12088;
__attribute__((used)) static const char kZapName[] = "firmware/gen70900_zap.mbn";
__attribute__((used)) static const char kZapSha256[] =
    "50d71a72a54155d5e8bd178151d333320b5b628fd17bc0da69691e2b5aeb227d";
static const uint64_t kZapBase = 0x9b09a000, kScmPasInit = 0x42000201;
static const uint64_t kScmPasMem = 0x42000202, kScmPasAuth = 0x42000205, kScmPasAuthId = 0x02000205;
static const uint32_t kZapRegion = 0x2000, kZapPas = 13, kPtLoad = 1, kMdtType = 0x07000000, kMdtHash = 0x02000000;
static const uint32_t kMdtRelocatable = 1u << 27, kSecureMode = 0x70e60001, kSecureDwords = 12;
static const uint32_t kUnmaskedFaults = 0xffed7efe, kVoteMax = 0x3fff;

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

struct Extent {
    uint32_t iova, bytes;
    bool cached;
    unsigned permissions;
};

static const unsigned kReadWriteExecute = ArmSmmu4KRead | ArmSmmu4KWrite | ArmSmmu4KExecute;
static const Extent kExtents[kBuffers] = {{0x00004000, 0x00ffc000, true, kReadWriteExecute | ArmSmmu4KPrivileged},
                                          {0x60000000, 0x4000, false, kReadWriteExecute | ArmSmmu4KPrivileged},
                                          {0x60004000, 0x4000, false, kReadWriteExecute},
                                          {0x60008000, 0x4000, false, kReadWriteExecute},
                                          {0x60400000, 0x7000, false, kReadWriteExecute | ArmSmmu4KPrivileged}};

struct Target {
    uint32_t base, bytes, tcm;
    int buffer;
};

static const Target kTargets[] = {{0x00000000, 0x4000, kItcm, -1}, {0x10004000, 0x4000, kDtcm, -1},
                                  {0x00004000, 0x00ffc000, 0, kIcache}, {0x60000000, 0x4000, 0, kDummy}};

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

struct Entry {
    uint32_t address;
    size_t length, aux;
};

struct Votes {
    unsigned gfx, sec, cx;
    uint32_t gx[kGpuLevels], cxVotes[kGmuLevels], bcm[kBcms], ddr[kBwLevels][kDdrBcms];
};

struct Command {
    uint32_t msgId, address, data;
};

struct Bcm {
    const char *name;
    uint32_t busWidth, enable;
};

struct Zap {
    uint32_t header, hash, hashOffset, span, base, paddr, filesz, memsz, flags, copy, zero;
    bool relocate;
};

struct Pas {
    unsigned calls;
    int64_t x0;
    uint64_t x1;
};

struct Vote {
    uint32_t done, y;
    unsigned bcm;
    bool low;
};

struct Ledger {
    const char *name, *file;
    uint32_t line, word;
    bool done;
};

static const Pin kGmuPin = {kFirmwareName, sizeof(kFirmwareName), kFirmwareMode, kFirmwareBytes, kFirmwareSha256,
                            "refused (firmware absent)", "refused (firmware not pinned)"};
static const Pin kSqePin = {kSqeName, sizeof(kSqeName), kSqeMode, kSqeBytes, kSqeSha256, "refused (sqe absent)",
                            "refused (sqe not pinned)"};
static const Pin kZapPin = {kZapName, sizeof(kZapName), kZapMode, kZapBytes, kZapSha256, "refused (zap absent)",
                            "refused (zap not pinned)"};
static const unsigned kCryptoBcms = 7;
static const Bcm kCrypto[kCryptoBcms] = {{"CE0", 8, 0},  {"SN3", 16, 0}, {"SN0", 16, 0}, {"SH1", 0, 1},
                                         {"SH0", 16, 0}, {"ACV", 0, 1},  {"MC0", 4, 0}};

static Ladder ladder;
static Ledger appsLedger[] = {{"CE0", nullptr, 0, 0, false}, {"SN3", nullptr, 0, 0, false},
                              {"SN0", nullptr, 0, 0, false}, {"SH1", nullptr, 0, 0, false},
                              {"SH0", nullptr, 0, 0, false}, {"ACV", nullptr, 0, 0, false},
                              {"MC0", nullptr, 0, 0, false}, {"QUP1", nullptr, 0, 0, false},
                              {"CN0", nullptr, 0, 0, false}, {"SN2", nullptr, 0, 0, false}};

namespace tb321fu {
Gmu gmu;
NativeAdrenoRing cpRing;
}

extern "C" {
volatile uint32_t native_gpu_ladder[2];
}

extern "C" int native_ram_block_gpu_addon(const uint8_t **data, uint64_t *bytes);
extern "C" void flush_dcache64(addr64_t addr, unsigned count, int phys);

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

void tb321fu::unmapWindow(Window &window)
{
    OSSafeReleaseNULL(window.map);
    OSSafeReleaseNULL(window.descriptor);
    window.base = nullptr;
}

bool tb321fu::mapWindow(Window &window, uint64_t physical, uint64_t bytes, bool writable)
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

uint32_t tb321fu::gicEnabled(uint32_t offset, uint32_t bits)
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

bool tb321fu::clockReady(uint32_t value, Halt halt)
{
    return value != UINT32_MAX &&
           ((halt == kHaltVotedHwcg && (value & kHwcg)) || !(value & kClockOff) || (value & kNocFsm) == kNocOn);
}

bool tb321fu::branchWait(const Window &window, uint32_t offset, Halt halt, uint32_t &value)
{
    for (unsigned polls = 0; polls < 200; polls++) {
        value = mmioRead(window, offset);
        if (value == UINT32_MAX) {
            return false;
        }
        if (clockReady(value, halt)) {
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

static bool rscLayout(const Ladder &state, unsigned count)
{
    const uint32_t major = (state.rscId >> 16) & 0xff, tcsCount = (state.rscConfig >> 12) & 0x3f;
    const uint32_t commands = (state.rscConfig >> 27) & 0x1f;
    return major == kRscMajor && tcsCount && commands >= count;
}

static bool commandDone(const Command &command, uint32_t status)
{
    const uint32_t needed = kIssued | ((command.msgId & kRespReq) ? kCompleted : 0);
    return (status & needed) == needed;
}

static Ledger *ledgerRow(const char *name)
{
    for (Ledger &row : appsLedger) {
        if (!strcmp(row.name, name)) {
            return &row;
        }
    }
    return nullptr;
}

static void ledgerWrite(const char *name, const Command &command, uint32_t status, const char *verdict, uint32_t line)
{
    Ledger *row = ledgerRow(name);
    if (!row) {
        return;
    }
    row->done = !verdict && commandDone(command, status);
    if (row->done) {
        row->word = command.data;
        row->file = __FILE_NAME__;
        row->line = line;
    }
}

static const char *tcsSend(Ladder &state, const Window &rsc, const Command *commands, unsigned count, uint32_t &irq,
                           uint32_t *status, uint32_t *response = nullptr)
{
    state.rscIrqs = gicEnabled(kIsEnabler1, kRscIrqs);
    if (state.rscIrqs) {
        return state.rscIrqs == UINT32_MAX ? "refused (gicd unmapped)" : "refused (apps_rsc irq enabled)";
    }
    state.irqEnable = mmioRead(rsc, kTcs + kIrqEnable);
    state.irqStatus = mmioRead(rsc, kTcs + kIrqStatus);
    state.tcsControl = mmioRead(rsc, kTcs + kControl);
    state.tcsStatus = mmioRead(rsc, kTcs + kStatus);
    state.tcsEnable = mmioRead(rsc, kTcs + kCmdEnable);
    if (!(state.irqEnable & 1u) || (state.irqStatus & 1u) || !state.tcsStatus || (state.tcsControl & kAmcTrigger) ||
        state.tcsEnable) {
        return "refused (tcs0 busy)";
    }
    uint32_t enable = 0;
    for (unsigned index = 0; index < count; index++) {
        const uint32_t slot = kTcs + kCmdStride * index;
        mmioWrite(rsc, slot + kMsgId, commands[index].msgId);
        mmioWrite(rsc, slot + kAddr, commands[index].address);
        mmioWrite(rsc, slot + kData, commands[index].data);
        enable |= 1u << index;
    }
    enable |= mmioRead(rsc, kTcs + kCmdEnable);
    mmioWrite(rsc, kTcs + kCmdEnable, enable);
    bool same = mmioRead(rsc, kTcs + kCmdEnable) == enable;
    for (unsigned index = 0; same && index < count; index++) {
        same = mmioRead(rsc, kTcs + kCmdStride * index + kAddr) == commands[index].address;
    }
    if (!same) {
        mmioWrite(rsc, kTcs + kCmdEnable, 0);
        return "refused (tcs0 readback)";
    }
    uint32_t control = mmioRead(rsc, kTcs + kControl) & ~kAmcTrigger;
    if (!mmioWriteSync(rsc, kTcs + kControl, control) || !mmioWriteSync(rsc, kTcs + kControl, control & ~kAmcMode) ||
        !mmioWriteSync(rsc, kTcs + kControl, kAmcMode)) {
        mmioWrite(rsc, kTcs + kCmdEnable, 0);
        return "refused (tcs0 control stuck)";
    }
    mmioWrite(rsc, kTcs + kControl, kAmcMode | kAmcTrigger);
    for (unsigned waited = 0; waited < 1000000 && !((irq = mmioRead(rsc, kTcs + kIrqStatus)) & 1u); waited += 10) {
        IODelay(10);
    }
    for (unsigned index = 0; index < count; index++) {
        status[index] = mmioRead(rsc, kTcs + kCmdStatus + kCmdStride * index);
    }
    if (!(irq & 1u)) {
        return "refused (vote no done)";
    }
    if (response) {
        *response = mmioRead(rsc, kTcs + kResponse);
    }
    control = mmioRead(rsc, kTcs + kControl) & ~kAmcTrigger;
    mmioWriteSync(rsc, kTcs + kControl, control);
    mmioWriteSync(rsc, kTcs + kControl, control & ~kAmcMode);
    mmioWrite(rsc, kTcs + kCmdEnable, 0);
    mmioWrite(rsc, kTcs + kIrqClear, 1u);
    for (unsigned index = 0; !response && index < count; index++) {
        if (!commandDone(commands[index], status[index])) {
            return "refused (vote not completed)";
        }
    }
    return nullptr;
}

static const char *voteArc(Ladder &state, const Rail &rail, unsigned level, uint32_t &irq, uint32_t &status)
{
    if (!rscLayout(state, 1)) {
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
    const Command command = {kMsgWrite, rail.arc->address, rail.index};
    const char *verdict = tcsSend(state, rsc, &command, 1, irq, &status);
    unmapWindow(rsc);
    return verdict;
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

static bool tablesOn(Buffer &tables, uint32_t bytes, uint64_t limit)
{
    const IOOptionBits options = static_cast<IOOptionBits>(kIODirectionInOut) |
                                 static_cast<IOOptionBits>(kIOMemoryMapperNone) |
                                 static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous);
    tables.memory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, options, bytes,
                                                                     (limit - 1) & ~(uint64_t)(kCpuPage - 1));
    if (tables.memory && tables.memory->prepare() != kIOReturnSuccess) {
        OSSafeReleaseNULL(tables.memory);
    }
    if (!tables.memory) {
        return false;
    }
    IOByteCount contiguous = 0;
    tables.cpu = static_cast<uint8_t *>(tables.memory->getBytesNoCopy());
    tables.physical = tables.memory->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
    if (!tables.cpu || !tables.physical || (tables.physical & (kGpuPage - 1)) || contiguous < bytes ||
        tables.physical > limit - bytes) {
        return false;
    }
    memset(tables.cpu, 0, bytes);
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

static const char *memoryOn(Buffer *buffers, const Extent *extents, unsigned extentCount, Buffer &tables,
                            uint32_t tableBytes, unsigned inputBits, ArmSmmu4KConfig &config, ArmSmmu4KResult &result)
{
    size_t capacity = 0, count = 0, leaves = 0;
    for (unsigned index = 0; index < extentCount; index++) {
        capacity += extents[index].bytes / kGpuPage;
    }
    for (unsigned index = 0; index < extentCount; index++) {
        if (!bufferOn(buffers[index], extents[index].bytes, extents[index].cached)) {
            return "refused (no memory)";
        }
    }
    auto *ranges = static_cast<ArmSmmu4KRange *>(IOMallocData(capacity * sizeof(ArmSmmu4KRange)));
    if (!ranges || !tablesOn(tables, tableBytes, kOutputLimit)) {
        if (ranges) {
            IOFreeData(ranges, capacity * sizeof(ArmSmmu4KRange));
        }
        return "refused (no memory)";
    }
    for (unsigned index = 0; index < extentCount; index++) {
        const Extent &extent = extents[index];
        const size_t first = count;
        for (uint32_t offset = 0; offset < extent.bytes; offset += kGpuPage) {
            IOByteCount segment = 0;
            const uint64_t page = buffers[index].memory->getPhysicalSegment(offset, &segment, kIOMemoryMapperNone);
            if (count > first && ranges[count - 1].physical + ranges[count - 1].bytes == page) {
                ranges[count - 1].bytes += kGpuPage;
            } else {
                ranges[count++] = {extent.iova + offset, page, kGpuPage, extent.permissions, 0, 2};
            }
            leaves++;
        }
    }
    config = {inputBits, 36, tables.physical, leaves};
    const ArmSmmu4KStatus built = ArmSmmu4KBuild(&config, ranges, count, reinterpret_cast<uint64_t *>(tables.cpu),
                                                 tableBytes / kGpuPage, &result);
    IOFreeData(ranges, capacity * sizeof(ArmSmmu4KRange));
    if (built != ArmSmmu4KSuccess) {
        return "refused (tables)";
    }
    flush_dcache64(reinterpret_cast<addr64_t>(tables.cpu), tableBytes, false);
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
    char text[128];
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
        verdict = memoryOn(gmu.buffers, kExtents, kBuffers, gmu.tables, kTableBytes, 32, gmu.tableConfig,
                           gmu.tableResult);
    }
    ArmSmmu4KContextImage image = {};
    if (!verdict) {
        gmu.context = {&gmu.tableConfig, nullptr, &gmu.tableResult, nullptr, id0, id2, 1, 1, 0, 1, 0};
        if (ArmSmmu4KEncodeContext(&gmu.context, &image) != ArmSmmu4KSuccess) {
            verdict = "refused (smmu layout)";
        }
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "ttbr0 %016llx tcr %08x mair %08x, actlr %08x, fsr %08x far %016llx",
                 (unsigned long long)image.ttbr0, image.tcr, image.mair0, mmioRead(gmu.smmu, gmu.cb1 + kCbActlr),
                 mmioRead(gmu.smmu, gmu.cb1 + kCbFsr), (unsigned long long)mmioRead64(gmu.smmu, gmu.cb1 + kCbFar));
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

const char *tb321fu::firmwareRead(const uint8_t *addon, uint64_t bytes, uint32_t entries, const Pin &pin,
                                  uint8_t *&out)
{
    uint64_t at = 24;
    for (uint32_t index = 0; index < entries; index++) {
        if (at > bytes || bytes - at < 24) {
            return pin.absent;
        }
        const uint32_t length = le32(addon + at), mode = le32(addon + at + 4);
        const uint64_t size = le64(addon + at + 8), packed = le64(addon + at + 16), name = at + 24;
        const uint64_t data = name + ((length + 7ull) & ~7ull);
        if (length < 2 || data > bytes || packed > bytes - data) {
            return pin.absent;
        }
        at = data + ((packed + 7) & ~7ull);
        if (length != pin.nameBytes || memcmp(addon + name, pin.name, pin.nameBytes) != 0) {
            continue;
        }
        if (mode != pin.mode || size != pin.bytes) {
            return pin.notPinned;
        }
        out = static_cast<uint8_t *>(IOMallocData(pin.bytes));
        if (!out) {
            return "refused (no memory)";
        }
        uint8_t digest[SHA256_DIGEST_LENGTH];
        char hex[2 * SHA256_DIGEST_LENGTH + 1] = {};
        if (inflateEntry(addon + data, packed, out, pin.bytes)) {
            SHA256_CTX hash;
            SHA256_Init(&hash);
            SHA256_Update(&hash, out, pin.bytes);
            SHA256_Final(digest, &hash);
            for (unsigned byte = 0; byte < SHA256_DIGEST_LENGTH; byte++) {
                snprintf(hex + 2 * byte, 3, "%02x", digest[byte]);
            }
        }
        if (strcmp(hex, pin.sha256) != 0) {
            IOFreeData(out, pin.bytes);
            out = nullptr;
            return pin.notPinned;
        }
        return nullptr;
    }
    return pin.absent;
}

const char *tb321fu::addonText(const char *name, size_t nameBytes, uint32_t mode, uint32_t limit, uint8_t *&out,
                               uint32_t &bytes)
{
    const uint8_t *addon = nullptr;
    uint64_t addonBytes = 0;
    uint32_t entries = 0;
    if (!addonFind(addon, addonBytes, entries)) {
        return "no addon";
    }
    uint64_t at = 24;
    for (uint32_t index = 0; index < entries; index++) {
        if (at > addonBytes || addonBytes - at < 24) {
            return "addon cut short";
        }
        const uint32_t length = le32(addon + at), found = le32(addon + at + 4);
        const uint64_t size = le64(addon + at + 8), packed = le64(addon + at + 16), text = at + 24;
        const uint64_t data = text + ((length + 7ull) & ~7ull);
        if (length < 2 || data > addonBytes || packed > addonBytes - data) {
            return "addon cut short";
        }
        at = data + ((packed + 7) & ~7ull);
        if (length != nameBytes || memcmp(addon + text, name, nameBytes) != 0) {
            continue;
        }
        if (found != mode || !size || size > limit) {
            return "file of another mode or size";
        }
        out = static_cast<uint8_t *>(IOMallocData(limit));
        if (!out) {
            return "no memory";
        }
        if (!inflateEntry(addon + data, packed, out, static_cast<uint32_t>(size))) {
            IOFreeData(out, limit);
            out = nullptr;
            return "file does not unpack";
        }
        bytes = static_cast<uint32_t>(size);
        return nullptr;
    }
    return "no such file in the addon";
}

bool tb321fu::addonFind(const uint8_t *&addon, uint64_t &bytes, uint32_t &entries)
{
    const bool found = native_ram_block_gpu_addon(&addon, &bytes) && addon && bytes >= 24 &&
                       memcmp(addon, "NGPUADD2", 8) == 0 && le64(addon + 16) == bytes;
    entries = found ? le32(addon + 8) : 0;
    return found;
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
    const uint32_t words[] = {0, 6 * 4 + 3 * 12 * 4, 6, 12, 3, 3,
                              1, iova + 0x1000, 10u << 8, 0x1000 >> 2, 0, 0, 1, 1, 1, 0, 0, 0,
                              1, iova + 0x2000, (10u << 8) | 1, 0x1000 >> 2, 0, 0, 1, 1, 1, 0, 0, 0,
                              1, iova + 0x3000, (10u << 8) | 2, 0x1000 >> 2, 0, 0, 1, 1, 1, 0, 0, 0};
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

static const char *levelSix(Ladder &, char *fields, size_t size)
{
    char text[96];
    uint32_t version = 0, hfiVersion = 0, init = 0, status = 0, elapsed = 0, halt = 0, ack = 0;
    uint32_t early[5] = {}, late[5] = {};
    bool released = false, noInit = false, noStart = false;
    const uint8_t *addon = nullptr;
    uint64_t addonBytes = 0;
    uint32_t entries = 0;
    const bool found = addonFind(addon, addonBytes, entries);
    snprintf(text, sizeof(text), "addon %u bytes, entries %u", (unsigned)addonBytes, entries);
    stepLine(6, 1, "firmware", text);
    const char *verdict = found ? firmwareRead(addon, addonBytes, entries, kGmuPin, gmu.firmware) : kGmuPin.absent;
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
        for (unsigned waited = 0; ((init = mmioRead(gmu.core, kInitResult)) & mask) != value && waited < 100000;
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

static uint32_t hfiQueue(unsigned queue, unsigned word)
{
    return reinterpret_cast<volatile uint32_t *>(gmu.buffers[kHfi].cpu)[6 + 12 * queue + word];
}

static void hfiQueueSet(unsigned queue, unsigned word, uint32_t value)
{
    reinterpret_cast<volatile uint32_t *>(gmu.buffers[kHfi].cpu)[6 + 12 * queue + word] = value;
}

static volatile uint32_t *hfiData(unsigned queue)
{
    return reinterpret_cast<volatile uint32_t *>(gmu.buffers[kHfi].cpu + 0x1000 * (queue + 1));
}

static bool faulted(uint32_t *set)
{
    faultReads(set);
    return (set[2] & kFsrFault) || set[4] || (set[0] & kAoFaults) || (set[1] & kCm3Fault);
}

static const char *hfiSend(uint32_t id, uint32_t *message, uint32_t dwords, uint32_t *set)
{
    const uint32_t seq = gmu.seq % 0xfff + 1;
    message[0] = seq << 20 | dwords << 8 | id;
    const uint32_t read = hfiQueue(0, 10), write = hfiQueue(0, 11);
    const uint32_t padded = (dwords + 3) & ~3u;
    if (((read - write - 1) & (kHfiQueueDwords - 1)) < padded) {
        return "refused (hfi queue full)";
    }
    volatile uint32_t *data = hfiData(0);
    for (uint32_t word = 0; word < padded; word++) {
        data[(write + word) & (kHfiQueueDwords - 1)] = word < dwords ? message[word] : 0xfafafafa;
    }
    barrier();
    hfiQueueSet(0, 11, (write + padded) & (kHfiQueueDwords - 1));
    barrier();
    gmu.seq = seq;
    mmioWrite(gmu.core, kHostSet, 1);
    for (unsigned polls = 0; polls < 10000; polls++) {
        if (faulted(set)) {
            return "refused (hfi no ack)";
        }
        if (!(mmioRead(gmu.core, kHostInfo) & 1)) {
            IODelay(100);
            continue;
        }
        mmioWrite(gmu.core, kHostClear, 1);
        barrier();
        const uint32_t head = hfiQueue(1, 10) & (kHfiQueueDwords - 1);
        if (head == (hfiQueue(1, 11) & (kHfiQueueDwords - 1))) {
            IODelay(100);
            continue;
        }
        volatile uint32_t *reply = hfiData(1);
        uint32_t ack[kHfiAckDwords] = {};
        ack[0] = reply[head];
        const uint32_t size = (ack[0] >> 8) & 0xff;
        if (!size || size > kHfiAckDwords) {
            gmu.hfiError = ack[0];
            return "refused (hfi error)";
        }
        for (uint32_t word = 1; word < size; word++) {
            ack[word] = reply[(head + word) & (kHfiQueueDwords - 1)];
        }
        barrier();
        hfiQueueSet(1, 10, ((head + size + 3) & ~3u) & (kHfiQueueDwords - 1));
        if ((ack[0] & 0xff) == kHfiErrorId) {
            gmu.hfiError = ack[1];
            return "refused (hfi error)";
        }
        if ((ack[1] >> 20) != seq) {
            gmu.hfiError = ack[1];
            return "refused (hfi seqnum)";
        }
        gmu.hfiError = ack[2];
        if (ack[2]) {
            return "refused (hfi error)";
        }
        gmu.acks |= 1u << (seq - 1);
        return nullptr;
    }
    return "refused (hfi no ack)";
}

static int findEntry(const uint8_t *db, size_t bytes, const char *name, uint16_t slave, Entry &entry)
{
    static const uint8_t magic[] = {0xdb, 0x30, 0x03, 0x0c};
    const size_t data = 144;
    if (bytes < data || memcmp(db + 4, magic, sizeof(magic)) != 0) {
        return -1;
    }
    char id[8] = {};
    strlcpy(id, name, sizeof(id));
    for (unsigned header = 0; header < 8; header++) {
        const uint8_t *rsc = db + 8 + 16 * header;
        if (!le16(rsc)) {
            break;
        }
        const size_t entries = data + le16(rsc + 2), aux = data + le16(rsc + 4), count = le16(rsc + 6);
        if (entries > bytes || count * 24 > bytes - entries) {
            return -1;
        }
        for (size_t index = 0; index < count; index++) {
            const uint8_t *found = db + entries + 24 * index;
            if (memcmp(found, id, sizeof(id)) != 0) {
                continue;
            }
            entry.address = le32(found + 16);
            entry.length = le16(found + 20);
            entry.aux = aux + le16(found + 22);
            const bool good = le16(rsc) == slave && ((entry.address >> 16) & 0xf) == slave && entry.aux <= bytes &&
                              entry.length <= bytes - entry.aux;
            return good ? 0 : -1;
        }
    }
    return 1;
}

static int readLevels(const uint8_t *db, size_t bytes, const char *name, Arc &arc)
{
    Entry entry = {};
    const int found = findEntry(db, bytes, name, kArcSlave, entry);
    if (found) {
        return found;
    }
    if (entry.length / 2 > kArcLevels) {
        return -1;
    }
    arc.address = entry.address;
    arc.count = static_cast<unsigned>(entry.length / 2);
    for (unsigned index = 0; index < arc.count; index++) {
        arc.levels[index] = le16(db + entry.aux + 2 * index);
    }
    while (arc.count && !arc.levels[arc.count - 1]) {
        arc.count--;
    }
    return arc.count ? 0 : -1;
}

static bool arcVote(const Arc &primary, const Arc &secondary, uint32_t level, uint32_t &vote)
{
    unsigned pindex = 0;
    while (pindex < primary.count && primary.levels[pindex] < level) {
        pindex++;
    }
    if (pindex == primary.count) {
        return false;
    }
    unsigned sindex = 0;
    while (sindex + 1 < secondary.count && secondary.levels[sindex] < primary.levels[pindex]) {
        sindex++;
    }
    vote = (uint32_t)primary.levels[pindex] << 16 | sindex << 8 | pindex;
    return true;
}

static bool bandwidthWord(uint32_t peak, uint32_t &word)
{
    unsigned index = 1;
    while (index < kBwLevels && kBandwidths[index] != peak) {
        index++;
    }
    if (index == kBwLevels) {
        return false;
    }
    uint64_t ab = (uint64_t)peak * kAbShare / 100 * kMaxAbVote / kBandwidths[kBwLevels - 1];
    ab = ab < 1 ? 1 : ab > kMaxAbVote ? kMaxAbVote : ab;
    word = (uint32_t)ab << 16 | kAbEnable | index;
    return true;
}

static uint32_t bcmCommand(bool commit, bool valid, uint32_t x, uint32_t y)
{
    return (commit ? 1u << 30 : 0) | (valid ? 1u << 29 : 0) | (x & 0x3fff) << 14 | (y & 0x3fff);
}

static const char *buildVotes(const uint8_t *db, size_t bytes, Votes &votes)
{
    Arc gfx = {}, sec = {}, cx = {}, mx = {};
    if (readLevels(db, bytes, "gfx.lvl", gfx) || readLevels(db, bytes, "cx.lvl", cx) ||
        readLevels(db, bytes, "mx.lvl", mx)) {
        return "refused (gfx.lvl absent)";
    }
    const int gmxc = readLevels(db, bytes, "gmxc.lvl", sec);
    if (gmxc < 0) {
        return "refused (gfx.lvl absent)";
    }
    if (gmxc > 0) {
        sec = mx;
    }
    votes.gfx = gfx.count;
    votes.sec = sec.count;
    votes.cx = cx.count;
    for (unsigned index = 0; index < kGpuLevels; index++) {
        if (!arcVote(gfx, sec, kGpuOpp[index][1], votes.gx[index])) {
            return "refused (vote no level)";
        }
    }
    for (unsigned index = 0; index < kGmuLevels; index++) {
        if (!arcVote(cx, mx, kGmuOpp[index][1], votes.cxVotes[index])) {
            return "refused (vote no level)";
        }
    }
    static const char *const names[kBcms] = {"SH0", "MC0", "ACV", "CN0"};
    uint32_t unit[kBcms] = {}, width[kBcms] = {}, vcd[kBcms] = {};
    for (unsigned index = 0; index < kBcms; index++) {
        Entry entry = {};
        if (findEntry(db, bytes, names[index], kBcmSlave, entry) || entry.length < 8) {
            return "refused (bcm absent)";
        }
        votes.bcm[index] = entry.address;
        unit[index] = le32(db + entry.aux);
        width[index] = le16(db + entry.aux + 4);
        vcd[index] = db[entry.aux + 6];
        if (index < kAcv && !unit[index]) {
            return "refused (bcm absent)";
        }
    }
    for (unsigned level = 0; level < kBwLevels; level++) {
        for (unsigned index = 0; index < kDdrBcms; index++) {
            const bool commit = index + 1 == kDdrBcms || vcd[index] != vcd[index + 1];
            const uint64_t bw = kBandwidths[level];
            uint32_t &word = votes.ddr[level][index];
            if (!bw) {
                word = bcmCommand(commit, false, 0, 0);
            } else if (index == kAcv) {
                word = bcmCommand(commit, true, 0, bw >= kPerfmodeBw ? kPerfmode : 0);
            } else {
                uint64_t peak = bw * width[index] / kBusWidths[index];
                peak = peak * 1000 / unit[index];
                const uint32_t vote = peak < 1 ? 1 : peak > 0x3fff ? 0x3fff : (uint32_t)peak;
                word = bcmCommand(commit, true, vote, vote);
            }
        }
    }
    return nullptr;
}

static bool gxWords(uint32_t &status, uint32_t &gdscr, uint32_t &fence)
{
    Window cc = {};
    const bool mapped = mapWindow(cc, kGpuCc, kGpuCcBytes, false);
    status = mmioRead(gmu.core, kSptprac);
    gdscr = mapped ? mmioRead(cc, kGxCfgGdscr) : UINT32_MAX;
    unmapWindow(cc);
    fence = mmioRead(gmu.core, kFenceCtrl);
    return mapped;
}

static bool portFailure(const char *verdict)
{
    static const char *const failures[] = {"refused (cmd-db unmapped)",    "refused (hfi queue full)",
                                           "refused (gpucc unmapped)",     "refused (gicd unmapped)",
                                           "refused (gpu unmapped)",       "refused (no memory)",
                                           "refused (tables)",             "refused (smmu layout)",
                                           "refused (smmu io)",            "refused (sqe absent)",
                                           "refused (sqe not pinned)",     "refused (gpu smmu fault)",
                                           "refused (gmu smmu fault)",     "refused (zap absent)",
                                           "refused (zap not pinned)",     "refused (zap format)",
                                           "refused (zap unmapped)",       "refused (zap readback)",
                                           "refused (rsc unmapped)",       "refused (bcm word)",
                                           "refused (tcs0 readback)",      "refused (gpu vm)",
                                           "refused (ring rptr)",          "refused (ring attach)",
                                           "refused (cp init base)",       "refused (cp init)",
                                           "refused (secure mode submit)", "refused (gpu level)",
                                           "refused (gpu bandwidth)"};
    for (const char *failure : failures) {
        if (verdict && !strcmp(verdict, failure)) {
            return true;
        }
    }
    return false;
}

static const char *levelSeven(Ladder &, char *fields, size_t size)
{
    char text[128];
    uint32_t set[5] = {}, info = 0, elapsed = 0, status = 0, gdscr = 0, fence = 0;
    Votes votes = {};
    Window db = {};
    uint8_t *copy = mapWindow(db, kCmdDb, kCmdDbBytes, false) ? static_cast<uint8_t *>(IOMallocData(kCmdDbBytes))
                                                              : nullptr;
    const char *verdict = copy ? nullptr : "refused (cmd-db unmapped)";
    if (copy) {
        for (uint32_t offset = 0; offset < kCmdDbBytes; offset += sizeof(uint32_t)) {
            const uint32_t word = mmioRead(db, offset);
            memcpy(copy + offset, &word, sizeof(word));
        }
        verdict = buildVotes(copy, kCmdDbBytes, votes);
        IOFreeData(copy, kCmdDbBytes);
    }
    unmapWindow(db);
    bool reads = false;
    if (!verdict) {
        snprintf(text, sizeof(text), "gfx %u sec %u cx %u, bcm %05x %05x %05x %05x, vote %08x", votes.gfx, votes.sec,
                 votes.cx, votes.bcm[0], votes.bcm[1], votes.bcm[2], votes.bcm[3], votes.gx[1]);
        stepLine(7, 1, "cmd-db votes", text);
        snprintf(text, sizeof(text), "perf %u %u, bw %u, queue %08x %08x", kGpuLevels, kGmuLevels, kBwLevels,
                 hfiQueue(0, 10), hfiQueue(0, 11));
        stepLine(7, 2, "hfi tables", text);
        reads = true;
        uint32_t perf[kPerfDwords] = {0, kGpuLevels, kGmuLevels};
        for (unsigned index = 0; index < kGpuLevels; index++) {
            perf[3 + 3 * index] = votes.gx[index];
            perf[4 + 3 * index] = UINT32_MAX;
            perf[5 + 3 * index] = kGpuOpp[index][0];
        }
        for (unsigned index = 0; index < kGmuLevels; index++) {
            perf[51 + 2 * index] = votes.cxVotes[index];
            perf[52 + 2 * index] = kGmuOpp[index][0];
        }
        verdict = hfiSend(kHfiPerfTable, perf, kPerfDwords, set);
    }
    if (!verdict) {
        uint32_t bw[kBwDwords] = {0, kBwLevels, 1, kDdrBcms, 1};
        for (unsigned index = 0; index < kDdrBcms; index++) {
            bw[5] |= (votes.ddr[0][index] & (1u << 30)) ? 1u << index : 0;
            bw[24 + index] = votes.bcm[index];
        }
        bw[6] = votes.bcm[kBcms - 1];
        bw[12] = bcmCommand(true, false, 0, 0);
        bw[18] = bcmCommand(true, true, 0, 1);
        for (unsigned level = 0; level < kBwLevels; level++) {
            for (unsigned index = 0; index < kDdrBcms; index++) {
                bw[32 + 8 * level + index] = votes.ddr[level][index];
            }
        }
        verdict = hfiSend(kHfiBwTable, bw, kBwDwords, set);
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "acks %04x seq %u", gmu.acks, gmu.seq);
        stepLine(7, 3, "hfi start", text);
        uint32_t start[2] = {0, 0};
        verdict = hfiSend(kHfiCoreFwStart, start, 2, set);
        if (!verdict) {
            verdict = hfiSend(kHfiStart, start, 1, set);
        }
    }
    if (!verdict) {
        unsigned row = 1;
        PE_parse_boot_argn("tb321fu-gpu-level", &row, sizeof(row));
        uint32_t word = 0;
        if (!row || row >= kGpuLevels) {
            verdict = "refused (gpu level)";
        } else if (!bandwidthWord(kGpuOpp[row][2], word)) {
            verdict = "refused (gpu bandwidth)";
        } else {
            snprintf(text, sizeof(text), "level %u bw %08x, vote %08x", row, word, votes.gx[row]);
            stepLine(7, 4, "perf vote", text);
            native_gpu_dcvs[1] = row;
            uint32_t vote[4] = {0, 1, row, word};
            verdict = hfiSend(kHfiPerfVote, vote, 4, set);
        }
    }
    if (!verdict) {
        info = mmioRead(gmu.core, kHostInfo);
        const bool mapped = gxWords(status, gdscr, fence);
        snprintf(text, sizeof(text), "info %08x status %08x gdscr %08x fence %08x", info, status, gdscr, fence);
        stepLine(7, 5, "gx on", text);
        if (!mapped) {
            verdict = "refused (gpucc unmapped)";
        } else if (info & kOobAck) {
            verdict = "refused (gx oob stale)";
        } else {
            mmioWrite(gmu.core, kHostSet, kOobSet);
            bool acked = false;
            for (; elapsed < 10000 && !faulted(set); elapsed += 100) {
                if ((info = mmioRead(gmu.core, kHostInfo)) & kOobAck) {
                    acked = true;
                    break;
                }
                IODelay(100);
            }
            mmioWrite(gmu.core, kHostClear, kOobAck);
            gmu.oobHeld = acked;
            const bool again = gxWords(status, gdscr, fence);
            if (!again) {
                verdict = "refused (gpucc unmapped)";
            } else if (!acked) {
                verdict = "refused (gx oob no ack)";
            } else if ((status & kGxOff) || gdscr == UINT32_MAX || !(gdscr & kGdscDone)) {
                verdict = "refused (gx off)";
            } else if (fence) {
                verdict = "refused (fence closed)";
            }
        }
    }
    if (reads) {
        faultReads(set);
        if ((set[2] & kFsrFault) || set[4]) {
            verdict = "refused (gmu smmu fault)";
        } else if (!portFailure(verdict) && ((set[0] & kAoFaults) || (set[1] & kCm3Fault))) {
            verdict = "refused (gmu fault)";
        }
        if (verdict) {
            oobClear();
        }
    }
    snprintf(fields, size, "acks %04x seq %u err %08x, oob %08x %u us, gx %08x gdscr %08x fence %08x, gmu %08x %08x, "
             "smmu %08x %08x %08x", gmu.acks, gmu.seq, gmu.hfiError, info, elapsed, status, gdscr, fence, set[0],
             set[1], set[2], set[3], set[4]);
    return verdict ? verdict : "ok";
}

struct Smc {
    uint64_t x0, x1;
};

static Smc smcOnce(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t &a6)
{
    uint64_t regs[8] = {a0, a1, a2, a3, a4, a5, a6, 0};
    __asm__ volatile("ldp x0, x1, [%0]\n"
                     "ldp x2, x3, [%0, #16]\n"
                     "ldp x4, x5, [%0, #32]\n"
                     "ldp x6, x7, [%0, #48]\n"
                     "smc #0\n"
                     "stp x0, x1, [%0]\n"
                     "str x6, [%0, #48]"
                     :
                     : "r"(regs)
                     : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14",
                       "x15", "x16", "x17", "memory");
    a6 = regs[6];
    return {regs[0], regs[1]};
}

static int64_t smcCall(uint64_t function, uint64_t arguments, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                       uint64_t &result)
{
    for (unsigned retries = 0;; retries++) {
        uint64_t cookie = 0, first = function;
        Smc answer = {};
        do {
            answer = smcOnce(first, arguments, a2, a3, a4, a5, cookie);
            first = kScmInterrupted;
        } while (answer.x0 == kScmInterrupted);
        if (static_cast<int64_t>(answer.x0) == kScmBusy && retries <= 20) {
            IOSleep(30);
            continue;
        }
        result = answer.x1;
        return static_cast<int64_t>(answer.x0);
    }
}

static void gpuWrite64(uint32_t reg, uint64_t value)
{
    gpuWrite(reg, static_cast<uint32_t>(value));
    gpuWrite(reg + 1, static_cast<uint32_t>(value >> 32));
}

static void gpuInit(uint32_t &p2s)
{
    mmioWrite(gmu.gbif, kGbifHalt, 0);
    mmioRead(gmu.gbif, kGbifHalt);
    gpuWrite(kRRbbmGbifHalt, 0);
    gpuRead(kRRbbmGbifHalt);
    gpuWrite(kRTsbCntl, 0);
    gpuWrite64(kRTsbBase, 0);
    gpuWrite(kRTsbSize, 0);
    mmioWrite(gmu.core, kCgcMode, 0x00020202);
    mmioWrite(gmu.core, kCgcDelay, 0x10111);
    mmioWrite(gmu.core, kCgcHyst, 0x5555);
    gpuWrite(kRClockGlobal, 1);
    gpuWrite(kRCgcLoad, 1);
    gpuWrite(kRCgcTrig, 1);
    for (unsigned polls = 0; polls <= 10 && !((p2s = gpuRead(kRCgcStatus)) & 1); polls++) {
        IODelay(1);
    }
    if (p2s & 1) {
        gpuWrite(kRClockGlobal, 0);
    }
    gpuWrite(kRQos, 0x2120212);
    gpuWrite(kRUcheGbif, 0x10240e0);
    gpuWrite(kRBusyMasked, 0xffffffff);
    gpuWrite64(kRTrapBase, kTrapBase);
    gpuWrite64(kRWriteThru, kTrapBase);
    gpuWrite64(kRGmemMin, 0x1000000);
    gpuWrite64(kRGmemMax, 0x12fffff);
    gpuWrite(kRCacheWays, 1u << 23);
    gpuWrite(kRCpAhb, 1);
    gpuWrite(kRPerfCntl, 1);
    mmioWrite(gmu.core, kPowerSelect1, 4);
    gpuWrite(kRCpSel, 0);
    gpuWrite(kRRbNc, 0x816);
    gpuWrite(kRTpl1Nc, 0x6);
    gpuWrite(kRSpNc, 0x26);
    for (uint32_t pipe = 1; pipe <= 2; pipe++) {
        gpuWrite(kRAperture, pipe << 12);
        gpuWrite(kRGrasNc, 0x60);
    }
    gpuWrite(kRAperture, 0);
    gpuWrite(kRUcheMode, 0x600000);
    gpuWrite(kRRbbmNc, 1);
    gpuWrite(kRHangCntl, 0x40cfffff);
    gpuWrite(kRClientPf, 0x81);
    mmioWrite(gmu.core, kCxBusyMask, 0xff000000);
    mmioWrite(gmu.core, kPowerSelect0, (mmioRead(gmu.core, kPowerSelect0) & ~0xffu) | 0x20);
    mmioWrite(gmu.core, kPowerEnable, 1);
    gpuWrite(kRProtectCntl, 0xb);
    for (unsigned index = 0; index + 1 < sizeof(kProtect) / sizeof(kProtect[0]); index++) {
        if (kProtect[index]) {
            gpuWrite(kRProtect + index, kProtect[index]);
        }
    }
    gpuWrite(kRProtect + 47, kProtect[47]);
    gpuWrite(kRCmdqConfig, 0x6690e);
    gpuWrite(kRApriv, 0x6f);
    gpuWrite(kRBvApriv, 0xf);
    gpuWrite(kRLpacApriv, 0xf);
    gpuWrite(kRRbCmpEco, gpuRead(kRRbCmpEco) | 1u << 19);
    gpuWrite(kRTpl1Eco, 0xc0700);
    gpuWrite(kRIntMask, 0);
    barrier();
}

static void pwrupList()
{
    volatile uint32_t *list = reinterpret_cast<volatile uint32_t *>(gmu.cp[kPwrup]);
    const unsigned ifpc = sizeof(kIfpcRegs) / sizeof(kIfpcRegs[0]), pwrup = sizeof(kPwrupRegs) / sizeof(kPwrupRegs[0]);
    list[0] = 0;
    list[1] = 0;
    list[2] = 0;
    list[3] = ifpc | pwrup << 8 | 2u << 16;
    unsigned at = 4;
    for (unsigned index = 0; index < ifpc; index++) {
        list[at++] = kIfpcRegs[index];
        list[at++] = gpuRead(kIfpcRegs[index]);
    }
    for (unsigned index = 0; index < pwrup; index++) {
        list[at++] = kPwrupRegs[index];
        list[at++] = gpuRead(kPwrupRegs[index]);
    }
    for (uint32_t pipe = 1; pipe <= 2; pipe++) {
        gpuWrite(kRAperture, pipe << 12);
        list[at++] = pipe << 12;
        list[at++] = kRGrasNc;
        list[at++] = gpuRead(kRGrasNc);
    }
    gpuWrite(kRAperture, 0);
    barrier();
}

static void wptrFenced(uint32_t value)
{
    for (unsigned window = 0; window < 2; window++) {
        gpuWrite(kRRbWptr, value);
        barrier();
        for (unsigned waited = 0; waited < 1000; waited += 10) {
            if (!(mmioRead(gmu.core, kFenceStatus) & 1)) {
                return;
            }
            IODelay(10);
            gpuWrite(kRRbWptr, value);
            barrier();
        }
    }
}

static bool cpIdle(uint32_t rptr, uint32_t &elapsed)
{
    volatile uint32_t *shadow = reinterpret_cast<volatile uint32_t *>(gmu.cp[kShadow]);
    for (unsigned waited = 0; shadow[0] != rptr; waited += 100, elapsed += 100) {
        if (waited >= 1000000) {
            return false;
        }
        IODelay(100);
    }
    for (unsigned waited = 0; mmioRead(gmu.core, kCxBusyStatus) & (1u << 23); waited += 100, elapsed += 100) {
        if (waited >= 1000000) {
            return false;
        }
        IODelay(100);
    }
    for (unsigned waited = 0; gpuRead(kRStatus) & ~1u; waited += 100, elapsed += 100) {
        if (waited >= 1000000) {
            return false;
        }
        IODelay(100);
    }
    return true;
}

static const char *sqeLoad()
{
    const uint8_t *addon = nullptr;
    uint64_t addonBytes = 0;
    uint32_t entries = 0;
    uint8_t *sqe = nullptr;
    const char *verdict = addonFind(addon, addonBytes, entries) ? firmwareRead(addon, addonBytes, entries, kSqePin, sqe)
                                                                : kSqePin.absent;
    if (!verdict) {
        memcpy(gmu.cp[kSqe], sqe + 4, kSqeBytes - 4);
        flush_dcache64(reinterpret_cast<addr64_t>(gmu.cp[kSqe]), kSqeBytes - 4, false);
        barrier();
    }
    if (sqe) {
        IOFreeData(sqe, kSqeBytes);
    }
    return verdict;
}

static int ringWrite(void *, uint32_t reg, uint32_t value)
{
    if (reg == kRRbWptr) {
        wptrFenced(value);
    } else {
        gpuWrite(reg, value);
    }
    return 0;
}

static int ringRead(void *, uint32_t reg, uint32_t *value)
{
    *value = gpuRead(reg);
    return 0;
}

static int ringBarrier(void *)
{
    barrier();
    return 0;
}

static int ringPublish(void *, const volatile uint32_t *, size_t)
{
    __asm__ volatile("dsb oshst" ::: "memory");
    return 0;
}

static int ringAcquire(void *, volatile uint32_t *, size_t)
{
    __asm__ volatile("dmb oshld" ::: "memory");
    return 0;
}

static const NativeAdrenoRingIo kRingIo = {nullptr, ringWrite, ringRead, ringBarrier, nullptr, nullptr};
static const NativeAdrenoRingCache kRingCache = {nullptr, ringPublish, ringAcquire};

static const char *contextOn(const unsigned *slots, NativeAdrenoGmuContextReport &report)
{
    static const KitWords program = {"refused (cb0 enabled)", "refused (sid 0 routed)", "refused (cb0 readback)",
                                     "refused (cb0 fault)"};
    static const KitWords attach = {"refused (smmu busy)", "refused (sid 0 routed)", "refused (route readback)",
                                    "refused (cb0 fault)"};
    const IOReturn status = NativeAdrenoGpuContextBringup(gmu.smmu.base, kSmmuBytes, 0, kCpAsid, slots[0], 0, slots[1],
                                                          1, nullptr, &report);
    const char *verdict = nullptr;
    if (status) {
        switch (report.step) {
        case NativeAdrenoGpuContext::Prepare:
            return "refused (tables)";
        case NativeAdrenoGpuContext::Program:
            verdict = kitRefusal(static_cast<ArmSmmu4KStatus>(report.program_status), program);
            return verdict ? verdict : "refused (smmu layout)";
        case NativeAdrenoGpuContext::Attach:
            verdict = kitRefusal(static_cast<ArmSmmu4KStatus>(report.route_status), attach);
            return verdict ? verdict : "refused (smmu layout)";
        case NativeAdrenoGpuContext::VmAttach:
        case NativeAdrenoGpuContext::Map:
            return "refused (gpu vm)";
        default:
            if (!report.output_bits) {
                return status == kIOReturnIOError ? "refused (smmu io)" : "refused (smmu layout)";
            }
            return "refused (no memory)";
        }
    }
    NativeAdrenoGpuContext *context = NativeAdrenoGpuContextObject();
    if (!context || context->inputBits() != kCpInputBits || report.output_bits != kCpOutputBits) {
        return "refused (smmu layout)";
    }
    for (unsigned index = 0; index < kCpBuffers; index++) {
        const NativeAdrenoMemory &buffer = context->buffer(index);
        gmu.cp[index] = static_cast<uint8_t *>(buffer.mapping());
        if (!gmu.cp[index] || buffer.bytes() != kCpBytes[index]) {
            return "refused (gpu vm)";
        }
    }
    return nullptr;
}

static const char *levelEight(Ladder &, char *fields, size_t size)
{
    static const KitWords check = {"refused (smmu busy)", "refused (sid 0 routed)", "refused (smmu policy)",
                                   "refused (gmu smmu fault)"};
    char text[128], aperture[3][24] = {"none", "none", "none"};
    uint32_t slots[2] = {}, s2cr[2] = {}, sgfsr = 0, gic = 0, p2s = 0, elapsed = 0, status = 0, gdscr = 0, fence = 0;
    uint64_t result = 0;
    bool idle = true;
    NativeAdrenoGmuContextReport report = {};
    gmu.aperture[0] = 0;
    gmu.aperture[1] = UINT32_MAX;
    const uint32_t layout = mmioRead(gmu.smmu, 0x24);
    gmu.cb0 = (1u << (((layout >> 28) & 7) + 1)) * ((layout >> 31) ? 0x10000 : 0x1000);
    snprintf(text, sizeof(text), "fuse %08x", mmioRead(gmu.misc, kSwFuse));
    stepLine(8, 1, "gpu scm", text);
    const int64_t scm = smcCall(kScmGpuInitRegs, 1, kGpuInitRegs, 0, 0, 0, result);
    const char *verdict = scm ? "refused (scm init regs)" : nullptr;
    gmu.scmDead = scm != 0;
    if (!verdict) {
        const uint32_t id0 = mmioRead(gmu.smmu, 0x20), id1 = mmioRead(gmu.smmu, 0x24);
        const unsigned count = id0 & 0xff;
        unsigned found = 0;
        bool routed = false;
        for (unsigned index = 0; index < count; index++) {
            const uint32_t entry = mmioRead(gmu.smmu, kSmr + 4 * index);
            if (!(entry & kSmrValid)) {
                if (found < 2) {
                    slots[found++] = index;
                }
                continue;
            }
            for (uint32_t sid = 0; sid <= 1; sid++) {
                routed |= !((sid ^ (entry & kSidMask)) & ~((entry >> 16) & kSidMask) & kSidMask);
            }
        }
        for (unsigned index = 0; index < found; index++) {
            s2cr[index] = mmioRead(gmu.smmu, kS2cr + 4 * slots[index]);
        }
        sgfsr = mmioRead(gmu.smmu, kSgfsr);
        const uint32_t bank = gicEnabled(kIsEnabler22, kCb0Irq), cp = gicEnabled(kIsEnabler10, kGpuIrq);
        gic = bank == UINT32_MAX || cp == UINT32_MAX ? UINT32_MAX : bank | cp;
        snprintf(text, sizeof(text), "scm %d fuse %08x, slots %u %u s2cr %08x %08x, sgfsr %08x, gic %x", (int)scm,
                 mmioRead(gmu.misc, kSwFuse), slots[0], slots[1], s2cr[0], s2cr[1], sgfsr, gic);
        stepLine(8, 2, "gpu bank", text);
        if (gic == UINT32_MAX) {
            verdict = "refused (gicd unmapped)";
        } else if (routed) {
            verdict = "refused (sid 0 routed)";
        } else if (found < 2) {
            verdict = "refused (no free slot)";
        } else if (bank) {
            verdict = "refused (smmu irq enabled)";
        } else if (cp) {
            verdict = "refused (gpu irq enabled)";
        } else if (!(id1 & 0xff) || gmu.cb0 > kSmmuBytes - 0x1000) {
            verdict = "refused (smmu layout)";
        } else if (mmioRead(gmu.smmu, gmu.cb0) & 1) {
            verdict = "refused (cb0 enabled)";
        }
        if (!verdict) {
            gmu.cpStreams[0] = {slots[0], 0};
            gmu.cpStreams[1] = {slots[1], 1};
            ArmSmmu4KStreamResult streams = {};
            verdict = kitRefusal(ArmSmmu4KCheckFaultedStreams(&gmu.io, gmu.cpStreams, 2, 0, &streams), check);
        }
        if (!verdict) {
            mmioWrite(gmu.smmu, gmu.cb0 + kCbActlr, kActlr);
            barrier();
            verdict = contextOn(slots, report);
        }
    }
    if (!verdict && (mmioRead(gmu.core, kSptprac) & kGxOff)) {
        verdict = "refused (gx off)";
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "gx %08x, gbif %08x %08x, ctx %u %u %u", mmioRead(gmu.core, kSptprac),
                 mmioRead(gmu.gbif, kGbifHalt), mmioRead(gmu.gbif, kGbifHaltAck), report.spans,
                 NativeAdrenoGpuContextInputBits(), report.output_bits);
        stepLine(8, 3, "gpu init", text);
        if (!mapWindow(gmu.gpu, kGpu, kGpuBytes, true)) {
            verdict = "refused (gpu unmapped)";
        } else {
            gpuInit(p2s);
            if (!gmu.scmDead) {
                const int64_t available = smcCall(kScmIsAvailable, 1, kScmApertureCall, 0, 0, 0, result);
                snprintf(aperture[0], sizeof(aperture[0]), "%d", (int)available);
                snprintf(aperture[1], sizeof(aperture[1]), "%u", (unsigned)result);
                gmu.scmDead = available != 0;
                gmu.aperture[0] = !available && result == 1;
                if (!available && result) {
                    const int64_t applied = smcCall(kScmApertureCall | kScmSmc64, 4, 0xffff0000, 0xffffffff,
                                                    0xffffffff, 0xffffffff, result);
                    snprintf(aperture[2], sizeof(aperture[2]), "%d", (int)applied);
                    gmu.aperture[1] = static_cast<uint32_t>(applied);
                    gmu.scmDead = applied != 0;
                }
            }
        }
    }
    if (!verdict && (mmioRead(gmu.core, kSptprac) & kGxOff)) {
        verdict = "refused (gx off)";
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "gx %08x, sqe %u bytes, ring %08x rptr %08x, p2s %08x, aperture %s %s %s",
                 mmioRead(gmu.core, kSptprac), kSqeBytes, static_cast<uint32_t>(GpuRingIova),
                 static_cast<uint32_t>(GpuMemptrsIova), p2s, aperture[0], aperture[1], aperture[2]);
        stepLine(8, 4, "sqe", text);
        verdict = sqeLoad();
    }
    if (!verdict) {
        gpuWrite64(kRSqeBase, GpuSqeIova);
        const IOReturn ringStatus = cpRing.attach(&kRingIo, &kRingCache, gmu.cp[kRing], GpuRingBytes, GpuRingIova,
                                                  gmu.cp[kShadow], GpuPageBytes, GpuMemptrsIova);
        if (ringStatus == kIOReturnIOError) {
            verdict = "refused (ring rptr)";
        } else if (ringStatus) {
            verdict = "refused (ring attach)";
        }
    }
    if (!verdict) {
        gpuWrite64(kRBvRptrAddr, GpuMemptrsIova + 8);
        gpuWrite(kRSqeCntl, 1);
        barrier();
        gmu.cpStarted = true;
    }
    if (!verdict && (mmioRead(gmu.core, kSptprac) & kGxOff)) {
        verdict = "refused (gx off)";
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "gx %08x, rptr %08x wptr %08x, status %08x int %08x", mmioRead(gmu.core, kSptprac),
                 gpuRead(kRRbRptr), gpuRead(kRRbWptr), gpuRead(kRStatus), gpuRead(kRIntStatus));
        stepLine(8, 5, "cp init", text);
        pwrupList();
        NativeAdrenoCpInit init;
        const NativeAdrenoCpInitConfig config = {GpuSqeIova, GpuPwrupIova, 1};
        uint32_t unfenced = 0;
        if (init.run(&kRingIo, &cpRing, &config, &unfenced, false)) {
            const uint64_t base = (uint64_t)gpuRead(kRSqeBase + 1) << 32 | gpuRead(kRSqeBase);
            verdict = base != GpuSqeIova ? "refused (cp init base)" : "refused (cp init)";
        } else {
            idle = cpIdle(kCpInitDwords, elapsed);
        }
    }
    uint32_t set[5] = {};
    if (!gxWords(status, gdscr, fence) && !portFailure(verdict)) {
        verdict = "refused (gpucc unmapped)";
    }
    faultReads(set);
    snprintf(text, sizeof(text), "gx %08x %08x %08x, gmu %08x %08x, cb1 %08x", status, gdscr, fence, set[0], set[1],
             set[2]);
    stepLine(8, 6, "after", text);
    const uint32_t fsr = mmioRead(gmu.smmu, gmu.cb0 + kCbFsr);
    const uint64_t far = mmioRead64(gmu.smmu, gmu.cb0 + kCbFar);
    sgfsr = mmioRead(gmu.smmu, kSgfsr);
    const uint32_t unmasked = mmioRead(gmu.core, kUnmaskedStatus), busy = mmioRead(gmu.core, kCxBusyStatus);
    if (!verdict && (mmioRead(gmu.core, kSptprac) & kGxOff)) {
        verdict = "refused (gx off)";
    }
    uint32_t words[8] = {};
    const bool gx = !verdict;
    if (gx) {
        const uint32_t regs[8] = {kRRbRptr, kRRbWptr, kRStatus, kRStatus3, kRIntStatus, kRHwFault, kRProtectStatus,
                                  kRCpInterrupt};
        for (unsigned index = 0; index < 8; index++) {
            words[index] = gpuRead(regs[index]);
        }
    }
    const char *own = verdict;
    if (gmu.cpStarted && (fsr & kFsrFault)) {
        verdict = "refused (gpu smmu fault)";
    } else if ((set[2] & kFsrFault) || sgfsr) {
        verdict = "refused (gmu smmu fault)";
    } else if (portFailure(own)) {
        verdict = own;
    } else if ((set[0] & kAoFaults) || (set[1] & kCm3Fault)) {
        verdict = "refused (gmu fault)";
    } else if (!own && (words[5] || words[6] || words[7] || (unmasked & kUnmaskedFaults))) {
        verdict = "refused (cp fault)";
    } else if (!own && !idle) {
        verdict = "refused (cp init no idle)";
    }
    if (verdict) {
        oobClear();
    }
    if (gx) {
        snprintf(fields, size, "scm %d, rptr %08x wptr %08x, status %08x %08x int %08x %08x, busy %08x, fault %08x "
                 "protect %08x cp %08x, cb0 %08x %016llx, sgfsr %08x, %u us", (int)scm, words[0], words[1], words[2],
                 words[3], words[4], unmasked, busy, words[5], words[6], words[7], fsr, (unsigned long long)far, sgfsr,
                 elapsed);
    } else {
        snprintf(fields, size, "scm %d, rptr none wptr none, status none none int none %08x, busy %08x, fault none "
                 "protect none cp none, cb0 %08x %016llx, sgfsr %08x, %u us", (int)scm, unmasked, busy, fsr,
                 (unsigned long long)far, sgfsr, elapsed);
    }
    return verdict ? verdict : "ok";
}

static uint64_t bwDiv(uint64_t value, uint32_t base)
{
    return value && value < base ? 1 : value / base;
}

static bool zapLoadable(const uint8_t *phdr)
{
    return le32(phdr) == kPtLoad && (le32(phdr + 24) & kMdtType) != kMdtHash && le32(phdr + 20);
}

static bool zapFormat(const uint8_t *file, Zap &zap)
{
    static const uint8_t magic[] = {0x7f, 'E', 'L', 'F'};
    if (memcmp(file, magic, sizeof(magic)) != 0 || le16(file + 42) != 32) {
        return false;
    }
    const uint64_t phoff = le32(file + 28), phnum = le16(file + 44), shoff = le32(file + 32);
    const uint64_t shentsize = le16(file + 46), shnum = le16(file + 48);
    const bool sections = shentsize || shnum;
    if (phoff + 32 * phnum > kZapBytes || (sections && (shentsize != 40 || shoff + 40 * shnum > kZapBytes)) ||
        phnum < 2 || le32(file + phoff) == kPtLoad) {
        return false;
    }
    const uint8_t *phdrs = file + phoff;
    unsigned hash = 0;
    for (unsigned index = 1; index < phnum && !hash; index++) {
        if ((le32(phdrs + 32 * index + 24) & kMdtType) == kMdtHash) {
            hash = index;
        }
    }
    if (!hash) {
        return false;
    }
    zap.header = le32(phdrs + 16);
    zap.hash = le32(phdrs + 32 * hash + 16);
    const uint64_t hashAt = le32(phdrs + 32 * hash + 4);
    if (zap.header > kZapBytes || (uint64_t)zap.header + zap.hash > kCpuPage) {
        return false;
    }
    if ((uint64_t)zap.header + zap.hash == kZapBytes) {
        zap.hashOffset = zap.header;
    } else if (hashAt + zap.hash <= kZapBytes) {
        zap.hashOffset = static_cast<uint32_t>(hashAt);
    } else {
        return false;
    }
    uint64_t low = UINT64_MAX, high = 0;
    unsigned loads = 0;
    for (unsigned index = 0; index < phnum; index++) {
        const uint8_t *phdr = phdrs + 32 * index;
        if (!zapLoadable(phdr)) {
            continue;
        }
        zap.relocate |= (le32(phdr + 24) & kMdtRelocatable) != 0;
        const uint64_t paddr = le32(phdr + 12), end = paddr + le32(phdr + 20);
        low = paddr < low ? paddr : low;
        if (end > high) {
            high = (end + kGpuPage - 1) & ~(uint64_t)(kGpuPage - 1);
        }
        if (!loads++) {
            zap.paddr = le32(phdr + 12);
            zap.filesz = le32(phdr + 16);
            zap.memsz = le32(phdr + 20);
            zap.flags = le32(phdr + 24);
        }
    }
    if (low >= high || high - low > kZapRegion) {
        return false;
    }
    zap.span = static_cast<uint32_t>(high - low);
    zap.base = zap.relocate ? static_cast<uint32_t>(low) : static_cast<uint32_t>(kZapBase);
    for (unsigned index = 0; index < phnum; index++) {
        const uint8_t *phdr = phdrs + 32 * index;
        if (!zapLoadable(phdr)) {
            continue;
        }
        const int64_t offset = (int64_t)le32(phdr + 12) - zap.base;
        const uint64_t at = le32(phdr + 4), filesz = le32(phdr + 16), memsz = le32(phdr + 20);
        if (offset < 0 || (uint64_t)offset + memsz > zap.span || filesz > memsz ||
            (filesz && at + filesz > kZapBytes) || ((filesz | memsz) & 3)) {
            return false;
        }
        zap.copy += static_cast<uint32_t>(filesz);
        zap.zero += static_cast<uint32_t>(memsz - filesz);
    }
    return true;
}

static bool zapWords(const uint8_t *file, const Zap &zap, const Window &span, bool check)
{
    const uint8_t *phdrs = file + le32(file + 28);
    const unsigned count = le16(file + 44);
    for (unsigned index = 0; index < count; index++) {
        const uint8_t *phdr = phdrs + 32 * index;
        if (!zapLoadable(phdr)) {
            continue;
        }
        const uint32_t offset = le32(phdr + 12) - zap.base, at = le32(phdr + 4);
        const uint32_t filesz = le32(phdr + 16), memsz = le32(phdr + 20);
        for (uint32_t word = 0; word < memsz; word += 4) {
            const uint32_t value = word < filesz ? le32(file + at + word) : 0;
            if (!check) {
                mmioWrite(span, offset + word, value);
            } else if (mmioRead(span, offset + word) != value) {
                return false;
            }
        }
    }
    return true;
}

static uint8_t *dbCopy(void)
{
    Window db = {};
    uint8_t *copy = mapWindow(db, kCmdDb, kCmdDbBytes, false) ? static_cast<uint8_t *>(IOMallocData(kCmdDbBytes))
                                                              : nullptr;
    for (uint32_t offset = 0; copy && offset < kCmdDbBytes; offset += sizeof(uint32_t)) {
        const uint32_t word = mmioRead(db, offset);
        memcpy(copy + offset, &word, sizeof(word));
    }
    unmapWindow(db);
    return copy;
}

static const char *cryptoVote(Ladder &state, Vote &vote)
{
    uint8_t *copy = dbCopy();
    if (!copy) {
        return "refused (cmd-db unmapped)";
    }
    Command found[kCryptoBcms] = {};
    uint32_t vcd[kCryptoBcms] = {};
    const char *verdict = nullptr;
    for (unsigned index = 0; index < kCryptoBcms; index++) {
        const Bcm &bcm = kCrypto[index];
        Entry entry = {};
        if (findEntry(copy, kCmdDbBytes, bcm.name, kBcmSlave, entry) || entry.length < 8) {
            verdict = "refused (bcm absent)";
            break;
        }
        const uint32_t unit = le32(copy + entry.aux), width = le16(copy + entry.aux + 4);
        vcd[index] = copy[entry.aux + 6];
        if (!bcm.enable && !unit) {
            verdict = "refused (bcm absent)";
            break;
        }
        uint64_t y = bcm.enable;
        if (!y) {
            y = bwDiv(bwDiv((uint64_t)UINT32_MAX * width, bcm.busWidth) * 1000, unit);
            y = y > kVoteMax ? kVoteMax : y;
            if (y < vote.y) {
                vote.y = static_cast<uint32_t>(y);
                vote.bcm = index;
            }
        }
        found[index] = {0, entry.address, static_cast<uint32_t>(y)};
    }
    IOFreeData(copy, kCmdDbBytes);
    if (verdict) {
        return verdict;
    }
    unsigned order[kCryptoBcms] = {};
    for (unsigned index = 0; index < kCryptoBcms; index++) {
        unsigned at = index;
        while (at && vcd[order[at - 1]] > vcd[index]) {
            order[at] = order[at - 1];
            at--;
        }
        order[at] = index;
    }
    Command list[kCryptoBcms] = {};
    for (unsigned index = 0; index < kCryptoBcms; index++) {
        const unsigned pick = order[index];
        const bool commit = index + 1 == kCryptoBcms || vcd[pick] != vcd[order[index + 1]];
        const uint32_t y = found[pick].data;
        const uint32_t msgId = commit ? kMsgWrite : kMsgWrite & ~kRespReq;
        list[index] = {msgId, found[pick].address, bcmCommand(commit, y != 0, 0, y)};
    }
    for (unsigned index = 0; index < kCryptoBcms; index++) {
        if (!kCrypto[order[index]].enable && (list[index].data & kVoteMax) != kVoteMax) {
            vote.low = true;
            return "refused (bcm low)";
        }
    }
    for (unsigned index = 0; index < kCryptoBcms; index++) {
        if (!(list[index].data & (1u << 29)) || !(list[index].data & kVoteMax)) {
            return "refused (bcm word)";
        }
    }
    if (!rscLayout(state, kCryptoBcms)) {
        return "refused (rsc layout)";
    }
    Window rsc = {};
    if (!mapWindow(rsc, kRscDrv2, kRscBytes, true)) {
        return "refused (rsc unmapped)";
    }
    uint32_t irq = 0, status[kCryptoBcms] = {};
    verdict = tcsSend(state, rsc, list, kCryptoBcms, irq, status);
    unmapWindow(rsc);
    for (unsigned index = 0; index < kCryptoBcms; index++) {
        vote.done |= commandDone(list[index], status[index]) ? 1u << index : 0u;
        ledgerWrite(kCrypto[order[index]].name, list[index], status[index], verdict, __LINE__);
    }
    return verdict;
}

const char *tb321fu::bcmFloor(const char *name, Floor &floor, uint32_t kbps, uint32_t bytes)
{
    floor = {};
    if (!native_gpu_ladder[1]) {
        return "refused (ladder not ended)";
    }
    uint8_t *copy = dbCopy();
    if (!copy) {
        return "refused (cmd-db unmapped)";
    }
    Entry entry = {};
    floor.found = !findEntry(copy, kCmdDbBytes, name, kBcmSlave, entry) && entry.length >= 8;
    floor.address = entry.address;
    floor.unit = floor.found ? le32(copy + entry.aux) : 0;
    const uint32_t width = floor.found ? le16(copy + entry.aux + 4) : 0;
    IOFreeData(copy, kCmdDbBytes);
    if (!floor.found) {
        return "refused (bcm absent)";
    }
    if (!rscLayout(ladder, 1)) {
        return "refused (rsc layout)";
    }
    Window rsc = {};
    if (!mapWindow(rsc, kRscDrv2, kRscBytes, true)) {
        return "refused (rsc unmapped)";
    }
    floor.word = bcmCommand(true, true, 1, kbps ? wifi::busVote(floor.unit, width, kbps, bytes) : 1);
    const Command command = {kMsgWrite, floor.address, floor.word};
    uint32_t irq = 0;
    const char *verdict = tcsSend(ladder, rsc, &command, 1, irq, &floor.status);
    unmapWindow(rsc);
    ledgerWrite(name, command, floor.status, verdict, __LINE__);
    return verdict;
}

const char *tb321fu::vrmRead(VrmRead *rows, unsigned count, uint32_t status[2])
{
    status[0] = UINT32_MAX;
    status[1] = 0;
    if (!native_gpu_ladder[1]) {
        return "refused (ladder not ended)";
    }
    uint8_t *copy = dbCopy();
    if (!copy) {
        return "refused (cmd-db unmapped)";
    }
    for (unsigned index = 0; index < count; index++) {
        Entry entry = {};
        rows[index].address = findEntry(copy, kCmdDbBytes, rows[index].name, kVrmSlave, entry) ? 0 : entry.address;
    }
    IOFreeData(copy, kCmdDbBytes);
    if (!rscLayout(ladder, 1)) {
        return "refused (rsc layout)";
    }
    Window rsc = {};
    if (!mapWindow(rsc, kRscDrv2, kRscBytes, true)) {
        return "refused (rsc unmapped)";
    }
    const char *verdict = nullptr;
    for (unsigned index = 0; !verdict && index < count; index++) {
        VrmRead &row = rows[index];
        for (unsigned word = row.first; row.address && !verdict && word <= row.last; word++) {
            const Command command = {kMsgRead, row.address + 4 * word, 0};
            uint32_t irq = 0, told = 0;
            verdict = tcsSend(ladder, rsc, &command, 1, irq, &told, &row.words[word]);
            status[0] &= told;
            status[1] |= told;
            if (!verdict && !commandDone(command, told)) {
                verdict = "refused (read not completed)";
            }
        }
        row.done = row.address && !verdict;
    }
    unmapWindow(rsc);
    return verdict;
}

const char *tb321fu::vrmRaise(const wifi::RailVote *votes, unsigned count, uint32_t status[2], unsigned &sent)
{
    sent = 0;
    status[0] = UINT32_MAX;
    status[1] = 0;
    if (!native_gpu_ladder[1]) {
        return "refused (ladder not ended)";
    }
    uint32_t addresses[wifi::kRailVotes] = {};
    bool right = count <= wifi::kRailVotes;
    for (unsigned index = 0; right && index < count; index++) {
        right = wifi::railVoteRight(votes[index]);
    }
    if (!right) {
        return "refused (vote not a raise)";
    }
    uint8_t *copy = dbCopy();
    if (!copy) {
        return "refused (cmd-db unmapped)";
    }
    for (unsigned index = 0; right && index < count; index++) {
        Entry entry = {};
        right = !findEntry(copy, kCmdDbBytes, votes[index].name, kVrmSlave, entry) && entry.address;
        addresses[index] = entry.address + 4 * votes[index].word;
    }
    IOFreeData(copy, kCmdDbBytes);
    if (!right) {
        return "refused (rail absent)";
    }
    if (!rscLayout(ladder, 1)) {
        return "refused (rsc layout)";
    }
    Window rsc = {};
    if (!mapWindow(rsc, kRscDrv2, kRscBytes, true)) {
        return "refused (rsc unmapped)";
    }
    const char *verdict = nullptr;
    for (unsigned index = 0; !verdict && index < count; index++) {
        const Command command = {kMsgWrite, addresses[index], votes[index].value};
        uint32_t irq = 0, told = 0;
        verdict = tcsSend(ladder, rsc, &command, 1, irq, &told);
        status[0] &= told;
        status[1] |= told;
        sent += !verdict;
    }
    unmapWindow(rsc);
    return verdict;
}

const char *tb321fu::bcmPaths(touch::Paths &paths)
{
    paths = {};
    for (char &source : paths.source) {
        source = '-';
    }
    if (!native_gpu_ladder[1]) {
        return "refused (ladder not ended)";
    }
    uint8_t *copy = dbCopy();
    if (!copy) {
        return "refused (cmd-db unmapped)";
    }
    uint32_t vcd[touch::kPathBcms] = {}, x[touch::kPathBcms] = {}, y[touch::kPathBcms] = {};
    const char *verdict = nullptr;
    for (unsigned index = 0; index < touch::kPathBcms; index++) {
        const touch::PathBcm &bcm = touch::kPathBcm[index];
        Entry entry = {};
        if (findEntry(copy, kCmdDbBytes, bcm.name, kBcmSlave, entry) || entry.length < 8) {
            verdict = "refused (bcm absent)";
            break;
        }
        paths.address[index] = entry.address;
        paths.unit[index] = le32(copy + entry.aux);
        paths.width[index] = le16(copy + entry.aux + 4);
        vcd[index] = copy[entry.aux + 6];
        if (!touch::pathLinux(bcm, paths.unit[index], paths.width[index], paths.x[index], paths.y[index])) {
            verdict = "refused (bcm absent)";
            break;
        }
        const Ledger *row = ledgerRow(bcm.name);
        const bool done = row && row->done;
        paths.ledger[index] = done ? row->word : 0;
        const touch::PathVote vote = touch::pathVote(bcm, paths.x[index], paths.y[index], done, paths.ledger[index]);
        x[index] = vote.x;
        y[index] = vote.y;
        paths.source[index] = vote.source;
    }
    IOFreeData(copy, kCmdDbBytes);
    if (verdict) {
        return verdict;
    }
    unsigned order[touch::kPathBcms] = {};
    bool commit[touch::kPathBcms] = {};
    touch::pathOrder(vcd, order, commit);
    Command list[touch::kPathBcms] = {};
    for (unsigned index = 0; index < touch::kPathBcms; index++) {
        const unsigned pick = order[index];
        const uint32_t msgId = commit[index] ? kMsgWrite : kMsgWrite & ~kRespReq;
        list[index] = {msgId, paths.address[pick], touch::pathWord(commit[index], x[pick], y[pick])};
        paths.word[pick] = list[index].data;
    }
    if (!rscLayout(ladder, touch::kPathBcms)) {
        return "refused (rsc layout)";
    }
    Window rsc = {};
    if (!mapWindow(rsc, kRscDrv2, kRscBytes, true)) {
        return "refused (rsc unmapped)";
    }
    uint32_t irq = 0, status[touch::kPathBcms] = {};
    verdict = tcsSend(ladder, rsc, list, touch::kPathBcms, irq, status);
    unmapWindow(rsc);
    for (unsigned index = 0; index < touch::kPathBcms; index++) {
        ledgerWrite(touch::kPathBcm[order[index]].name, list[index], status[index], verdict, __LINE__);
    }
    return verdict;
}

static bool metaOn(const uint8_t *file, const Zap &zap)
{
    if (!tablesOn(gmu.meta, kCpuPage, kOutputLimit)) {
        return false;
    }
    memcpy(gmu.meta.cpu, file, zap.header);
    memcpy(gmu.meta.cpu + zap.header, file + zap.hashOffset, zap.hash);
    flush_dcache64(static_cast<addr64_t>(gmu.meta.physical), kCpuPage, true);
    barrier();
    return true;
}

static const char *pasCall(Pas &pas, uint64_t function, uint64_t arguments, uint64_t a2, uint64_t a3, uint64_t a4,
                           const char *refusal)
{
    pas.x0 = smcCall(function, arguments, a2, a3, a4, 0, pas.x1);
    pas.calls++;
    gmu.scmDead = pas.x0 != 0;
    return pas.x0 || pas.x1 ? refusal : nullptr;
}

static const char *levelNine(Ladder &state, char *fields, size_t size)
{
    char text[128];
    uint32_t set[5] = {}, elapsed = 0, status = 0, gdscr = 0, fence = 0, entries = 0;
    const uint8_t *addon = nullptr;
    uint64_t addonBytes = 0;
    uint8_t *file = nullptr;
    Zap zap = {};
    Pas pas = {};
    Vote vote = {0, kVoteMax, 0, false};
    Window span = {};
    bool idle = true;
    const char *verdict = kZapPin.absent;
    if (addonFind(addon, addonBytes, entries)) {
        verdict = firmwareRead(addon, addonBytes, entries, kZapPin, file);
    }
    if (!verdict && !zapFormat(file, zap)) {
        verdict = "refused (zap format)";
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "zap %u bytes, meta %u %u, load %08x %08x %08x %08x, size %08x", kZapBytes,
                 zap.header, zap.hash, zap.paddr, zap.filesz, zap.memsz, zap.flags, zap.span);
        stepLine(9, 1, "zap", text);
        if (gmu.scmDead) {
            verdict = "refused (scm closed)";
        }
    }
    if (!verdict) {
        pas.x0 = smcCall(kScmIsAvailable, 1, kScmPasAuthId, 0, 0, 0, pas.x1);
        pas.calls = 1;
        gmu.scmDead = pas.x0 != 0;
        if (pas.x0 || !pas.x1) {
            verdict = "refused (pas unavailable)";
        }
    }
    if (!verdict) {
        verdict = cryptoVote(state, vote);
    }
    if (!verdict && !metaOn(file, zap)) {
        verdict = "refused (no memory)";
    }
    if (!verdict && (mmioRead(gmu.core, kSptprac) & kGxOff)) {
        verdict = "refused (gx off)";
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "avail %d %d, bcm %u %08x y %04x, gx %08x, meta %016llx %u", (int)pas.x0,
                 (int)pas.x1, kCryptoBcms, vote.done, vote.y, mmioRead(gmu.core, kSptprac),
                 (unsigned long long)gmu.meta.physical, kCpuPage);
        stepLine(9, 2, "pas init", text);
        verdict = pasCall(pas, kScmPasInit, 0x82, kZapPas, gmu.meta.physical, 0, "refused (pas init)");
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "init %d %d, region %016llx %08x", (int)pas.x0, (int)pas.x1,
                 (unsigned long long)kZapBase, zap.span);
        stepLine(9, 3, "pas mem", text);
        if (zap.relocate) {
            verdict = pasCall(pas, kScmPasMem, 3, kZapPas, kZapBase, zap.span, "refused (pas mem)");
        }
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "mem %d %d, copy %u zero %u", (int)pas.x0, (int)pas.x1, zap.copy, zap.zero);
        stepLine(9, 4, "zap copy", text);
        span.descriptor = IOMemoryDescriptor::withPhysicalAddress(kZapBase, zap.span, kIODirectionInOut);
        const IOOptionBits cache = static_cast<IOOptionBits>(kIOMapWriteCombineCache);
        span.map = span.descriptor ? span.descriptor->map(cache) : nullptr;
        span.base = span.map ? reinterpret_cast<volatile uint8_t *>(span.map->getVirtualAddress()) : nullptr;
        if (!span.base || span.map->getLength() < zap.span ||
            (span.map->getVirtualAddress() & page_mask) != (kZapBase & page_mask)) {
            verdict = "refused (zap unmapped)";
        } else {
            zapWords(file, zap, span, false);
            barrier();
            if (!zapWords(file, zap, span, true)) {
                verdict = "refused (zap readback)";
            }
        }
    }
    if (!verdict && (mmioRead(gmu.core, kSptprac) & kGxOff)) {
        verdict = "refused (gx off)";
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "copied %u bytes, gx %08x", zap.copy + zap.zero, mmioRead(gmu.core, kSptprac));
        stepLine(9, 5, "pas auth", text);
        verdict = pasCall(pas, kScmPasAuth, 1, kZapPas, 0, 0, "refused (pas auth)");
    }
    unmapWindow(span);
    if (!verdict && (mmioRead(gmu.core, kSptprac) & kGxOff)) {
        verdict = "refused (gx off)";
    }
    if (!verdict) {
        snprintf(text, sizeof(text), "auth %d %d, gx %08x, rptr %08x wptr %08x, status %08x", (int)pas.x0, (int)pas.x1,
                 mmioRead(gmu.core, kSptprac), gpuRead(kRRbRptr), gpuRead(kRRbWptr), gpuRead(kRStatus));
        stepLine(9, 6, "secure mode", text);
        const uint32_t secure[2] = {kSecureMode, 0};
        if (cpRing.submitUnfenced(secure, 2)) {
            verdict = "refused (secure mode submit)";
        } else {
            idle = cpIdle(kSecureDwords, elapsed);
        }
    }
    if (!gxWords(status, gdscr, fence) && !portFailure(verdict)) {
        verdict = "refused (gpucc unmapped)";
    }
    faultReads(set);
    const uint32_t unmasked = mmioRead(gmu.core, kUnmaskedStatus);
    snprintf(text, sizeof(text), "gx %08x %08x %08x, gmu %08x %08x, cb1 %08x, unmasked %08x", status, gdscr, fence,
             set[0], set[1], set[2], unmasked);
    stepLine(9, 7, "after", text);
    const uint32_t fsr = mmioRead(gmu.smmu, gmu.cb0 + kCbFsr);
    const uint64_t far = mmioRead64(gmu.smmu, gmu.cb0 + kCbFar);
    const uint32_t sgfsr = mmioRead(gmu.smmu, kSgfsr), busy = mmioRead(gmu.core, kCxBusyStatus);
    if (!verdict && (mmioRead(gmu.core, kSptprac) & kGxOff)) {
        verdict = "refused (gx off)";
    }
    uint32_t words[8] = {};
    const bool gx = !verdict;
    if (gx) {
        const uint32_t regs[8] = {kRRbRptr, kRRbWptr, kRStatus, kRStatus3, kRIntStatus, kRHwFault, kRProtectStatus,
                                  kRCpInterrupt};
        for (unsigned index = 0; index < 8; index++) {
            words[index] = gpuRead(regs[index]);
        }
    }
    const char *own = verdict;
    if (fsr & kFsrFault) {
        verdict = "refused (gpu smmu fault)";
    } else if ((set[2] & kFsrFault) || sgfsr) {
        verdict = "refused (gmu smmu fault)";
    } else if (portFailure(own)) {
        verdict = own;
    } else if ((set[0] & kAoFaults) || (set[1] & kCm3Fault)) {
        verdict = "refused (gmu fault)";
    } else if (!own && (words[5] || words[6] || words[7] || (unmasked & kUnmaskedFaults))) {
        verdict = "refused (cp fault)";
    } else if (!own && !idle) {
        verdict = "refused (secure mode no idle)";
    }
    if (verdict) {
        oobClear();
    }
    if (file) {
        IOFreeData(file, kZapBytes);
    }
    if (gx) {
        snprintf(fields, size, "pas %u %d %d, rptr %08x wptr %08x, status %08x %08x int %08x, busy %08x, fault %08x "
                 "protect %08x cp %08x, cb0 %08x %016llx, sgfsr %08x, %u us", pas.calls, (int)pas.x0, (int)pas.x1,
                 words[0], words[1], words[2], words[3], words[4], busy, words[5], words[6], words[7], fsr,
                 (unsigned long long)far, sgfsr, elapsed);
    } else {
        char x0[16] = "none", x1[16] = "none", low[24] = "";
        if (pas.calls) {
            snprintf(x0, sizeof(x0), "%d", (int)pas.x0);
            snprintf(x1, sizeof(x1), "%d", (int)pas.x1);
        }
        if (vote.low) {
            snprintf(low, sizeof(low), ", bcm %s y %04x", kCrypto[vote.bcm].name, vote.y);
        }
        snprintf(fields, size, "pas %u %s %s%s, rptr none wptr none, status none none int none, busy %08x, fault none "
                 "protect none cp none, cb0 %08x %016llx, sgfsr %08x, %u us", pas.calls, x0, x1, low, busy, fsr,
                 (unsigned long long)far, sgfsr, elapsed);
    }
    return verdict ? verdict : "ok";
}

static void runLadder(void *, wait_result_t)
{
    static const char *(*const levels[kMaxLevel])(Ladder &, char *, size_t) = {
        levelOne, levelTwo, levelThree, levelFour, levelFive, levelSix, levelSeven, levelEight, levelNine, levelTen};
    char fields[224];
    unsigned passed = 0;
    for (unsigned level = 1; level <= ladder.last; level++) {
        if (level != 3) {
            printf("tb321fu gpu: level %u start\n", level);
        }
        fields[0] = '\0';
        const char *verdict = levels[level - 1](ladder, fields, sizeof(fields));
        printf("tb321fu gpu: level %u %s, %s\n", level, verdict, fields);
        if (strncmp(verdict, "ok", 3) != 0) {
            break;
        }
        passed = level;
    }
    oobClear();
    native_gpu_ladder[0] = passed;
    barrier();
    native_gpu_ladder[1] = 1;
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
