// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace touch {

static const unsigned kContacts = 10, kContactBytes = 6, kSumBytes = 65, kFrameBytes = 79, kStatusId = 30;
static const uint16_t kMaxX = 15999, kMaxY = 25599;
static const unsigned kReportBytes = 62, kReportId = 1, kFeatureId = 2;

static const uint32_t kRcg = 0x183c8, kCmdDfsr = kRcg + 0x14, kPerfDfsr = kRcg + 0x1c, kPerfM = kRcg + 0x5c;
static const uint32_t kPerfN = kRcg + 0x9c, kDfsEnable = 1u << 0;
static const unsigned kLevels = 8, kTableMax = 32;

static const uint64_t kGpiTop = 0x00a00000, kGpiEe = 0x10000;
static const uint32_t kGpiiStep = 0x4000, kGpiChannels = 0x20000, kGpiChannelStep = 0x80, kGpiEvents = 0x21000;
static const uint32_t kGpiDoorbells = 0x22000, kGpiDoorbellStep = 8, kGpiEventDoorbells = 0x22100, kGpiGlob = 0x23000;
static const uint32_t kGpiQos = 0x5c, kGpiScratch = 0x60;
static const uint32_t kChCmd = 0x23008, kEvCmd = 0x23010, kTypeIrq = 0x23080, kTypeIrqMask = 0x23088;
static const uint32_t kChSource = 0x23090, kEvSource = 0x23094, kChMask = 0x23098, kEvMask = 0x2309c;
static const uint32_t kChClear = 0x230a0, kEvClear = 0x230a4, kIeobMask = 0x230b8, kIeobClear = 0x230c0;
static const uint32_t kGlobStatus = 0x23100, kGlobEnable = 0x23108, kGlobClear = 0x23110, kGpiiStatus = 0x23118;
static const uint32_t kGpiiEnable = 0x23120, kGpiiClear = 0x23128, kIntset = 0x23180, kMsiLow = 0x23188;
static const uint32_t kMsiHigh = 0x2318c, kErrorLog = 0x23200, kScratch0 = 0x23400, kScratch1 = 0x23404;
static const uint32_t kContext1 = 0x4, kContext2 = 0x8, kContext3 = 0xc, kRpLow = 0x10, kIntMod = 0x20;
static const uint32_t kMsiRingLow = 0x28, kMsiRingHigh = 0x2c, kRpUpdateLow = 0x30, kRpUpdateHigh = 0x34;
static const uint32_t kEvContext = 0x10010002, kTxContext = 0x1000000a, kRxContext = 0x10000002;
static const uint32_t kTxScratch = 0x00010014, kRxScratch = 0x00000014;
static const uint32_t kEvAllocate = 0x00000000, kTxAllocate = 0x00000000, kRxAllocate = 0x00000001;
static const uint32_t kTxStart = 0x01000000, kRxStart = 0x01000001;
static const uint32_t kTypeChCtrl = 1u << 0, kTypeEvCtrl = 1u << 1, kTypeGlob = 1u << 2, kTypeIeob = 1u << 3;
static const unsigned kEvents = 256, kTres = 64, kElement = 16;
static const uint8_t kEventTransfer = 0x22, kEventImmediate = 0x30, kCodeError = 16;

static const uint32_t kEventRing = 0x0, kTxRing = 0x1000, kRxRing = 0x1400, kRxData = 0x2000, kTxData = 0x10000;
static const uint32_t kEventRingBytes = 0x1000, kRingBytes = 0x400, kRxDataBytes = 0x1000, kTxDataBytes = 0x10000;
static const uint32_t kBufferBytes = 0x20000, kIovaBase = 0xfffe0000;

static const unsigned kSmmuFirstBank = 63, kSmmuBanks = 8;
static const uint32_t kBankSpis[kSmmuBanks] = {0x158, 0x159, 0x18b, 0x18c, 0x18d, 0x18e, 0x18f, 0x190};
static const uint32_t kSmmuGlobalSpi = 0x41;

static const unsigned kPathBcms = 7, kPathKbps = 1, kPathScale = 1000;
static const uint32_t kPathMax = 0x3fff;

static const uint32_t kChipId = 0x3f004, kLoader = 0x3f0fe, kHalt = 0x7fff80, kCodeCrc = 0x3f100, kDataCrc = 0x3f104;
static const uint32_t kStart = 0x3f10d, kCodeLength = 0x3f118, kCodeDestination = 0x3f128;
static const uint32_t kDataDestination = 0x3f12c, kDataLength = 0x3f130, kDmaSet = 0x3f7d0, kMirror = 0x3f7e8;
static const uint32_t kMirrorBusy = 0x3f7f1, kEventBase = 0x2fd00, kEventCommand = kEventBase + 0x50;
static const uint32_t kEventState = kEventBase + 0x60, kEventVersion = kEventBase + 0x78;
static const uint8_t kHaltKey = 0x5a, kLoaderKey = 0x69, kMirrorOn = 0x69, kVerify = 0xae, kPartN = 0x17;
static const uint8_t kRunFirst = 0xa0, kRunLast = 0xaf;
static const unsigned kVersionBytes = 38, kBlock = 4096, kTable = 0x30, kEntry = 16, kSegments = 32;
static const uint32_t kChunk = 64512;
static const uint32_t kErrorClear = 0x3f705;
static const uint8_t kIdleKey = 0xaa, kErrorKey = 0xa5, kResetError = 0xfe, kRestartKey = 0x55, kPenMode = 0x7b;
static const unsigned kFaultFrames = 3, kQuickReloads = 5;
static const uint32_t kReloadMs = 2000, kSlowReloadMs = 60000, kSteadyMs = 10000;
static const uint32_t kPaceMs = 16, kPaceIdleMs = 25;

enum Kind { kFrameContacts, kFrameFault, kFrameIdle, kFrameSum, kFrameStatus };

struct Contact {
    uint8_t id;
    uint16_t x, y;
};

struct Frame {
    Kind kind;
    unsigned count;
    Contact contacts[kContacts];
};

struct Recovery {
    unsigned faults, tries;
    uint32_t last;
    uint8_t byte;
    bool failed;
};

struct Slots {
    uint16_t down;
    uint16_t x[kContacts + 1], y[kContacts + 1];
};

struct Change {
    unsigned filled, downs, ups;
    uint16_t downIds, upIds;
};

struct Dfs {
    uint32_t command, perf[kLevels], m[kLevels], n[kLevels];
    uint8_t mn;
    bool enabled;
};

struct Tre {
    uint32_t dword[4];
};

struct Event {
    uint64_t pointer;
    uint32_t length;
    uint8_t code, type, channel;
};

struct EventRing {
    uint64_t base;
    unsigned read, write;
};

struct Write {
    uint32_t offset, value;
};

struct Clears {
    unsigned count;
    Write writes[3];
};

struct Segment {
    uint32_t source, destination, length, crc;
};

struct Image {
    unsigned count, table, extra;
    bool dual, dma;
    uint8_t version;
    uint16_t product;
    Segment segments[kSegments];
};

struct PathBcm {
    const char *name;
    uint32_t busWidth, channels;
    bool mask, keepalive;
};

static const PathBcm kPathBcm[kPathBcms] = {{"SH1", 0, 0, true, false},   {"CN0", 0, 0, true, true},
                                            {"SN2", 16, 1, false, false}, {"SN0", 16, 1, false, true},
                                            {"SH0", 16, 4, false, true},  {"MC0", 4, 4, false, true},
                                            {"ACV", 0, 0, true, false}};

struct PathVote {
    uint32_t x, y;
    char source;
};

struct Paths {
    uint32_t address[kPathBcms], unit[kPathBcms], width[kPathBcms], x[kPathBcms], y[kPathBcms];
    uint32_t ledger[kPathBcms], word[kPathBcms];
    char source[kPathBcms];
};

static constexpr uint8_t kDescriptor[] = {
    0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x01,
#define TOUCH_FINGER                                                                                                  \
    0x05, 0x0d, 0x09, 0x22, 0xa1, 0x02, 0x15, 0x00, 0x25, 0x01, 0x35, 0x00, 0x45, 0x00, 0x65, 0x00, 0x55, 0x00,      \
        0x75, 0x01, 0x95, 0x03, 0x09, 0x42, 0x09, 0x32, 0x09, 0x47, 0x81, 0x02, 0x95, 0x05, 0x81, 0x03, 0x25, 0x7f, \
        0x75, 0x08, 0x95, 0x01, 0x09, 0x51, 0x81, 0x02, 0x05, 0x01, 0x26, 0x7f, 0x3e, 0x46, 0x9c, 0x04, 0x65, 0x11, \
        0x55, 0x0e, 0x75, 0x10, 0x09, 0x30, 0x81, 0x02, 0x26, 0xff, 0x63, 0x46, 0x6c, 0x07, 0x09, 0x31, 0x81, 0x02, \
        0xc0,
    TOUCH_FINGER TOUCH_FINGER TOUCH_FINGER TOUCH_FINGER TOUCH_FINGER TOUCH_FINGER TOUCH_FINGER TOUCH_FINGER
    TOUCH_FINGER TOUCH_FINGER
#undef TOUCH_FINGER
    0x05, 0x0d, 0x45, 0x00, 0x65, 0x00, 0x55, 0x00, 0x25, 0x0a, 0x75, 0x08, 0x95, 0x01, 0x09, 0x54, 0x81, 0x02,
    0x85, 0x02, 0x09, 0x55, 0xb1, 0x02, 0xc0};

struct Turned {
    uint8_t bytes[sizeof(kDescriptor)];
    unsigned ranges;
};

static constexpr Turned descriptorTurn()
{
    const uint8_t range[2][6] = {{0x26, kMaxX & 0xff, kMaxX >> 8, 0x46, 0x9c, 0x04},
                                 {0x26, kMaxY & 0xff, kMaxY >> 8, 0x46, 0x6c, 0x07}};
    Turned turned = {};
    for (unsigned at = 0; at < sizeof(kDescriptor); at++) {
        turned.bytes[at] = kDescriptor[at];
    }
    for (unsigned at = 0; at + 6 <= sizeof(kDescriptor); at++) {
        for (unsigned axis = 0; axis < 2; axis++) {
            unsigned same = 0;
            while (same < 6 && kDescriptor[at + same] == range[axis][same]) {
                same++;
            }
            for (unsigned byte = 0; same == 6 && byte < 6; byte++) {
                turned.bytes[at + byte] = range[1 - axis][byte];
            }
            turned.ranges += same == 6;
        }
    }
    return turned;
}

static constexpr Turned kTurned = descriptorTurn();
static_assert(kTurned.ranges == 2 * kContacts, "each finger has one range across and one down");

static constexpr Contact contactTurn(Contact contact, unsigned turn)
{
    return turn == 3   ? Contact{contact.id, contact.y, (uint16_t)(kMaxX - contact.x)}
           : turn == 1 ? Contact{contact.id, (uint16_t)(kMaxY - contact.y), contact.x}
                       : contact;
}

static_assert(contactTurn({1, kMaxX, 0}, 3).x == 0 && contactTurn({1, kMaxX, 0}, 3).y == 0,
              "turn 3 begins at the panel's top right corner");
static_assert(contactTurn({1, 0, kMaxY}, 1).x == 0 && contactTurn({1, 0, kMaxY}, 1).y == 0,
              "turn 1 begins at the panel's bottom left corner");
static_assert(contactTurn({1, 20, 30}, 0).x == 20 && contactTurn({1, 20, 30}, 0).y == 30, "no turn");

static inline uint16_t be16(const uint8_t *at)
{
    return (uint16_t)(at[0] << 8 | at[1]);
}

static inline uint16_t le16(const uint8_t *at)
{
    return (uint16_t)(at[0] | at[1] << 8);
}

static inline uint32_t le32(const uint8_t *at)
{
    return (uint32_t)le16(at) | (uint32_t)le16(at + 2) << 16;
}

static inline bool sixOf(const uint8_t *frame, uint8_t first, uint8_t second)
{
    for (unsigned at = 0; at < kContactBytes; at++) {
        if (frame[at] != first && frame[at] != second) {
            return false;
        }
    }
    return true;
}

static inline bool frameSum(const uint8_t *frame)
{
    uint8_t sum = 0;
    for (unsigned at = 0; at < kSumBytes; at++) {
        sum = (uint8_t)(sum + frame[at]);
    }
    return !sum;
}

static inline Frame frameParse(const uint8_t *frame)
{
    Frame out = {};
    if (sixOf(frame, 0xfd, 0xfe)) {
        out.kind = kFrameFault;
    } else if (sixOf(frame, 0x77, 0x77)) {
        out.kind = kFrameIdle;
    } else if (!frameSum(frame)) {
        out.kind = kFrameSum;
    } else if ((frame[0] >> 3) == kStatusId) {
        out.kind = kFrameStatus;
    } else {
        out.kind = kFrameContacts;
        for (unsigned slot = 0; slot < kContacts; slot++) {
            const uint8_t *at = frame + slot * kContactBytes;
            const unsigned id = at[0] >> 3, status = at[0] & 7;
            if (!id || id > kContacts || (status != 1 && status != 2)) {
                continue;
            }
            const uint16_t x = be16(at + 1), y = be16(at + 3);
            out.contacts[out.count++] = {(uint8_t)id, x > kMaxX ? kMaxX : x, y > kMaxY ? kMaxY : y};
        }
    }
    return out;
}

static inline void recoveryFrame(Recovery &state, const uint8_t *frame)
{
    const Frame parsed = frameParse(frame);
    if (parsed.kind != kFrameFault) {
        state.faults = 0;
        state.failed = state.failed && !parsed.count;
        return;
    }
    state.faults++;
    state.byte = frame[0];
}

static inline bool recoveryDue(Recovery &state, uint32_t now)
{
    if (state.tries && !state.failed && !state.faults && now - state.last >= kSteadyMs) {
        state.tries = 0;
    }
    if (!state.failed && state.faults < kFaultFrames) {
        return false;
    }
    return !state.tries || now - state.last >= (state.tries < kQuickReloads ? kReloadMs : kSlowReloadMs);
}

static inline bool recoveryLift(const Recovery &state, bool stopped, Frame &held)
{
    if (!held.count || (!stopped && !state.failed && state.faults < kFaultFrames)) {
        return false;
    }
    held = {};
    return true;
}

static inline void recoveryDone(Recovery &state, bool good, uint32_t now)
{
    state.faults = 0;
    state.tries++;
    state.last = now;
    state.failed = !good;
}

static inline void slotFill(uint8_t *report, unsigned slot, uint8_t flags, uint8_t id, uint16_t x, uint16_t y)
{
    uint8_t *at = report + 1 + slot * kContactBytes;
    at[0] = flags;
    at[1] = id;
    at[2] = (uint8_t)x;
    at[3] = (uint8_t)(x >> 8);
    at[4] = (uint8_t)y;
    at[5] = (uint8_t)(y >> 8);
}

static inline Change reportPack(Slots &state, const Frame &frame, uint8_t *report)
{
    Change change = {};
    for (unsigned at = 0; at < kReportBytes; at++) {
        report[at] = 0;
    }
    report[0] = kReportId;
    uint16_t now = 0;
    for (unsigned index = 0; index < frame.count; index++) {
        const Contact &contact = frame.contacts[index];
        const uint16_t bit = (uint16_t)(1u << contact.id);
        if (now & bit) {
            continue;
        }
        now |= bit;
        if (!(state.down & bit)) {
            change.downs++;
            change.downIds |= bit;
        }
        state.x[contact.id] = contact.x;
        state.y[contact.id] = contact.y;
        slotFill(report, change.filled++, 7, contact.id, contact.x, contact.y);
    }
    for (unsigned id = 1; id <= kContacts; id++) {
        const uint16_t bit = (uint16_t)(1u << id);
        if ((state.down & bit) && !(now & bit)) {
            change.ups++;
            change.upIds |= bit;
            slotFill(report, change.filled++, 4, (uint8_t)id, state.x[id], state.y[id]);
        }
    }
    state.down = now;
    report[kReportBytes - 1] = (uint8_t)change.filled;
    return change;
}

enum { kSendHeld = 1, kSendFrame = 2 };

struct Swaps {
    uint32_t count, last;
};

struct Pace {
    Frame held;
    uint64_t at;
    uint32_t since, swaps;
    uint16_t down;
    bool waiting;
};

static inline uint16_t frameIds(const Frame &frame)
{
    uint16_t ids = 0;
    for (unsigned index = 0; index < frame.count; index++) {
        ids |= (uint16_t)(1u << frame.contacts[index].id);
    }
    return ids;
}

static inline unsigned paceFrame(Pace &state, const Frame &frame, bool hold, const Swaps &swaps, uint32_t now,
                                 uint64_t at)
{
    const uint16_t ids = frameIds(frame);
    if (hold && ids && ids == state.down) {
        state.since = state.waiting ? state.since : now;
        state.held = frame;
        state.at = at;
        state.waiting = true;
        return 0;
    }
    const bool lifted = state.waiting && (state.down & ~ids);
    state.down = ids;
    state.swaps = swaps.count;
    state.waiting = false;
    return lifted ? kSendHeld | kSendFrame : kSendFrame;
}

static inline uint32_t paceLeft(const Pace &state, uint32_t now, uint32_t most)
{
    const uint32_t held = now - state.since, left = held < kPaceMs ? kPaceMs - held : 1;
    return left < most ? left : most;
}

static inline bool paceDue(Pace &state, const Swaps &swaps, uint32_t now)
{
    const bool idle = (int32_t)(now - swaps.last) >= (int32_t)kPaceIdleMs;
    if (!state.waiting || (swaps.count == state.swaps && now - state.since < kPaceMs && !idle)) {
        return false;
    }
    state.swaps = swaps.count;
    state.waiting = false;
    return true;
}

static const unsigned kTapsPerSecond = 5, kTapsPerBoot = 400;

struct Taps {
    uint16_t x[kContacts + 1], y[kContacts + 1], moved[kContacts + 1];
    uint8_t fingers[kContacts + 1];
    uint32_t start[kContacts + 1], window;
    unsigned inWindow, printed, skipped;
};

struct Tap {
    bool print;
    uint16_t x, y, moved;
    uint8_t fingers;
    uint32_t held;
    unsigned skipped;
};

static inline uint16_t distance(uint16_t fromX, uint16_t fromY, uint16_t x, uint16_t y)
{
    const uint32_t across = x > fromX ? x - fromX : fromX - x, down = y > fromY ? y - fromY : fromY - y;
    const uint32_t square = across * across + down * down;
    uint32_t root = 0;
    for (uint32_t bit = 1u << 15; bit; bit >>= 1) {
        const uint32_t next = root | bit;
        if (next * next <= square) {
            root = next;
        }
    }
    return (uint16_t)root;
}

static inline void tapDown(Taps &taps, unsigned id, uint16_t x, uint16_t y, uint32_t now)
{
    taps.x[id] = x;
    taps.y[id] = y;
    taps.moved[id] = 0;
    taps.fingers[id] = 1;
    taps.start[id] = now;
}

static inline void tapMove(Taps &taps, unsigned id, uint16_t x, uint16_t y, unsigned fingers)
{
    const uint16_t moved = distance(taps.x[id], taps.y[id], x, y);
    if (moved > taps.moved[id]) {
        taps.moved[id] = moved;
    }
    if (fingers > taps.fingers[id]) {
        taps.fingers[id] = (uint8_t)fingers;
    }
}

static inline Tap tapUp(Taps &taps, unsigned id, uint32_t now)
{
    if (now - taps.window >= 1000) {
        taps.window = now;
        taps.inWindow = 0;
    }
    Tap tap = {false, taps.x[id], taps.y[id], taps.moved[id], taps.fingers[id], now - taps.start[id], taps.skipped};
    if (taps.inWindow >= kTapsPerSecond || taps.printed >= kTapsPerBoot) {
        taps.skipped++;
        return tap;
    }
    taps.inWindow++;
    taps.printed++;
    tap.print = true;
    return tap;
}

template <class Read> static inline Dfs dfsRead(Read read)
{
    Dfs dfs = {};
    dfs.command = read(kCmdDfsr);
    dfs.enabled = dfs.command & kDfsEnable;
    if (!dfs.enabled) {
        return dfs;
    }
    for (unsigned level = 0; level < kLevels; level++) {
        dfs.perf[level] = read(kPerfDfsr + 4 * level);
    }
    for (unsigned level = 0; level < kLevels; level++) {
        if ((dfs.perf[level] >> 12) & 3) {
            dfs.m[level] = read(kPerfM + 4 * level);
            dfs.n[level] = read(kPerfN + 4 * level);
            dfs.mn |= (uint8_t)(1u << level);
        }
    }
    return dfs;
}

static inline uint64_t parentHz(uint32_t source)
{
    return source == 0 ? 19200000ull : source == 1 ? 600000000ull : source == 6 ? 300000000ull : 0;
}

static inline uint64_t dfsRate(uint32_t perf, uint32_t m, uint32_t n)
{
    const uint32_t half = perf & 0x1f, mode = (perf >> 12) & 3;
    uint64_t rate = parentHz((perf >> 8) & 7) * 2 / ((half ? half : 1) + 1);
    if (mode) {
        const uint16_t mm = (uint16_t)m, nn = (uint16_t)((~n & 0xffff) + mm);
        rate = nn ? rate * mm / nn : 0;
    }
    return rate;
}

static inline uint64_t roundRate(const uint64_t *levels, uint64_t rate)
{
    if (!levels[0]) {
        return 0;
    }
    unsigned level = 0;
    for (; level < kLevels && levels[level]; level++) {
        if (rate <= levels[level]) {
            return levels[level];
        }
    }
    return levels[level - 1];
}

static inline unsigned clockTable(const uint64_t *levels, uint64_t *table)
{
    uint64_t rate = 0;
    unsigned count = 0;
    for (; count < kTableMax; count++) {
        rate = roundRate(levels, rate + 1);
        if (!rate || (count && rate == table[count - 1])) {
            break;
        }
        table[count] = rate;
    }
    return count;
}

static inline bool clockMatch(const uint64_t *table, unsigned count, uint64_t wanted, unsigned &index, uint64_t &rate)
{
    if (!count || !wanted) {
        return false;
    }
    uint64_t best = UINT64_MAX;
    for (unsigned at = 0; at < count; at++) {
        const uint64_t divider = (table[at] + wanted - 1) / wanted, delta = wanted - table[at] / divider;
        if (delta < best) {
            index = at;
            rate = table[at];
            if (!delta) {
                return true;
            }
            best = delta;
        }
    }
    return true;
}

static inline uint64_t spiDivider(uint64_t sclk, uint64_t spi)
{
    return spi ? (sclk + spi - 1) / spi : 0;
}

static constexpr uint64_t gpiTop()
{
    return kGpiTop - kGpiEe;
}

static constexpr uint64_t gpiWord(unsigned gpii, uint32_t offset)
{
    return gpiTop() + offset + (uint64_t)kGpiiStep * gpii;
}

static constexpr uint64_t gpiChannel(unsigned gpii, unsigned channel)
{
    return gpiWord(gpii, kGpiChannels) + (uint64_t)kGpiChannelStep * channel;
}

static constexpr uint64_t gpiEvent(unsigned gpii)
{
    return gpiWord(gpii, kGpiEvents);
}

static constexpr uint64_t gpiDoorbell(unsigned gpii, unsigned channel)
{
    return gpiWord(gpii, kGpiDoorbells) + (uint64_t)kGpiDoorbellStep * channel;
}

static constexpr uint64_t gpiEventDoorbell(unsigned gpii)
{
    return gpiWord(gpii, kGpiEventDoorbells);
}

static constexpr uint64_t gpiQos(unsigned gpii, unsigned channel)
{
    return gpiChannel(gpii, channel) + kGpiQos;
}

static constexpr uint64_t gpiScratch(unsigned gpii, unsigned channel, unsigned index)
{
    return gpiChannel(gpii, channel) + kGpiScratch + 4ull * index;
}

static inline Clears staleClears(uint32_t type, uint32_t channel, uint32_t event)
{
    Clears clears = {};
    if (channel) {
        clears.writes[clears.count++] = {kChClear, channel};
    }
    if (event) {
        clears.writes[clears.count++] = {kEvClear, event};
    }
    if (type & kTypeIeob) {
        clears.writes[clears.count++] = {kIeobClear, 1};
    }
    return clears;
}

static inline bool inside(uint32_t part, uint32_t partBytes, uint32_t offset, uint32_t length)
{
    return offset >= part && length <= partBytes && offset - part <= partBytes - length;
}

static inline bool contextGood(const uint32_t *words, uint32_t length, uint64_t ring)
{
    return words[0] == length && words[1] == (uint32_t)ring && words[2] == (uint32_t)(ring >> 32);
}

static inline unsigned ringNext(unsigned index)
{
    return (index + 1) % kTres;
}

static inline uint64_t treAt(uint64_t ring, unsigned index)
{
    return ring + kElement * (index % kTres);
}

static inline unsigned txTres(Tre *out, bool duplex, uint32_t divider, uint32_t source, uint64_t address,
                              uint32_t length, const uint8_t *data)
{
    out[0] = {{0x03000004, 0, (divider & 0xfff) | (source & 0xf) << 16, 0x00220001}};
    out[1] = {{duplex ? 3u : 1u, 0, 0, duplex ? 0x00200801u : 0x00200001u}};
    if (length <= 8) {
        uint32_t words[2] = {0, 0};
        for (unsigned at = 0; at < length; at++) {
            words[at / 4] |= (uint32_t)data[at] << (8 * (at % 4));
        }
        out[2] = {{words[0], words[1], length & 0xf, 0x00110200}};
    } else {
        out[2] = {{(uint32_t)address, (uint32_t)(address >> 32), length & 0xffffff, 0x00100200}};
    }
    return 3;
}

static inline Tre rxTre(uint64_t address, uint32_t length)
{
    return {{(uint32_t)address, (uint32_t)(address >> 32), length & 0xffffff, 0x00100000}};
}

static inline Event eventParse(const uint32_t *dword, uint64_t txRing, uint64_t rxRing)
{
    Event event = {};
    event.type = (uint8_t)(dword[3] >> 16);
    event.channel = (uint8_t)(dword[3] >> 24);
    event.code = (uint8_t)(dword[2] >> 24);
    if (event.type == kEventImmediate) {
        event.length = dword[2] & 0xf;
        event.pointer = (event.channel ? rxRing : txRing) + kElement * ((dword[2] >> 8) & 0xffff);
    } else {
        event.length = dword[2] & 0xffffff;
        event.pointer = (uint64_t)dword[1] << 32 | dword[0];
    }
    return event;
}

static inline bool eventIndex(const EventRing &ring, uint32_t pointer, unsigned &index)
{
    const uint32_t offset = pointer - (uint32_t)ring.base;
    if (offset >= kEvents * kElement || (offset & (kElement - 1))) {
        return false;
    }
    index = offset / kElement;
    return true;
}

static inline void eventRecycle(EventRing &ring)
{
    ring.read = (ring.read + 1) % kEvents;
    ring.write = (ring.write + 1) % kEvents;
}

static inline uint32_t eventDoorbell(const EventRing &ring)
{
    return (uint32_t)(ring.base + kElement * ring.write);
}

static inline uint64_t partIova(uint64_t base, uint32_t part)
{
    return base + part;
}

static inline bool treOffset(uint64_t pointer, uint64_t base, uint32_t &offset)
{
    offset = (uint32_t)(pointer - base);
    return pointer >= base && pointer - base < kBufferBytes && !(offset & (kElement - 1)) &&
           (inside(kTxRing, kRingBytes, offset, kElement) || inside(kRxRing, kRingBytes, offset, kElement));
}

static inline bool eventDone(const Event &event, uint64_t base, uint32_t tre, uint32_t length, bool &good)
{
    uint32_t offset = 0;
    if ((event.type != kEventTransfer && event.type != kEventImmediate) || event.channel ||
        !treOffset(event.pointer, base, offset) || offset != tre) {
        return false;
    }
    good = event.code != kCodeError && event.length == length;
    return true;
}

static inline void pageSelect(uint32_t address, uint8_t *out)
{
    out[0] = 0xff;
    out[1] = (uint8_t)(address >> 15);
    out[2] = (uint8_t)(address >> 7);
}

static inline uint8_t readHead(uint32_t address)
{
    return (uint8_t)(address & 0x7f);
}

static inline uint8_t writeHead(uint32_t address)
{
    return (uint8_t)((address & 0x7f) | 0x80);
}

static inline bool versionGood(const uint8_t *version)
{
    return (uint8_t)(version[0] + version[1]) == 0xff;
}

static inline bool running(uint8_t state)
{
    return state >= kRunFirst && state <= kRunLast;
}

static inline bool imageParse(const uint8_t *data, size_t size, Image &image)
{
    image = {};
    size_t blocks = size / kBlock;
    while (blocks) {
        const uint8_t *end = data + blocks * kBlock - 3;
        if ((end[0] == 'N' && end[1] == 'V' && end[2] == 'T') || (end[0] == 'M' && end[1] == 'O' && end[2] == 'D')) {
            break;
        }
        blocks--;
    }
    if (!blocks || size < kTable + kEntry) {
        return false;
    }
    const uint8_t *version = data + (blocks - 1) * kBlock;
    if (!versionGood(version)) {
        return false;
    }
    image.version = version[0];
    image.product = le16(version + 34);
    const uint32_t end = le32(data);
    if (end > size) {
        return false;
    }
    image.dual = data[0x20] & 2;
    image.dma = data[0x29] & 1;
    const uint32_t limit = image.dual ? end / 2 : end;
    image.table = limit > kTable ? (limit - kTable + kEntry - 1) / kEntry : 0;
    image.extra = (data[0x28] & 0x10) ? data[0x28] & 0xf : 0;
    image.count = 2 + image.table + image.dual + image.extra;
    if (image.count > kSegments) {
        return false;
    }
    for (unsigned index = 0; index < 2; index++) {
        image.segments[index] = {le32(data + 12 * index), le32(data + 12 * index + 4), le32(data + 12 * index + 8),
                                 le32(data + 0x18 + 4 * index)};
    }
    for (unsigned index = 2; index < image.count; index++) {
        const unsigned n = index - 2;
        size_t at = 0;
        if (n < image.table) {
            at = kTable + (size_t)n * kEntry;
        } else if (image.dual && n == image.table) {
            at = (size_t)end - kEntry;
        } else {
            at = image.segments[1].source + (size_t)(n - image.table - image.dual) * kEntry;
        }
        if (at > size - kEntry) {
            return false;
        }
        image.segments[index] = {le32(data + at + 8), le32(data + at), le32(data + at + 4), le32(data + at + 12)};
    }
    for (unsigned index = 0; index < image.count; index++) {
        const Segment &segment = image.segments[index];
        if (segment.source > size || segment.length > size - segment.source) {
            return false;
        }
    }
    return true;
}

static inline uint64_t pathDiv(uint64_t value, uint64_t base)
{
    return value && value < base ? 1 : value / base;
}

static inline bool pathLinux(const PathBcm &bcm, uint32_t unit, uint32_t width, uint32_t &x, uint32_t &y)
{
    if (bcm.mask) {
        x = bcm.keepalive ? 1 : 0;
        y = 1;
        return true;
    }
    if (!unit) {
        return false;
    }
    uint64_t vx = pathDiv(pathDiv((uint64_t)kPathKbps * width, bcm.busWidth * bcm.channels) * kPathScale, unit);
    uint64_t vy = pathDiv(pathDiv((uint64_t)kPathKbps * width, bcm.busWidth) * kPathScale, unit);
    if (bcm.keepalive && !vx && !vy) {
        vx = vy = 1;
    }
    x = (uint32_t)(vx > kPathMax ? kPathMax : vx);
    y = (uint32_t)(vy > kPathMax ? kPathMax : vy);
    return true;
}

static inline PathVote pathVote(const PathBcm &bcm, uint32_t x, uint32_t y, bool done, uint32_t ledger)
{
    if (!done) {
        return bcm.mask ? PathVote{x, y, 'N'} : PathVote{kPathMax, kPathMax, 'T'};
    }
    const uint32_t lx = (ledger >> 14) & kPathMax, ly = ledger & kPathMax;
    const PathVote vote = {lx > x ? lx : x, ly > y ? ly : y, 'M'};
    if (vote.x == lx && vote.y == ly) {
        return {vote.x, vote.y, 'L'};
    }
    if (vote.x == x && vote.y == y) {
        return {vote.x, vote.y, 'N'};
    }
    return vote;
}

static inline uint32_t pathWord(bool commit, uint32_t x, uint32_t y)
{
    return (commit ? 1u << 30 : 0) | (x || y ? 1u << 29 : 0) | (x & kPathMax) << 14 | (y & kPathMax);
}

static inline void pathOrder(const uint32_t *vcd, unsigned *order, bool *commit)
{
    for (unsigned index = 0; index < kPathBcms; index++) {
        unsigned at = index;
        while (at && vcd[order[at - 1]] > vcd[index]) {
            order[at] = order[at - 1];
            at--;
        }
        order[at] = index;
    }
    for (unsigned index = 0; index < kPathBcms; index++) {
        commit[index] = index + 1 == kPathBcms || vcd[order[index]] != vcd[order[index + 1]];
    }
}

template <typename Clock, typename Look, typename Rest>
static inline bool lookFor(uint64_t limit, uint64_t step, uint64_t &apart, Clock clock, Look look, Rest rest)
{
    uint64_t last = clock(), looked = 0;
    for (;;) {
        const uint64_t now = clock(), span = now - last;
        last = now;
        looked += span < step ? span : step;
        apart = span > apart ? span : apart;
        if (look()) {
            return true;
        }
        if (looked >= limit) {
            return false;
        }
        rest();
    }
}

static inline bool bankSpi(unsigned bank, uint32_t &spi)
{
    if (bank < kSmmuFirstBank || bank - kSmmuFirstBank >= kSmmuBanks) {
        return false;
    }
    spi = kBankSpis[bank - kSmmuFirstBank];
    return true;
}

static inline uint32_t spiEnabler(uint32_t spi)
{
    return 0x100 + 4 * ((spi + 32) / 32);
}

static inline uint32_t spiBit(uint32_t spi)
{
    return 1u << ((spi + 32) % 32);
}

}
