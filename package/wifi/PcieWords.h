// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "Wifi.h"

namespace wifi {

struct Field {
    uint32_t offset, mask, value;
};

struct PhyWord {
    uint16_t offset;
    uint8_t value;
};

struct PhyTable {
    uint32_t base;
    const PhyWord *words;
    unsigned count;
};

struct PinSet {
    uint8_t pin;
    uint32_t word;
};

struct Branch {
    uint32_t offset;
    bool gated;
};

struct Root {
    const char *name;
    uint32_t command, value;
};

struct Rails {
    Reading read[kRails];
    uint32_t done;
    unsigned proven;
};

struct RailVote {
    const char *name;
    uint32_t word, read, value;
};

struct Chip {
    uint32_t id, revision, subsystem, bytes, version;
};

enum class RailReads { kOpen, kWholeRail, kOwnVote };

static const RailReads kRailReads = RailReads::kOwnVote;
static const uint32_t kLowRails = 0;

static const uint32_t kAllRails = (1u << kRails) - 1, kRailVotes = 3 * kRails, kHighMode = 7, kWhole = UINT32_MAX;

static const uint32_t kPinFields = 0x3ff, kPinHigh = 1u << 1;
static const PinSet kWlanEnable = {16, 0x2c1}, kPerst = {94, 0x201}, kClockRequest = {95, 0x007}, kWake = {96, 0x003};

static const uint32_t kSwitchVote = 0x5214c, kPcieGate = 0x6b004, kPhyGate = 0x6c000, kGateStatus = 4;
static const Field kGateWaits = {0, 0x00fff006, 0x00282000}, kGateRetain = {0, 1u << 11, 1u << 11};

static const uint32_t kPllMode = 0x00000, kPllVote = 0x52020, kPllLocked = 1u << 31;
static const Root kAuxRoot = {"aux", 0x6b074, 0x001}, kRchngRoot = {"rchng", 0x6b058, 0x605};
static const uint32_t kRootFields = 0x0010371f, kRootUpdate = 1u << 0, kRootForce = 1u << 1, kRootOff = 1u << 31;
static const Field kClockVotes[] = {{0x52000, 0x00481000, 0x00481000}, {0x52008, 0x6f, 0x6f}};
static const Field kPipeVote = {0x52008, 1u << 4, 1u << 4}, kReferenceClock = {0x31100, 1, 1};
static const Branch kBranches[] = {{0x6b03c, false}, {0x6b038, true},  {0x6b020, true},
                                   {0x6b01c, false}, {0x10058, true}, {0x6b054, false}};
static const uint32_t kPipeMux = 0x6b070, kPipeFields = 3, kPipePhy = 0, kPipeReference = 2;
static const uint32_t kPcieReset = 0x6b000, kPhyReset = 0x6c01c;

static const uint64_t kParf = 0x01c00000, kPhy = 0x01c06000, kDbi = 0x60000000, kAtu = 0x60001000;
static const uint64_t kConfig = 0x60100000, kBar = 0x60400000;
static const uint32_t kParfBytes = 0x3000, kPhyBytes = 0x2000, kConfigBytes = 0x100000, kBarBytes = 0x200000;
static_assert(!(kBar & (kBarBytes - 1)), "the chip fixes the address bits below its BAR's size at zero");

static const Field kParfWords[] = {{0x1000, 0xf, 4},
                                   {0x0040, 1u << 0, 0},
                                   {0x0350, kWhole, static_cast<uint32_t>(kDbi)},
                                   {0x0354, kWhole, 0},
                                   {0x0634, kWhole, static_cast<uint32_t>(kAtu)},
                                   {0x0638, kWhole, 0},
                                   {0x0358, kWhole, 0},
                                   {0x035c, kWhole, 0x80000000},
                                   {0x0000, 1u << 29, 0},
                                   {0x0174, 1u << 4, 1u << 4},
                                   {0x0020, 1u << 5, 0},
                                   {0x01a8, 1u << 31, 1u << 31}};
static const Field kParfPhyDown = {0x40, 1u << 0, 1u << 0};
static const Field kTraining = {0x1b0, 1u << 8, 1u << 8};
static const uint32_t kTrainingState = 0x3f;

static const PhyWord kPhyPll[] = {
    {0x0c0, 0x01}, {0x0cc, 0x62}, {0x0d0, 0x02}, {0x060, 0xf8}, {0x064, 0x01}, {0x000, 0x93}, {0x004, 0x01},
    {0x0e0, 0x90}, {0x0e4, 0x82}, {0x0f4, 0x07}, {0x070, 0x02}, {0x010, 0x02}, {0x074, 0x16}, {0x014, 0x16},
    {0x078, 0x36}, {0x018, 0x36}, {0x110, 0x08}, {0x0bc, 0x0a}, {0x120, 0x42}, {0x080, 0x04}, {0x084, 0x0d},
    {0x020, 0x0a}, {0x024, 0x1a}, {0x088, 0x41}, {0x028, 0x34}, {0x090, 0xab}, {0x094, 0xaa}, {0x098, 0x01},
    {0x030, 0x55}, {0x034, 0x55}, {0x038, 0x01}, {0x140, 0x14}, {0x164, 0x34}, {0x03c, 0x01}, {0x01c, 0x04},
    {0x174, 0x16}, {0x1bc, 0x0f}, {0x170, 0xa0}};
static const PhyWord kPhySend[] = {{0x084, 0x15}, {0x090, 0x3f}, {0x0e4, 0x02}, {0x040, 0x06}, {0x03c, 0x18}};
static const PhyWord kPhyReceive[] = {
    {0x1a4, 0x38}, {0x0dc, 0x11}, {0x160, 0xbf}, {0x164, 0xbf}, {0x168, 0xb7}, {0x16c, 0xea}, {0x15c, 0x3f},
    {0x174, 0x5c}, {0x178, 0x9c}, {0x17c, 0x1a}, {0x180, 0x89}, {0x170, 0xdc}, {0x188, 0x94}, {0x18c, 0x5b},
    {0x190, 0x1a}, {0x194, 0x89}, {0x0cc, 0x00}, {0x008, 0x09}, {0x014, 0x05}, {0x04c, 0x08}, {0x050, 0x08},
    {0x0d8, 0x0f}, {0x118, 0x1c}, {0x0f8, 0x07}, {0x1f8, 0x08}};
static const PhyWord kPhyCoding[] = {{0x0dc, 0x05}, {0x188, 0x77}, {0x198, 0x0b}, {0x1e0, 0x0f}, {0x1d0, 0x8c}};
static const PhyWord kPhyPcie[] = {{0x0a4, 0x1e}, {0x0f4, 0x27}, {0x00c, 0x1d},
                                   {0x014, 0x07}, {0x020, 0xc1}, {0x094, 0x00}};

template <unsigned kCount>
constexpr PhyTable phyTable(uint32_t base, const PhyWord (&words)[kCount])
{
    return {base, words, kCount};
}

static constexpr PhyTable kPhyTables[] = {phyTable(0x0000, kPhyPll),     phyTable(0x0e00, kPhySend),
                                          phyTable(0x1000, kPhyReceive), phyTable(0x1600, kPhySend),
                                          phyTable(0x1800, kPhyReceive), phyTable(0x0200, kPhyCoding),
                                          phyTable(0x0600, kPhyPcie)};
static const Field kPhyPower = {0x240, 3, 3}, kPhyHeld = {0x200, 1, 1}, kPhyStart = {0x244, 3, 3};
static const uint32_t kPhyStatus = 0x214, kPhyBusy = 1u << 6;

static const uint32_t kViewport = 0x900, kUnlock = 0x8bc, kPortSpeed = 0x80c, kExpress = 0x10, kLinkWord = 0x10;
static const uint32_t kIds = 0x00, kCommand = 0x04, kRevision = 0x08, kBar0 = 0x10, kSubsystem = 0x2c;
static const uint32_t kCapabilities = 0x34, kMemoryOn = 1u << 1, kMasterOn = 1u << 2, kBarWide = 1u << 2;
static const uint32_t kBusKbps = 500000, kPathBytes = 16, kBusMost = 0x3fff;
static const uint32_t kAtuConfig = 4, kAtuMemory = 0, kAtuControl = 4, kAtuOn = 1u << 31, kAtuWords = 8;
static const uint32_t kChipBus = 1u << 24;

static const uint32_t kChipId = 0x110717cb, kChipRevision = 1, kChipMajor = 2;
static const uint32_t kChipWindow = 0x310c, kChipVersion = 0x01b00000, kChipWindowOn = 1u << 30;

static inline uint32_t changed(uint32_t old, const Field &field)
{
    return (old & ~field.mask) | (field.value & field.mask);
}

static inline bool holds(uint32_t value, const Field &field)
{
    return value != kWhole && !((value ^ field.value) & field.mask);
}

static inline Field cleared(const Field &field)
{
    return {field.offset, field.mask, 0};
}

static inline uint32_t railTarget(const Rail &rail, uint32_t word)
{
    return word == 1 ? 1 : !rail.millivolts ? 0 : word == 0 ? rail.millivolts : kHighMode;
}

static inline uint32_t railWord(const Reading &read, uint32_t word)
{
    return word == 0 ? read.millivolts : word == 1 ? read.on : read.mode;
}

static inline bool railLow(const Rail &rail, const Reading &read)
{
    return railWord(read, 0) < railTarget(rail, 0) || railWord(read, 1) < railTarget(rail, 1) ||
           railWord(read, 2) < railTarget(rail, 2);
}

static inline bool railVoteRight(const RailVote &vote)
{
    return vote.value > vote.read &&
           ((vote.word == 0 && vote.value <= 0x1fff) || (vote.word == 1 && vote.value == 1) ||
            (vote.word == 2 && vote.value == kHighMode));
}

static inline uint32_t railsAllowed(RailReads reads, uint32_t low)
{
    return reads == RailReads::kOwnVote ? kAllRails : reads == RailReads::kWholeRail ? low & kAllRails : 0;
}

static inline const char *railPlan(const Rails &rails, RailReads reads, uint32_t low, RailVote (&votes)[kRailVotes],
                                   unsigned &count)
{
    static const uint32_t kOrder[][2] = {{2, 3}, {0, 2}};
    count = 0;
    if (reads == RailReads::kOpen) {
        return "rail reads undecided";
    }
    if (rails.done != kAllRails || !rails.proven) {
        return "rails unproven";
    }
    for (unsigned index = 0; index < kRails; index++) {
        if (railLow(kRail[index], rails.read[index]) && !(railsAllowed(reads, low) & 1u << index)) {
            return "a rail reads low";
        }
    }
    for (const uint32_t (&words)[2] : kOrder) {
        for (unsigned index = 0; index < kRails; index++) {
            const Rail &rail = kRail[index];
            for (uint32_t word = words[0]; word < words[1]; word++) {
                const RailVote vote = {rail.name, word, railWord(rails.read[index], word), railTarget(rail, word)};
                if (vote.value > vote.read) {
                    votes[count++] = vote;
                }
            }
        }
    }
    return nullptr;
}

static inline bool pllOn(uint32_t mode)
{
    return mode != kWhole && (mode & kPllLocked);
}

static inline bool linkUp(uint32_t word)
{
    return word != kWhole && (word & 1u << 29);
}

static inline uint32_t linkGeneration(uint32_t word)
{
    return word >> 16 & 0xf;
}

static inline uint32_t linkLanes(uint32_t word)
{
    return word >> 20 & 0x3f;
}

static inline uint32_t memoryWindow(uint32_t base, uint32_t bytes)
{
    return (base >> 16 & 0xfff0) | ((base + bytes - 1) & 0xfff00000);
}

static inline void portWords(uint32_t express, Field (&words)[12])
{
    const Field filled[] = {{kUnlock, 1, 1},
                            {express + 0x30, 0xf, 2},
                            {express + 0x0c, 0x3ff, 0x22},
                            {0x710, 0x003f00a0, 0x00030020},
                            {kPortSpeed, 0x1f00, 0x100},
                            {kBar0, kWhole, 0},
                            {kBar0 + 4, kWhole, 0},
                            {0x18, 0x00ffffff, 0x00ff0100},
                            {0x20, kWhole, memoryWindow(static_cast<uint32_t>(kBar), kBarBytes)},
                            {kCommand, kWhole, kMemoryOn},
                            {kPortSpeed, 1u << 17, 1u << 17},
                            {kUnlock, 1, 0}};
    for (unsigned index = 0; index < 12; index++) {
        words[index] = filled[index];
    }
}

static inline void atuWords(unsigned region, uint32_t type, uint32_t base, uint32_t bytes, uint32_t target,
                            Field (&words)[kAtuWords])
{
    const uint32_t at = region << 9;
    const Field filled[] = {{at + 0x08, kWhole, base},
                            {at + 0x0c, kWhole, 0},
                            {at + 0x10, kWhole, base + bytes - 1},
                            {at + 0x20, kWhole, 0},
                            {at + 0x14, kWhole, target},
                            {at + 0x18, kWhole, 0},
                            {at + 0x00, kWhole, type},
                            {at + kAtuControl, kWhole, kAtuOn | 1u << 27}};
    for (unsigned index = 0; index < kAtuWords; index++) {
        words[index] = filled[index];
    }
}

template <typename Read>
static inline uint32_t capability(Read &&read, uint32_t id)
{
    const uint32_t status = read(kCommand);
    if (status == kWhole || !(status & 1u << 20)) {
        return 0;
    }
    uint32_t at = read(kCapabilities) & 0xfc;
    for (unsigned steps = 0; steps < 48 && at >= 0x40; steps++) {
        const uint32_t word = read(at);
        if (word == kWhole) {
            return 0;
        }
        if ((word & 0xff) == id) {
            return at;
        }
        at = word >> 8 & 0xfc;
    }
    return 0;
}

static inline bool chipAnswers(uint32_t id)
{
    return id && id != kWhole && (id & 0xffff) != 1;
}

static inline uint32_t barSize(uint32_t word)
{
    return word == kWhole || word & 1 ? 0 : ~(word & ~0xfu) + 1;
}

static inline uint32_t chipSelect(uint32_t address)
{
    return kChipWindowOn | (address >> 19 & 0x3f);
}

static inline uint32_t chipOffset(uint32_t address)
{
    return 0x80000 | (address & 0x7ffff);
}

static inline bool chipRight(const Chip &chip)
{
    return chip.id == kChipId && chip.revision == kChipRevision && chip.subsystem == kChipId &&
           chip.bytes == kBarBytes && chip.version != kWhole && (chip.version >> 8 & 0xf) == kChipMajor;
}

static inline uint32_t busVote(uint32_t unit, uint32_t width, uint32_t kbps, uint32_t bytes)
{
    const uint64_t vote = unit ? static_cast<uint64_t>(kbps) * width / bytes * 1000 / unit : kBusMost;
    return vote < 1 ? 1 : vote > kBusMost ? kBusMost : static_cast<uint32_t>(vote);
}

static inline uint32_t linkKbps(uint32_t generation, uint32_t lanes)
{
    return (generation == 2 || generation == 1) && (lanes == 1 || lanes == 2) ? kBusKbps / 2 * generation * lanes : 0;
}

void announce(const char *block, unsigned level);
const char *linkRead(const Rails &rails, unsigned level);

}
