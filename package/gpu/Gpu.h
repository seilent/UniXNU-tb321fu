// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/libkern.h>
#include "ArmSmmu4KMmio.h"
#include "ArmSmmu4KStreams.h"
#include "NativeAdrenoRing.h"

struct Ladder;

namespace touch {
struct Paths;
}

namespace wifi {
struct RailVote;
}

extern "C" volatile uint32_t native_gpu_dcvs[15];
extern "C" volatile uint32_t native_gpu_ladder[2];

namespace tb321fu {

static const uint32_t kHostInfo = 0x14648, kAoStatus = 0x24c14, kHostSet = 0x14650, kSptprac = 0x14340, kGxOff = 3;
static const uint32_t kOobAck = 1u << 31, kSgfsr = 0x48, kCbFsr = 0x58, kCbFar = 0x60, kFsrFault = 0xc00001fe;
static const uint32_t kRIntMask = 0x38, kRIntStatus = 0x201, kRStatus = 0x210, kRRbRptr = 0x806, kRRbWptr = 0x807;
static const uint32_t kRHwFault = 0x821, kRCpInterrupt = 0x823, kRProtectStatus = 0x824;
static const uint32_t kRCpSel = 0x8d0;
static const uint32_t kCpInputBits = 39, kCpOutputBits = 36;

struct Window {
    IOMemoryDescriptor *descriptor;
    IOMemoryMap *map;
    volatile uint8_t *base;
};

struct Buffer {
    IOBufferMemoryDescriptor *memory;
    IOMemoryMap *map;
    uint8_t *cpu;
    uint64_t physical;
};

enum { kIcache, kDummy, kLog, kHfi, kDebug, kBuffers };

enum { kSqe, kRing, kShadow, kPwrup, kScratch, kCpBuffers };

enum Halt { kHaltDelay, kHaltVoted, kHaltVotedHwcg };

struct Pin {
    const char *name;
    size_t nameBytes;
    uint32_t mode, bytes;
    const char *sha256, *absent, *notPinned;
};

struct Floor {
    uint32_t address, unit, word, status;
    bool found;
};

struct VrmRead {
    const char *name;
    unsigned first, last;
    uint32_t address, words[3];
    bool done;
};

struct Gmu {
    Window core, rscc, misc, smmu, pdc, gbif, gpu;
    Buffer buffers[kBuffers], tables, meta;
    uint8_t *cp[kCpBuffers];
    ArmSmmu4KStream cpStreams[2];
    uint32_t cb0, seq, acks, hfiError, aperture[2];
    bool oobHeld, cpStarted, scmDead;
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

extern Gmu gmu;
extern NativeAdrenoRing cpRing;

inline uint32_t mmioRead(const Window &window, uint32_t offset)
{
    uint32_t value;
    __asm__ volatile("ldr %w0, [%1]" : "=r"(value) : "r"(window.base + offset) : "memory");
    return value;
}

inline void mmioWrite(const Window &window, uint32_t offset, uint32_t value)
{
    __asm__ volatile("str %w0, [%1]" : : "r"(value), "r"(window.base + offset) : "memory");
}

inline uint64_t mmioRead64(const Window &window, uint32_t offset)
{
    const uint32_t low = mmioRead(window, offset);
    return (uint64_t)mmioRead(window, offset + 4) << 32 | low;
}

inline void barrier()
{
    __asm__ volatile("dsb sy" ::: "memory");
}

inline uint32_t gpuRead(uint32_t reg)
{
    return mmioRead(gmu.gpu, 4 * reg);
}

inline void gpuWrite(uint32_t reg, uint32_t value)
{
    mmioWrite(gmu.gpu, 4 * reg, value);
}

inline void stepLine(unsigned level, unsigned number, const char *what, const char *fields)
{
    printf("tb321fu gpu: level %u step %u %s, %s\n", level, number, what, fields);
}

inline void oobClear()
{
    if (gmu.oobHeld) {
        mmioWrite(gmu.core, kHostSet, kOobAck);
        gmu.oobHeld = false;
    }
}

inline void faultReads(uint32_t *set)
{
    set[0] = mmioRead(gmu.core, kAoStatus);
    set[1] = mmioRead(gmu.core, kHostInfo);
    set[2] = mmioRead(gmu.smmu, gmu.cb1 + kCbFsr);
    set[3] = mmioRead(gmu.smmu, gmu.cb1 + kCbFar);
    set[4] = mmioRead(gmu.smmu, kSgfsr);
}

const char *levelTen(::Ladder &state, char *fields, size_t size);
bool mapWindow(Window &window, uint64_t physical, uint64_t bytes, bool writable);
void unmapWindow(Window &window);
bool clockReady(uint32_t value, Halt halt);
bool branchWait(const Window &window, uint32_t offset, Halt halt, uint32_t &value);
uint32_t gicEnabled(uint32_t offset, uint32_t bits);
bool addonFind(const uint8_t *&addon, uint64_t &bytes, uint32_t &entries);
const char *firmwareRead(const uint8_t *addon, uint64_t bytes, uint32_t entries, const Pin &pin, uint8_t *&out);
const char *addonText(const char *name, size_t nameBytes, uint32_t mode, uint32_t limit, uint8_t *&out,
                      uint32_t &bytes);
const char *bcmFloor(const char *name, Floor &floor, uint32_t kbps = 0, uint32_t bytes = 1);
const char *vrmRead(VrmRead *rows, unsigned count, uint32_t status[2]);
const char *vrmRaise(const wifi::RailVote *votes, unsigned count, uint32_t status[2], unsigned &sent);
const char *bcmPaths(touch::Paths &paths);

}
