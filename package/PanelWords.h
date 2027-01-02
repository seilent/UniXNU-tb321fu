// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

namespace panel {

static const uint32_t kPipes = 10, kControls = 6, kLinks = 2, kRegisters = 2, kMixers = 6, kStages = 5;
static const uint32_t kPipe[kPipes] = {0x4000, 0x6000, 0x8000, 0xa000, 0x24000, 0x26000, 0x28000, 0x2a000, 0x2c000,
                                       0x2e000};
static const uint8_t kFlushBit[kPipes] = {0, 1, 2, 18, 11, 12, 24, 25, 13, 14};
static const uint8_t kFetchBit[kPipes] = {16, 17, 18, 19, 0, 1, 2, 3, 4, 5};
static const uint32_t kStage[kStages] = {0x0, 0x40, 0x70, 0xa0, 0xb8};
static const uint32_t kControl = 0x15000, kControlStep = 0x1000, kLink = 0x35000, kLinkStep = 0x1000;
static const uint32_t kSize = 0x0, kPlace = 0x8, kOutSize = 0xc, kOutPlace = 0x10, kSource = 0x14, kSecond = 0x18,
                      kStride = 0x24, kFormat = 0x30, kReading = 0xa4, kSecondReading = 0xa8, kSecondPlace = 0x168,
                      kSecondSize = 0x16c, kRects = 0x170, kSecondFormat = 0x174;
static const uint32_t kFlush = 0x18, kLinksOn = 0xf4, kFetchOn = 0xfc;
static const uint32_t kConfig = 0x4, kAcross = 0x8, kDown = 0xc, kFirst = 0x1c, kEnd = 0x24, kCounting = 0xa8,
                      kFrames = 0xac, kLine = 0xb0, kFetchFrom = 0x170, kSignControl = 0x180, kSign = 0x184,
                      kRunning = 0x26c;
static const uint32_t kEvents = 0x14, kEventsClear = 0x18, kLinkEvents = 15u << 26, kUnderruns = 1u << 26 | 1u << 28;
static const uint32_t kParts = 16;
static const uint32_t kLinkBits = 1u << 1 | 1u << 2, kSecondRect = 1u << 1;
static const uint32_t kRegion = 0xd5100000, kRegionBytes = 0x2b00000;
static const uint32_t kBuffers = 3, kThird = 0xb8000000, kRuns = 16;
static const uint32_t kClockOff = 1u << 31, kGated = 1u << 0 | 1u << 1, kPowerOn = 1u << 31, kTranslates = 1u << 0;
static const uint32_t kStream = 0x1c00, kValid = 1u << 31;
static const uint32_t kSignClear = 1u << 10, kSignRun = 1u << 31 | 1u << 24 | 1u << 8 | 1u,
                      kSignReady = 1u << 9, kSignOn = 1u << 8;
static const uint32_t kLineFrom = 200, kLineTo = 2500, kOpenFor = 3, kSettle = 8, kGuard = 60,
                      kSteadyMilliHertz = 60000;

struct Pipe {
    uint32_t source, second, stride, format, size, place, outSize, outPlace, rects, secondSize, secondPlace,
        secondFormat, reading, secondReading;
};

struct Control {
    uint32_t flush, links, fetch, stage[kMixers][kStages];
};

struct Place {
    uint8_t word, shift, mask, more;
};

static const Place kFirstPlace[kPipes] = {{0, 0, 7, 0}, {0, 3, 7, 2}, {0, 6, 7, 4}, {0, 26, 7, 6}, {0, 18, 7, 16},
                                          {0, 21, 7, 18}, {2, 0, 15, 0}, {2, 4, 15, 0}, {4, 0, 15, 0}, {4, 4, 15, 0}};
static const Place kRectPlace[kPipes] = {{3, 0, 15, 0}, {3, 4, 15, 0}, {3, 8, 15, 0}, {3, 12, 15, 0}, {2, 8, 15, 0},
                                         {2, 12, 15, 0}, {2, 16, 15, 0}, {2, 20, 15, 0}, {4, 8, 15, 0}, {4, 12, 15, 0}};

struct Link {
    uint32_t config, across, down, counting, running, fetchFrom, first, end, passed;
    bool moves;
};

struct Bank {
    bool found;
    uint32_t slot, match, route, attributes, control, faults;
};

struct Reads {
    Pipe pipe[kPipes];
    Control control[kControls];
    Link link[kLinks];
    Bank bank;
    uint32_t milliHertz;
    uint64_t half[2], third[2];
};

struct Wanted {
    uint32_t first, other, bytes, stride, width, height, third;
};

struct Run {
    uint64_t base, bytes;
};

struct Claim {
    const char *absent, *fault;
    Run owner;
};

struct Register {
    uint32_t offset, reading, add;
};

struct Plan {
    Register registers[kRegisters];
    uint32_t count, flush, mask, lit;
    bool reads;
};

static inline bool busRuns(uint32_t bus)
{
    return bus != UINT32_MAX && (!(bus & kClockOff) || (bus & kGated) == kGated);
}

static inline bool clocksRun(uint32_t bus, uint32_t power, uint32_t registers, uint32_t core)
{
    return busRuns(bus) && (power & kPowerOn) && !(registers & kClockOff) && !(core & kClockOff);
}

static inline bool inside(uint32_t address, uint32_t base, uint32_t bytes)
{
    return address >= base && address - base < bytes;
}

static inline uint32_t stageWord(uint32_t mixer, uint32_t word)
{
    return !word && mixer == 5 ? 0x24 : kStage[word] + 4 * mixer;
}

static inline bool staged(const Control &control, const Place &place)
{
    for (const uint32_t (&words)[kStages] : control.stage) {
        if ((words[place.word] >> place.shift & place.mask) || (!place.word && (words[1] >> place.more & 3))) {
            return true;
        }
    }
    return false;
}

static inline bool plainWords(uint32_t format)
{
    return (format & (3u << 9)) == 3u << 9 && !(format & (3u << 30 | 1u << 22 | 1u << 15 | 1u << 14));
}

static inline const char *bankFault(const Bank &bank)
{
    if (!bank.found) {
        return "no stream entry for the display";
    }
    if ((bank.route >> 16) & 3) {
        return "the display's stream goes to no bank";
    }
    return bank.control & kTranslates ? "the display's bank translates" : nullptr;
}

static inline const char *rateFault(uint32_t milliHertz)
{
    const bool known = (milliHertz >= 119000 && milliHertz <= 121000) || (milliHertz >= 164000 && milliHertz <= 166000);
    return known ? nullptr : "the refresh rate is neither 120 nor 165 Hz";
}

static inline uint32_t lastLine(const Link &link)
{
    const uint32_t across = link.across >> 16, lines = across ? link.down / across : 0;
    if (!(link.config >> 31)) {
        return lines > kGuard ? lines - kGuard : 0;
    }
    const uint32_t fetch = across ? link.fetchFrom / across : 0;
    return fetch >= kLineTo + kGuard && fetch < lines ? fetch - kGuard : kLineTo;
}

static inline bool fetchInside(const Link &link)
{
    if (!(link.config >> 31) || !link.fetchFrom || link.fetchFrom >= link.down) {
        return false;
    }
    if (link.first && link.first < link.end && link.end < link.down) {
        return link.fetchFrom >= link.first && link.fetchFrom <= link.end;
    }
    return link.fetchFrom / (link.across >> 16) < kLineTo + kGuard;
}

static inline const char *linkFault(const Link (&link)[kLinks])
{
    for (const Link &one : link) {
        if (!(one.running & 1)) {
            return "a link does not run";
        }
        if (!one.passed || !one.moves) {
            return "a link does not count its refreshes";
        }
        if (one.across != link[0].across || one.down != link[0].down) {
            return "the links differ in their times";
        }
        if (one.passed + 1 - link[0].passed > 2) {
            return "the links differ in their refreshes";
        }
        if (!(one.across >> 16) || (one.down / (one.across >> 16)) <= kLineTo + kGuard) {
            return "the lines of a refresh are too few";
        }
        if (fetchInside(one)) {
            return "the early fetch begins inside the picture";
        }
    }
    return nullptr;
}

static inline const char *judge(const Reads &reads, const Wanted &wanted, Plan &plan)
{
    plan = Plan();
    const char *fault = bankFault(reads.bank);
    fault = fault ? fault : linkFault(reads.link);
    fault = fault ? fault : rateFault(reads.milliHertz);
    if (fault) {
        return fault;
    }
    const Control *owner = nullptr;
    uint32_t owners = 0;
    for (uint32_t i = 0; i < kControls; i++) {
        if (reads.control[i].links & kLinkBits) {
            owners++;
            plan.flush = kControl + i * kControlStep + kFlush;
            owner = &reads.control[i];
            if ((reads.control[i].links & kLinkBits) != kLinkBits) {
                return "a control drives one link alone";
            }
        }
    }
    if (owners != 1) {
        return "not one control for both links";
    }
    uint32_t across = 0;
    bool starts[2] = {};
    plan.reads = true;
    for (uint32_t i = 0; i < kPipes; i++) {
        const Pipe &pipe = reads.pipe[i];
        const bool two = pipe.rects & kSecondRect;
        if (inside(pipe.source, wanted.other, wanted.bytes) ||
            (two && inside(pipe.second, wanted.other, wanted.bytes))) {
            return "a pipe points into the free half";
        }
        const bool one = staged(*owner, kFirstPlace[i]), other = staged(*owner, kRectPlace[i]);
        if (!one && !other) {
            continue;
        }
        if (!one || other != two) {
            return "a lit pipe has a rectangle that is not staged";
        }
        if (owner->fetch && !(owner->fetch >> kFetchBit[i] & 1)) {
            return "a staged pipe is not fetched";
        }
        const uint32_t sources[2] = {pipe.source, pipe.second}, sizes[2] = {pipe.size, pipe.secondSize};
        const uint32_t places[2] = {pipe.place, pipe.secondPlace}, readings[2] = {pipe.reading, pipe.secondReading};
        if (!plainWords(pipe.format) || (two && !plainWords(pipe.secondFormat))) {
            return "a lit pipe reads another format";
        }
        for (uint32_t rect = 0; rect < (two ? 2u : 1u); rect++) {
            const uint32_t add = sources[rect] - wanted.first;
            if (!inside(sources[rect], wanted.first, wanted.stride) || (add & 3)) {
                return "a lit pipe starts elsewhere";
            }
            if ((pipe.stride >> (16 * rect) & 0xffff) != wanted.stride) {
                return "a lit pipe has another stride";
            }
            const uint32_t start = add / 4 + (places[rect] & 0xffff), width = sizes[rect] & 0xffff;
            if (places[rect] >> 16 || sizes[rect] >> 16 != wanted.height || (start && start != wanted.width / 2) ||
                (width != wanted.width && width != wanted.width / 2) || starts[start != 0]) {
                return "a lit pipe has another size or place";
            }
            if (plan.count == kRegisters) {
                return "more than two sources are lit";
            }
            starts[start != 0] = true;
            across += width;
            plan.registers[plan.count++] = {kPipe[i] + (rect ? kSecond : kSource),
                                            kPipe[i] + (rect ? kSecondReading : kReading), add};
            plan.reads = plan.reads && readings[rect] == sources[rect];
        }
        plan.mask |= 1u << kFlushBit[i];
        plan.lit |= 1u << i;
    }
    if (!plan.count || !starts[0] || across != wanted.width) {
        return "the lit pipes do not cover the panel";
    }
    if (owner->flush & plan.mask) {
        return "a flush is left open";
    }
    if (reads.half[0] != reads.half[1]) {
        return "the free half changes";
    }
    return nullptr;
}

static inline bool overlaps(const Run &one, const Run &other)
{
    return one.base <= other.base ? other.bytes && other.base - one.base < one.bytes
                                  : one.bytes && one.base - other.base < other.bytes;
}

static inline Claim claimRun(const Run *runs, uint32_t count, const Run *kept, uint32_t keptCount, uint32_t bytes)
{
    for (uint32_t i = 0; i < keptCount; i++) {
        if (overlaps(kept[i], {kThird, bytes})) {
            return {"the loader keeps the place back", nullptr, kept[i]};
        }
    }
    const Run *found = nullptr;
    for (uint32_t i = 0; i < count && !found; i++) {
        found = runs[i].base == kThird && runs[i].bytes ? &runs[i] : nullptr;
    }
    if (!found) {
        return {"no free run begins at the place", nullptr, {0, 0}};
    }
    for (uint32_t i = 0; i < count; i++) {
        if (&runs[i] != found && overlaps(runs[i], *found)) {
            return {nullptr, "another run overlaps the free run", runs[i]};
        }
    }
    return {found->bytes < bytes ? "the free run is too short" : nullptr, nullptr, *found};
}

static inline Claim claimReads(const Reads &reads, const Wanted &wanted)
{
    for (const Pipe &pipe : reads.pipe) {
        if (inside(pipe.source, wanted.third, wanted.bytes)) {
            return {nullptr, "a pipe points into the place",
                    {pipe.source, (uint64_t)(pipe.stride & 0xffff) * (pipe.size >> 16)}};
        }
        if ((pipe.rects & kSecondRect) && inside(pipe.second, wanted.third, wanted.bytes)) {
            return {nullptr, "a pipe points into the place",
                    {pipe.second, (uint64_t)(pipe.stride >> 16) * (pipe.secondSize >> 16)}};
        }
    }
    return {nullptr, reads.third[0] != reads.third[1] ? "the memory of the place changes" : nullptr, {0, 0}};
}

static inline uint32_t baseOf(const Wanted &wanted, uint32_t buffer)
{
    return buffer == 2 ? wanted.third : buffer ? wanted.other : wanted.first;
}

static inline uint32_t nextBuffer(uint32_t buffers, uint32_t shown, uint32_t leaving)
{
    return buffers == kBuffers ? kBuffers - shown - leaving : 1 - shown;
}

static inline bool turnCome(uint32_t buffers, bool free, bool stayed)
{
    return stayed && (buffers != kBuffers || free);
}

static inline bool compareDue(uint64_t since, uint32_t every, uint32_t buffer, uint64_t compared, uint32_t buffers = 2)
{
    return every && since >= every && buffer == compared / kParts % buffers;
}

static inline bool freed(uint32_t flush, uint32_t mask, uint32_t frames, uint32_t shownAt)
{
    return !(flush & mask) && frames != shownAt;
}

static inline bool oneBuffer(uint32_t seconds, uint32_t span)
{
    return span && !(seconds / span & 1);
}

static inline uint32_t lastLine(const Link (&link)[kLinks])
{
    const uint32_t one = lastLine(link[0]), other = lastLine(link[1]);
    return one < other ? one : other;
}

static inline uint32_t stayFor(uint32_t milliHertz)
{
    return (milliHertz + kSteadyMilliHertz / 2) / kSteadyMilliHertz;
}

static inline bool stayed(uint32_t frame, uint32_t firstAt, uint32_t stay)
{
    return frame + 1 - firstAt >= stay;
}

static inline uint32_t untilRefresh(uint32_t line, uint32_t lines, uint32_t refreshUs)
{
    const uint32_t left = line < lines ? (uint32_t)((uint64_t)(lines - line) * refreshUs / lines) : 0;
    return left < 100 ? 100 : left > 2000 ? 2000 : left;
}

struct Turn {
    uint32_t frame, refreshes, missed, sign[kLinks], changes[kLinks], at[kLinks];
};

static inline void turnStep(Turn &turn, uint32_t frame, const uint32_t (&sign)[kLinks])
{
    if (frame == turn.frame) {
        return;
    }
    turn.refreshes++;
    turn.missed += frame - turn.frame - 1;
    turn.frame = frame;
    for (uint32_t i = 0; i < kLinks; i++) {
        if (sign[i] != turn.sign[i]) {
            turn.sign[i] = sign[i];
            turn.changes[i]++;
            turn.at[i] = frame;
        }
    }
}

static inline const char *turnFault(const Turn &turn, uint32_t changes)
{
    if (turn.missed) {
        return "a refresh was missed";
    }
    if (turn.changes[0] != changes || turn.changes[1] != changes) {
        return changes ? "the signature did not change once on each link" : "the signature does not stand";
    }
    return turn.at[0] == turn.at[1] ? nullptr : "the links changed in different refreshes";
}

struct Signs {
    uint32_t frame, sign[kLinks], open, granted, settled;
    bool seen, one;
    uint64_t grants, refreshes, missed, pairs, changes, loose[2];
};

static inline bool signTime(uint32_t line)
{
    return line >= kLineFrom && line < kLineTo;
}

static inline void signStep(Signs &signs, uint32_t frame, const uint32_t (&sign)[kLinks], uint64_t grants, bool one)
{
    if (signs.seen && frame == signs.frame) {
        return;
    }
    if (grants != signs.grants) {
        const uint64_t more = grants - signs.grants;
        signs.open = signs.open + more > 2 ? 2 : signs.open + (uint32_t)more;
        signs.grants = grants;
        signs.granted = frame;
    }
    if (signs.open && frame - signs.granted > kOpenFor) {
        signs.open = 0;
    }
    if (!signs.seen || one != signs.one) {
        signs.one = one;
        signs.settled = frame + kSettle;
    }
    if (signs.seen) {
        signs.refreshes++;
        signs.missed += frame - signs.frame - 1;
        signs.pairs += frame - signs.frame == 1;
        if (sign[0] != signs.sign[0] || sign[1] != signs.sign[1]) {
            signs.changes++;
            if (signs.open) {
                signs.open--;
            } else if (frame - signs.frame == 1 && (int32_t)(frame - signs.settled) >= 0) {
                signs.loose[one]++;
            }
        }
    }
    signs.seen = true;
    signs.frame = frame;
    signs.sign[0] = sign[0];
    signs.sign[1] = sign[1];
}

}
