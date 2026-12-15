// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOCatalogue.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/OSKextLib.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSOrderedSet.h>
#include <libkern/c++/OSSerialize.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSUnserialize.h>
#include <pexpert/pexpert.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-anon-enum-enum-conversion"
#include <IOKit/hid/IOHIDDevice.h>
#pragma clang diagnostic pop
#include "GeniSpi.h"
#include "../gpu/Gpu.h"
#include "TouchProtocol.h"

using namespace tb321fu;

static_assert(sizeof(IOHIDDevice) == TB321FU_HID_DEVICE_SIZE, "IOHIDDevice as the collection has it");

extern "C" volatile int native_legacy_meta_status;
extern "C" volatile uint32_t native_legacy_swap_accepted_count;
extern "C" volatile uint32_t native_ufs_touch_stream __attribute__((weak_import));
extern "C" volatile uint32_t native_ufs_touch_stream_a3 __attribute__((weak_import));
extern "C" volatile uint32_t native_ufs_touch_iova __attribute__((weak_import));
extern "C" uint8_t *native_ufs_touch_va __attribute__((weak_import));
extern "C" volatile uint64_t native_ufs_touch_pa __attribute__((weak_import));
extern "C" volatile uint32_t native_ufs_touch_bytes __attribute__((weak_import));
extern "C" const char *native_ufs_touch_error __attribute__((weak_import));
extern "C" IOReturn native_ufs_touch_faults(uint32_t words[9]) __attribute__((weak_import));
extern "C" int tb321fu_usb_console_shipped(unsigned ms);
extern "C" int native_tb321fu_tasks_bind(int cpu);

static const uint32_t kTouchFirmwareMode = 0644, kTouchFirmwareBytes = 196608;
__attribute__((used)) static const char kTouchFirmwareName[] = "firmware/novatek_ts_boe_fw.bin";
__attribute__((used)) static const char kTouchFirmwareSha256[] =
    "9397719683cf6acd6cf4c16888f516ed0209e3d6866baeff9e3151deb9caa61d";
static const Pin kTouchFirmware = {kTouchFirmwareName, sizeof(kTouchFirmwareName), kTouchFirmwareMode,
                                   kTouchFirmwareBytes, kTouchFirmwareSha256, "refused (firmware absent)",
                                   "refused (firmware not pinned)"};

static const uint64_t kGccVotePage = 0x00152000, kGccSe4Page = 0x00118000, kGccAhbPage = 0x00123000;
static const uint32_t kGccSe4Base = 0x18000, kVote = 0x008, kS4Halt = 0x3bc, kMahbHalt = 0x13c, kSahbHalt = 0x140;
static const uint32_t kS4Vote = 1u << 26, kMahbVote = 1u << 20, kSahbVote = 1u << 21;
static const uint64_t kTlmm = 0x0f100000, kSe4 = 0x00a90000, kWrapper = 0x00ac0000, kPage = 0x1000;
static const unsigned kPins[] = {48, 49, 50, 51, 161, 162}, kPinCount = 6, kSpiPins = 4, kReset = 4, kIrq = 5;
static const uint32_t kCtl = 0x0, kIo = 0x4, kIntrCfg = 0x8, kIntrStatus = 0xc;
static const uint32_t kPull = 3u, kFunction = 0xfu << 2, kDrive = 7u << 6, kOutputEnable = 1u << 9;
static const uint32_t kSpiFunction = 1u << 2, kSpiDrive = 2u << 6, kIoIn = 1u << 0, kIoOut = 1u << 1;
static const uint32_t kCfgPolarity = 1u << 1, kCfgRising = 1u << 2, kCfgRaw = 1u << 4, kCfgFields = 0x1f;
static const uint32_t kIsEnabler9 = 0x124, kIsEnabler12 = 0x130, kIsEnabler18 = 0x148;
static const uint32_t kGpiIrq = 1u << 25, kSe4Irq = 1u << 5, kPdcIrq = 1u << 22;
static const uint32_t kGsiEvents = 0xf, kSpiHz = 9600000, kPollMs = 4, kReportMs = 10000, kGradeMs = 1000;
static const unsigned kGpiiId = 2, kContactLines = 64, kPublishLines = 8, kBelow = 4, kFaultWords = 9;
static const int kTouchCpu = 5, kBeatCpu = 6, kBeatPending = -2;
static const uint32_t kBeatMs = 20, kBeats = 100, kBindMs = 1000, kDrainMs = 1000;
static const uint64_t kPhaseNone = UINT64_MAX;
static const uint64_t kGpiiChannels = touch::gpiChannel(kGpiiId, 0), kGpiiEvents = touch::gpiEvent(kGpiiId);
static const uint64_t kGpiiDoorbells = touch::gpiDoorbell(kGpiiId, 0);
static const uint64_t kGpiiGlob = touch::gpiWord(kGpiiId, touch::kGpiGlob);

enum { kFailBound = -1, kFailCode = -2, kFailShort = -3, kFailPart = -4, kFailPoll = -5, kFailTable = -6 };

struct Gpi {
    Window channels, events, doorbells, glob;
    uint8_t *va;
    uint64_t pa, iova;
    unsigned tx, rx;
    touch::EventRing ring;
    uint32_t divider, source, hz;
    bool first;
};

struct Counts {
    uint32_t frames, latches, rises, unlatched, good, fresh, gap, last;
    uint32_t reports, contacts, releases, faults, sums, status, idle, errors;
    uint32_t inRange, changed, lifts;
};

struct Upload {
    int halt, rc;
    unsigned detect, step, segment, mirrorPolls, statePolls;
    uint8_t id[6], mirror, state;
};

class Tb321fuTouch : public IOHIDDevice {
    OSDeclareDefaultStructors(Tb321fuTouch)

public:
    uint32_t product = 0;
    using IOHIDDevice::getReport;
    IOReturn newReportDescriptor(IOMemoryDescriptor **descriptor) const override;
    IOReturn getReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override
    {
        if (!report || type != kIOHIDReportTypeFeature || (options & 0xff) != touch::kFeatureId) {
            return kIOReturnUnsupported;
        }
        const uint8_t bytes[2] = {touch::kFeatureId, touch::kContacts};
        return report->writeBytes(0, bytes, sizeof(bytes)) == sizeof(bytes) ? kIOReturnSuccess : kIOReturnNoSpace;
    }
    OSString *newTransportString() const override
    {
        return OSString::withCString(touch::kTransport);
    }
    OSString *newManufacturerString() const override
    {
        return OSString::withCString(touch::kManufacturer);
    }
    OSString *newProductString() const override
    {
        return OSString::withCString("NT36523N");
    }
    OSNumber *newPrimaryUsagePageNumber() const override
    {
        return OSNumber::withNumber(touch::kUsagePage, 32);
    }
    OSNumber *newPrimaryUsageNumber() const override
    {
        return OSNumber::withNumber(touch::kUsage, 32);
    }
    OSNumber *newVendorIDNumber() const override
    {
        return OSNumber::withNumber(touch::kVendorId, 32);
    }
    OSNumber *newProductIDNumber() const override
    {
        return OSNumber::withNumber(product, 32);
    }
};

OSDefineMetaClassAndStructors(Tb321fuTouch, IOHIDDevice)

IOReturn Tb321fuTouch::newReportDescriptor(IOMemoryDescriptor **descriptor) const
{
    if (!descriptor) {
        return kIOReturnBadArgument;
    }
    *descriptor = IOBufferMemoryDescriptor::withBytes(touch::kDescriptor, sizeof(touch::kDescriptor), kIODirectionNone);
    return *descriptor ? kIOReturnSuccess : kIOReturnNoMemory;
}

static OSReturn touchLoad = kOSReturnError;
static uint32_t panelWidth, panelHeight;
static Window gccVote, gccSe4, gccAhb, tlmm[kPinCount], se4, wrapper;
static Gpi gpi;
static Counts counts;
static char uuid[40];
static uint64_t phase = kPhaseNone;
static int beatCpu = kBeatPending;
static uint32_t otherDriver, kernelBound;

static uint32_t uptimeMs(void);

static void phaseSet(unsigned value)
{
    __atomic_store_n(&phase, touch::phaseWord(value, uptimeMs()), __ATOMIC_RELEASE);
}

__attribute__((noreturn)) static void refuse(const char *step)
{
    printf("tb321fu touch: not started (%.48s)\n", step);
    phaseSet(5);
    thread_terminate(current_thread());
    __builtin_unreachable();
}

static uint32_t sinceUs(uint64_t start)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time() - start, &ns);
    return static_cast<uint32_t>(ns / 1000);
}

static uint32_t uptimeMs(void)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return static_cast<uint32_t>(ns / 1000000);
}

static uint32_t globWord(uint32_t offset)
{
    return static_cast<uint32_t>(touch::gpiWord(kGpiiId, offset) - kGpiiGlob);
}

static uint32_t channelWord(unsigned channel, uint32_t offset)
{
    return static_cast<uint32_t>(touch::gpiChannel(kGpiiId, channel) - kGpiiChannels) + offset;
}

static uint32_t channelPage(uint64_t address)
{
    return static_cast<uint32_t>(address - kGpiiChannels);
}

static uint32_t doorbellWord(unsigned channel)
{
    return static_cast<uint32_t>(touch::gpiDoorbell(kGpiiId, channel) - kGpiiDoorbells);
}

static uint32_t eventDoorbellWord(void)
{
    return static_cast<uint32_t>(touch::gpiEventDoorbell(kGpiiId) - kGpiiDoorbells);
}

static uint32_t chState(uint32_t context)
{
    return (context >> 20) & 0xf;
}

static uint32_t bitSet(uint32_t value)
{
    return value == UINT32_MAX ? UINT32_MAX : value != 0;
}

static void update(const Window &window, uint32_t offset, uint32_t mask, uint32_t value)
{
    mmioWrite(window, offset, (mmioRead(window, offset) & ~mask) | (value & mask));
}

static void clean(const void *start, size_t bytes)
{
    uintptr_t address = reinterpret_cast<uintptr_t>(start) & ~uintptr_t(63);
    const uintptr_t end = reinterpret_cast<uintptr_t>(start) + bytes;
    for (; address < end; address += 64) {
        __asm__ volatile("dc civac, %0" ::"r"(address) : "memory");
    }
    barrier();
}

static void invalidate(const void *start, size_t bytes)
{
    barrier();
    uintptr_t address = reinterpret_cast<uintptr_t>(start) & ~uintptr_t(63);
    const uintptr_t end = reinterpret_cast<uintptr_t>(start) + bytes;
    for (; address < end; address += 64) {
        __asm__ volatile("dc ivac, %0" ::"r"(address) : "memory");
    }
    barrier();
}

static IOReturn faultWords(uint32_t *words)
{
    for (unsigned at = 0; at < kFaultWords; at++) {
        words[at] = UINT32_MAX;
    }
    return &native_ufs_touch_faults ? native_ufs_touch_faults(words) : kIOReturnUnsupported;
}

static void faultLine(const char *at)
{
    uint32_t words[kFaultWords];
    const IOReturn rc = faultWords(words);
    printf("tb321fu touch: gpi fault at %.16s, rc %08x, gfsr %08x, b6 fsr %08x far %016llx fsynr0 %08x, a3 fsr %08x "
           "far %016llx fsynr0 %08x, glob %08x gpii %08x error %08x\n", at, rc, words[0], words[1],
           static_cast<unsigned long long>(words[3]) << 32 | words[2], words[4], words[5],
           static_cast<unsigned long long>(words[7]) << 32 | words[6], words[8],
           mmioRead(gpi.glob, globWord(touch::kGlobStatus)), mmioRead(gpi.glob, globWord(touch::kGpiiStatus)),
           mmioRead(gpi.glob, globWord(touch::kErrorLog)));
}

static bool command(uint32_t offset, uint32_t value, int channel, uint32_t wanted, uint32_t &state)
{
    mmioWrite(gpi.glob, globWord(offset), value);
    for (unsigned waited = 0; waited < 250000; waited += 10) {
        const uint32_t type = mmioRead(gpi.glob, globWord(touch::kTypeIrq));
        if (type & touch::kTypeGlob) {
            mmioWrite(gpi.glob, globWord(touch::kGlobClear), mmioRead(gpi.glob, globWord(touch::kGlobStatus)));
            return false;
        }
        if (type & ~(touch::kTypeEvCtrl | touch::kTypeChCtrl)) {
            mmioWrite(gpi.glob, globWord(touch::kGpiiClear), mmioRead(gpi.glob, globWord(touch::kGpiiStatus)));
            return false;
        }
        bool done = false;
        if (type & touch::kTypeEvCtrl) {
            mmioWrite(gpi.glob, globWord(touch::kEvClear), mmioRead(gpi.glob, globWord(touch::kEvSource)));
            if (channel < 0) {
                state = chState(mmioRead(gpi.events, 0));
                done = true;
            }
        }
        if (type & touch::kTypeChCtrl) {
            const uint32_t source = mmioRead(gpi.glob, globWord(touch::kChSource));
            mmioWrite(gpi.glob, globWord(touch::kChClear), source);
            for (unsigned flagged = 0; flagged < 2; flagged++) {
                if (!(source & (1u << flagged))) {
                    continue;
                }
                const uint32_t read = chState(mmioRead(gpi.channels, channelWord(flagged, 0)));
                if (static_cast<int>(flagged) == channel) {
                    state = read;
                    done = true;
                }
            }
        }
        if (done) {
            return state == wanted;
        }
        IODelay(10);
    }
    return false;
}

static uint32_t ringIova(uint32_t ring, unsigned index)
{
    return static_cast<uint32_t>(touch::partIova(gpi.iova, static_cast<uint32_t>(touch::treAt(ring, index))));
}

static void ringPut(uint32_t ring, unsigned &index, const touch::Tre &tre)
{
    uint8_t *at = gpi.va + ring + touch::kElement * index;
    memcpy(at, &tre, sizeof(tre));
    clean(at, sizeof(tre));
    index = touch::ringNext(index);
}

static bool walk(uint32_t tre, uint32_t length, touch::Event &found)
{
    bool done = false;
    unsigned rp = 0;
    mmioWrite(gpi.glob, globWord(touch::kIeobClear), 1);
    if (!touch::eventIndex(gpi.ring, mmioRead(gpi.events, touch::kRpLow), rp)) {
        return false;
    }
    do {
        while (gpi.ring.read != rp) {
            const uint32_t *at = reinterpret_cast<const uint32_t *>(gpi.va + touch::kEventRing +
                                                                     touch::kElement * gpi.ring.read);
            invalidate(at, touch::kElement);
            const touch::Event event = touch::eventParse(at, touch::partIova(gpi.iova, touch::kTxRing),
                                                         touch::partIova(gpi.iova, touch::kRxRing));
            bool good = false;
            if (!done && touch::eventDone(event, gpi.iova, tre, length, good)) {
                found = event;
                done = true;
            }
            touch::eventRecycle(gpi.ring);
        }
        mmioWrite(gpi.doorbells, eventDoorbellWord(), touch::eventDoorbell(gpi.ring));
        mmioWrite(gpi.glob, globWord(touch::kIeobClear), 1);
        if (!touch::eventIndex(gpi.ring, mmioRead(gpi.events, touch::kRpLow), rp)) {
            return done;
        }
    } while (rp != gpi.ring.read);
    return done;
}

static void firstEvent(uint64_t deadline, uint64_t stored, int drained)
{
    const uint32_t *at =
        reinterpret_cast<const uint32_t *>(gpi.va + touch::kEventRing + touch::kElement * gpi.ring.read);
    uint32_t words[4] = {};
    for (;;) {
        invalidate(at, touch::kElement);
        memcpy(words, at, sizeof(words));
        if (words[3] || mach_absolute_time() >= deadline) {
            break;
        }
        IODelay(10);
    }
    phaseSet(3);
    printf("tb321fu touch: event 0 %08x %08x %08x %08x, at %u ms, %u us after the store, drained %d ms\n", words[0],
           words[1], words[2], words[3], uptimeMs(), sinceUs(stored), drained);
    const uint32_t type = mmioRead(gpi.glob, globWord(touch::kTypeIrq));
    const uint32_t rp = mmioRead(gpi.events, touch::kRpLow);
    printf("tb321fu touch: type %08x rp %08x\n", type, rp);
    phaseSet(4);
}

static int send(uint32_t length, bool duplex)
{
    if (!length || !touch::inside(touch::kTxData, touch::kTxDataBytes, touch::kTxData, length) ||
        (duplex && !touch::inside(touch::kRxData, touch::kRxDataBytes, touch::kRxData, length))) {
        return kFailPart;
    }
    uint8_t *data = gpi.va + touch::kTxData;
    if (duplex) {
        clean(gpi.va + touch::kRxData, length);
        ringPut(touch::kRxRing, gpi.rx, touch::rxTre(touch::partIova(gpi.iova, touch::kRxData), length));
    }
    touch::Tre tres[3];
    const unsigned count = touch::txTres(tres, duplex, gpi.divider, gpi.source,
                                         touch::partIova(gpi.iova, touch::kTxData), length, data);
    if (length > 8) {
        clean(data, length);
    }
    const uint32_t tre = static_cast<uint32_t>(touch::treAt(touch::kTxRing, gpi.tx + count - 1));
    for (unsigned index = 0; index < count; index++) {
        ringPut(touch::kTxRing, gpi.tx, tres[index]);
    }
    if (duplex) {
        mmioWrite(gpi.doorbells, doorbellWord(1), ringIova(touch::kRxRing, gpi.rx));
    }
    const uint32_t doorbell = ringIova(touch::kTxRing, gpi.tx);
    const bool first = gpi.first;
    int drained = 0;
    gpi.first = false;
    if (first) {
        printf("tb321fu touch: doorbell a1a000 %08x, tre %08x, at %u ms\n", doorbell,
               static_cast<uint32_t>(touch::partIova(gpi.iova, tre)), uptimeMs());
        phaseSet(1);
        drained = tb321fu_usb_console_shipped(kDrainMs);
        if (drained < 0) {
            refuse("console drain");
        }
        phaseSet(2);
    }
    mmioWrite(gpi.doorbells, doorbellWord(0), doorbell);
    const uint64_t stored = mach_absolute_time();
    uint64_t deadline = 0;
    nanoseconds_to_absolutetime((2ull * length * 8 * 1000000000ull) / gpi.hz + 200000000ull, &deadline);
    deadline += stored;
    if (first) {
        firstEvent(deadline, stored, drained);
    }
    touch::Event event = {};
    bool done = false;
    while (!done && mach_absolute_time() < deadline) {
        if (mmioRead(gpi.glob, globWord(touch::kTypeIrq)) & touch::kTypeIeob) {
            done = walk(tre, length, event);
        } else {
            IODelay(1);
        }
    }
    if (!done) {
        return kFailBound;
    }
    if (event.code == touch::kCodeError) {
        return kFailCode;
    }
    if (event.length != length) {
        return kFailShort;
    }
    if (duplex) {
        invalidate(gpi.va + touch::kRxData, length);
    }
    return 0;
}

static int chipSelect(uint32_t address)
{
    touch::pageSelect(address, gpi.va + touch::kTxData);
    return send(3, false);
}

static int chipRead(uint32_t address, uint8_t *out, uint32_t length)
{
    int rc = chipSelect(address);
    if (rc) {
        return rc;
    }
    uint8_t *data = gpi.va + touch::kTxData;
    memset(data, 0, length + 2);
    data[0] = touch::readHead(address);
    rc = send(length + 2, true);
    if (!rc) {
        memcpy(out, gpi.va + touch::kRxData + 2, length);
    }
    return rc;
}

static int chipWrite(uint32_t address, const uint8_t *bytes, uint32_t length)
{
    const int rc = chipSelect(address);
    if (rc) {
        return rc;
    }
    uint8_t *data = gpi.va + touch::kTxData;
    data[0] = touch::writeHead(address);
    memcpy(data + 1, bytes, length);
    return send(length + 1, false);
}

static int chipByte(uint32_t address, uint8_t value)
{
    return chipWrite(address, &value, 1);
}

static bool transferFailure(int rc)
{
    return rc >= kFailPart && rc <= kFailBound;
}

static int chipWait(uint32_t address, uint8_t wanted, unsigned tries, unsigned delayMs, uint8_t &value,
                    unsigned &polls)
{
    for (polls = 1; polls <= tries; polls++) {
        const int rc = chipRead(address, &value, 1);
        if (rc) {
            return rc;
        }
        if (value == wanted) {
            return 0;
        }
        IOSleep(delayMs);
    }
    polls = tries;
    return kFailPoll;
}

static int bank(uint32_t destination, uint32_t length, uint32_t crc, const touch::Segment &segment)
{
    const uint8_t where[3] = {static_cast<uint8_t>(segment.destination), static_cast<uint8_t>(segment.destination >> 8),
                              static_cast<uint8_t>(segment.destination >> 16)};
    const uint8_t size[3] = {static_cast<uint8_t>(segment.length), static_cast<uint8_t>(segment.length >> 8),
                             static_cast<uint8_t>(segment.length >> 16)};
    const uint8_t sum[4] = {static_cast<uint8_t>(segment.crc), static_cast<uint8_t>(segment.crc >> 8),
                            static_cast<uint8_t>(segment.crc >> 16), static_cast<uint8_t>(segment.crc >> 24)};
    int rc = chipWrite(destination, where, sizeof(where));
    if (!rc) {
        rc = chipWrite(length, size, sizeof(size));
    }
    return rc ? rc : chipWrite(crc, sum, sizeof(sum));
}

static int loader(void)
{
    const int rc = chipByte(touch::kLoader, touch::kLoaderKey);
    IOSleep(5);
    return rc;
}

static bool uploadSteps(const uint8_t *file, const touch::Image &image, Upload &up)
{
    static const uint8_t zeros[32] = {}, dmaSet[4] = {0x35, 0x32, 0xaa, 0x00};
    static const uint8_t verify[2] = {touch::kVerify, 0x00};
    up.step = 1;
    up.halt = up.rc = chipByte(touch::kHalt, touch::kHaltKey);
    if (up.rc) {
        return false;
    }
    IOSleep(10);
    up.step = 2;
    for (up.detect = 1; up.detect <= 5; up.detect++) {
        if (up.detect > 1) {
            IOSleep(10);
        }
        up.rc = loader();
        if (!up.rc) {
            up.rc = chipWrite(touch::kChipId, zeros, 6);
        }
        if (!up.rc) {
            up.rc = chipRead(touch::kChipId, up.id, 6);
        }
        if (up.rc) {
            return false;
        }
        if (up.id[0] == touch::kPartN && up.id[3] == 0x23 && up.id[4] == 0x65 && up.id[5] == 0x03) {
            break;
        }
    }
    if (up.detect > 5) {
        up.detect = 5;
        up.rc = kFailPoll;
        return false;
    }
    up.step = 3;
    if ((up.rc = loader())) {
        return false;
    }
    up.step = 4;
    if ((up.rc = bank(touch::kCodeDestination, touch::kCodeLength, touch::kCodeCrc, image.segments[0]))) {
        return false;
    }
    up.step = 5;
    if ((up.rc = bank(touch::kDataDestination, touch::kDataLength, touch::kDataCrc, image.segments[1]))) {
        return false;
    }
    up.step = 6;
    if (image.dual && image.dma) {
        up.rc = chipWrite(image.segments[1].destination, zeros, sizeof(zeros));
        if (!up.rc) {
            up.rc = chipWrite(touch::kDmaSet, dmaSet, sizeof(dmaSet));
        }
        if (up.rc) {
            return false;
        }
    }
    up.step = 7;
    if (image.dual && (up.rc = chipByte(touch::kMirror, touch::kMirrorOn))) {
        return false;
    }
    up.step = 8;
    for (up.segment = 0; up.segment < image.count; up.segment++) {
        const touch::Segment &segment = image.segments[up.segment];
        if (!segment.length) {
            continue;
        }
        const uint32_t room = kTouchFirmwareBytes - segment.source;
        uint32_t left = segment.length + 1 < room ? segment.length + 1 : room;
        uint32_t destination = segment.destination, source = segment.source;
        while (left) {
            const uint32_t chunk = left < touch::kChunk ? left : touch::kChunk;
            if ((up.rc = chipWrite(destination, file + source, chunk))) {
                return false;
            }
            destination += chunk;
            source += chunk;
            left -= chunk;
        }
    }
    up.step = 9;
    if (image.dual && (up.rc = chipWait(touch::kMirrorBusy, 0, 200, 1, up.mirror, up.mirrorPolls))) {
        return false;
    }
    up.step = 10;
    if ((up.rc = chipWrite(touch::kEventState, zeros, 6))) {
        return false;
    }
    up.step = 11;
    if ((up.rc = chipWrite(touch::kEventCommand, verify, sizeof(verify)))) {
        return false;
    }
    up.step = 12;
    if ((up.rc = chipByte(touch::kStart, 1))) {
        return false;
    }
    IOSleep(5);
    up.step = 13;
    for (up.statePolls = 1; up.statePolls <= 11; up.statePolls++) {
        if ((up.rc = chipRead(touch::kEventState, &up.state, 1))) {
            return false;
        }
        if (touch::running(up.state)) {
            break;
        }
        IOSleep(10);
    }
    if (up.statePolls > 11) {
        up.statePolls = 11;
        up.rc = kFailPoll;
        return false;
    }
    up.step = 0;
    up.rc = 0;
    return true;
}

static IORegistryEntry *eventDriver(IORegistryEntry *parent, unsigned depth)
{
    if (!depth) {
        return nullptr;
    }
    OSIterator *children = parent->getChildIterator(gIOServicePlane);
    if (!children) {
        return nullptr;
    }
    IORegistryEntry *found = nullptr;
    while (OSObject *child = children->getNextObject()) {
        IORegistryEntry *entry = OSDynamicCast(IORegistryEntry, child);
        if (!entry) {
            continue;
        }
        if (entry->metaCast("IOHIDEventDriver")) {
            entry->retain();
            found = entry;
            break;
        }
        if ((found = eventDriver(entry, depth - 1))) {
            break;
        }
    }
    children->release();
    return found;
}

static bool digitizerPair(IORegistryEntry *driver)
{
    OSObject *pageValue = driver->copyProperty("PrimaryUsagePage");
    OSObject *usageValue = driver->copyProperty("PrimaryUsage");
    OSNumber *page = OSDynamicCast(OSNumber, pageValue);
    OSNumber *usage = OSDynamicCast(OSNumber, usageValue);
    const bool paired = page && usage && page->unsigned32BitValue() == 0x0d && usage->unsigned32BitValue() == 4;
    OSSafeReleaseNULL(usageValue);
    OSSafeReleaseNULL(pageValue);
    return paired;
}

static bool kernelKind(IORegistryEntry *entry)
{
    OSObject *server = entry->copyProperty("IOUserServerName");
    const bool kernel = !server && !strcmp(entry->getMetaClass()->getClassName(), "IOHIDEventDriver");
    OSSafeReleaseNULL(server);
    return kernel;
}

static unsigned kindsBelow(IORegistryEntry *provider)
{
    unsigned kinds = 0;
    OSIterator *children = provider ? provider->getChildIterator(gIOServicePlane) : nullptr;
    while (OSObject *child = children ? children->getNextObject() : nullptr) {
        IORegistryEntry *entry = OSDynamicCast(IORegistryEntry, child);
        kinds += entry && entry->metaCast("IOHIDEventDriver");
    }
    OSSafeReleaseNULL(children);
    return kinds;
}

static void boundLine(IORegistryEntry *driver)
{
    OSObject *score = driver->copyProperty(kIOProbeScoreKey), *bundle = driver->copyProperty(kCFBundleIdentifierKey);
    OSObject *server = driver->copyProperty("IOUserServerName"), *digitizer = driver->copyProperty("Digitizer");
    OSObject *mask = driver->copyProperty("SupportedHIDEventMask");
    OSNumber *scoreNumber = OSDynamicCast(OSNumber, score), *maskNumber = OSDynamicCast(OSNumber, mask);
    OSString *bundleName = OSDynamicCast(OSString, bundle);
    OSDictionary *properties = OSDynamicCast(OSDictionary, digitizer);
    const unsigned dispatch = properties ? properties->getObject("collectionDispatch") == kOSBooleanTrue : 2;
    printf("tb321fu touch: bound %.32s, kinds %u, score %d, bundle %.40s, dext %u, dispatch %u mask %016llx\n",
           driver->getMetaClass()->getClassName(), kindsBelow(driver->getParentEntry(gIOServicePlane)),
           scoreNumber ? static_cast<int>(scoreNumber->unsigned32BitValue()) : 0,
           bundleName ? bundleName->getCStringNoCopy() : "none", static_cast<unsigned>(server != nullptr), dispatch,
           maskNumber ? maskNumber->unsigned64BitValue() : 0ull);
    OSSafeReleaseNULL(mask);
    OSSafeReleaseNULL(digitizer);
    OSSafeReleaseNULL(server);
    OSSafeReleaseNULL(bundle);
    OSSafeReleaseNULL(score);
}

static void publishOn(IORegistryEntry *entry)
{
    entry->setProperty("Built-In", true);
    entry->setProperty("DisplayIntegrated", true);
    entry->setProperty("displayUUID", uuid);
    entry->setProperty("PrimaryUsagePage", 0x0dull, 32);
    entry->setProperty("PrimaryUsage", 4ull, 32);
}

static void below(IORegistryEntry *entry, unsigned depth, const char **names, unsigned &count)
{
    if (depth > kBelow || count >= kBelow) {
        return;
    }
    OSIterator *children = entry->getChildIterator(gIOServicePlane);
    if (!children) {
        return;
    }
    while (count < kBelow) {
        IORegistryEntry *child = OSDynamicCast(IORegistryEntry, children->getNextObject());
        if (!child) {
            break;
        }
        names[count++] = child->getMetaClass()->getClassName();
        below(child, depth + 1, names, count);
    }
    children->release();
}

static void publishMain(void *context, wait_result_t)
{
    IOService *device = static_cast<IOService *>(context);
    IORegistryEntry *published = nullptr;
    unsigned publishes = 0;
    bool bound = false, other = false;
    uint32_t stopAt = 180000;
    const uint64_t start = mach_absolute_time();
    for (uint32_t ms = 0; ms < stopAt; ms = sinceUs(start) / 1000) {
        IORegistryEntry *driver = eventDriver(device, 4);
        if (driver) {
            const bool kernel = kernelKind(driver);
            if (kernel && !other && (driver != published || !digitizerPair(driver))) {
                publishOn(driver);
                if (IORegistryEntry *provider = driver->getParentEntry(gIOServicePlane)) {
                    publishOn(provider);
                }
                if (++publishes <= kPublishLines) {
                    printf("tb321fu touch: published %u at %u ms on %.32s\n", publishes, ms,
                           driver->getMetaClass()->getClassName());
                }
                if (driver != published) {
                    driver->retain();
                    OSSafeReleaseNULL(published);
                    published = driver;
                }
            }
            IOService *service = OSDynamicCast(IOService, driver);
            const bool registered = service && (service->getState() & kIOServiceRegisteredState);
            if (registered && !bound) {
                bound = true;
                boundLine(driver);
            }
            if (registered && kernel) {
                __atomic_store_n(&kernelBound, 1u, __ATOMIC_RELEASE);
            } else if (registered && !other) {
                other = true;
                __atomic_store_n(&otherDriver, 1u, __ATOMIC_RELEASE);
            }
            if (stopAt == 180000 && registered && ms + 10000 < stopAt) {
                stopAt = ms + 10000;
            }
            driver->release();
        }
        IOSleep(2);
    }
    if (!bound) {
        if (IORegistryEntry *driver = eventDriver(device, 4)) {
            boundLine(driver);
            if (!kernelKind(driver)) {
                __atomic_store_n(&otherDriver, 1u, __ATOMIC_RELEASE);
            }
            driver->release();
        }
    }
    const char *names[kBelow] = {"none", "none", "none", "none"};
    unsigned count = 0;
    below(device, 1, names, count);
    printf("tb321fu touch: below the device, %.32s %.32s %.32s %.32s\n", names[0], names[1], names[2], names[3]);
    OSSafeReleaseNULL(published);
    device->release();
    thread_terminate(current_thread());
}

static bool textSet(OSDictionary *dict, const char *key, const char *value)
{
    OSString *text = OSString::withCString(value);
    const bool set = text && dict->setObject(key, text);
    OSSafeReleaseNULL(text);
    return set;
}

static bool numberSet(OSDictionary *dict, const char *key, uint32_t value)
{
    OSNumber *number = OSNumber::withNumber(value, 32);
    const bool set = number && dict->setObject(key, number);
    OSSafeReleaseNULL(number);
    return set;
}

static OSDictionary *personalityNew(uint32_t product)
{
    OSDictionary *dict = OSDictionary::withCapacity(12);
    const bool built = dict && textSet(dict, kIOClassKey, "IOHIDEventDriver") &&
                       textSet(dict, kIOProviderClassKey, "IOHIDInterface") &&
                       textSet(dict, kCFBundleIdentifierKey, "com.apple.iokit.IOHIDFamily") &&
                       numberSet(dict, "VendorID", touch::kVendorId) && numberSet(dict, "ProductID", product) &&
                       textSet(dict, "Transport", touch::kTransport) &&
                       numberSet(dict, "DeviceUsagePage", touch::kUsagePage) &&
                       numberSet(dict, "DeviceUsage", touch::kUsage) && textSet(dict, "displayUUID", uuid) &&
                       dict->setObject("Built-In", kOSBooleanTrue) &&
                       dict->setObject("DisplayIntegrated", kOSBooleanTrue) &&
                       numberSet(dict, kIOProbeScoreKey, static_cast<uint32_t>(touch::kProbeScore));
    if (!built) {
        OSSafeReleaseNULL(dict);
    }
    return dict;
}

static touch::Held heldOf(OSDictionary *dict, const char *key)
{
    OSObject *value = dict->getObject(key);
    OSNumber *number = OSDynamicCast(OSNumber, value);
    OSString *text = OSDynamicCast(OSString, value);
    return {value != nullptr, number != nullptr, number ? number->unsigned32BitValue() : 0,
            text ? text->getCStringNoCopy() : nullptr};
}

static bool fits(OSDictionary *entry, uint32_t product)
{
    static const char *const lacked[] = {"LocationID", "ModelNumber", "VersionNumber", "SerialNumber",
                                         "PhysicalDeviceUniqueID", "BootProtocol", "HIDDefaultBehavior",
                                         "HIDCompatibilityInterface"};
    touch::Fit fit = {heldOf(entry, "DeviceUsagePage"), heldOf(entry, "DeviceUsage"), heldOf(entry, "PrimaryUsagePage"),
                      heldOf(entry, "PrimaryUsage"), heldOf(entry, "Transport"), heldOf(entry, "VendorID"),
                      heldOf(entry, "ProductID"), heldOf(entry, "ProductIDMask"), heldOf(entry, "Manufacturer"),
                      true, false, false, false, false};
    OSArray *pairs = OSDynamicCast(OSArray, entry->getObject("DeviceUsagePairs"));
    for (unsigned at = 0; pairs && at < pairs->getCount(); at++) {
        if (OSDictionary *pair = OSDynamicCast(OSDictionary, pairs->getObject(at))) {
            fit.pairsFit = touch::usageFits(heldOf(pair, "DeviceUsagePage"), heldOf(pair, "DeviceUsage"));
            if (fit.pairsFit) {
                break;
            }
        }
    }
    OSArray *products = OSDynamicCast(OSArray, entry->getObject("ProductIDArray"));
    fit.array = products != nullptr;
    for (unsigned at = 0; products && at < products->getCount(); at++) {
        if (OSNumber *number = OSDynamicCast(OSNumber, products->getObject(at))) {
            const uint32_t value = number->unsigned32BitValue();
            fit.arrayHas = fit.arrayHas || value == product;
            fit.arrayMasked = fit.arrayMasked ||
                              (fit.mask.number && (value & fit.mask.value) == (product & fit.mask.value));
        }
    }
    for (const char *key : lacked) {
        fit.lacked = fit.lacked || entry->getObject(key);
    }
    return touch::personalityFits(fit, product);
}

static int32_t scoreOf(OSDictionary *entry)
{
    OSNumber *score = OSDynamicCast(OSNumber, entry->getObject(kIOProbeScoreKey));
    return score ? static_cast<int32_t>(score->unsigned32BitValue()) : 0;
}

static bool personalityAdd(uint32_t product)
{
    OSDictionary *personality = personalityNew(product);
    const OSObject *objects[1] = {personality};
    OSArray *array = personality ? OSArray::withObjects(objects, 1, 1) : nullptr;
    const bool added = array && gIOCatalogue->addDrivers(array, false);
    OSSafeReleaseNULL(array);
    OSDictionary *table = OSDictionary::withCapacity(1);
    OSOrderedSet *set = nullptr;
    SInt32 generation = 0;
    if (table && textSet(table, kIOProviderClassKey, "IOHIDInterface")) {
        set = gIOCatalogue->findDrivers(table, &generation);
    }
    OSSafeReleaseNULL(table);
    const unsigned interfaces = set ? set->getCount() : 0;
    unsigned found = 0, dexts = 0, fit = 0;
    int32_t top = 0;
    OSDictionary *best = nullptr;
    for (unsigned at = 0; at < interfaces; at++) {
        OSDictionary *entry = OSDynamicCast(OSDictionary, set->getObject(at));
        found += entry && entry == personality;
        if (!entry || !entry->getObject("IOUserServerName")) {
            continue;
        }
        dexts++;
        if (!fits(entry, product)) {
            continue;
        }
        const int32_t score = scoreOf(entry);
        if (!fit++ || score > top) {
            top = score;
            best = entry;
        }
    }
    OSString *category = best ? OSDynamicCast(OSString, best->getObject(kIOMatchCategoryKey)) : nullptr;
    OSString *userClass = best ? OSDynamicCast(OSString, best->getObject(kIOUserClassKey)) : nullptr;
    printf("tb321fu touch: personality, added %u found %u, score %d product %04x, interface %u dext %u fit %u, top %d "
           "%.24s %.32s\n", static_cast<unsigned>(added), found, touch::kProbeScore, product, interfaces, dexts, fit,
           top, !category || category->isEqualTo(kIODefaultMatchCategoryKey) ? "default" : category->getCStringNoCopy(),
           userClass ? userClass->getCStringNoCopy() : "none");
    OSSafeReleaseNULL(set);
    OSSafeReleaseNULL(personality);
    return added && found == 1;
}

static Tb321fuTouch *hidStart(uint32_t product, IOBufferMemoryDescriptor *&report)
{
    OSDictionary *matching = IOService::serviceMatching("IOHIDResource");
    IOService *resource = matching ? IOService::waitForMatchingService(matching, 5000000000ULL) : nullptr;
    OSSafeReleaseNULL(matching);
    OSDictionary *display = IOService::serviceMatching("NativeLegacyDisplay");
    IOService *framebuffer = display ? IOService::copyMatchingService(display) : nullptr;
    OSSafeReleaseNULL(display);
    OSObject *text = framebuffer ? framebuffer->copyProperty("IOMFBUUID") : nullptr;
    OSString *string = OSDynamicCast(OSString, text);
    strlcpy(uuid, string ? string->getCStringNoCopy() : "", sizeof(uuid));
    OSSafeReleaseNULL(text);
    OSSafeReleaseNULL(framebuffer);
    OSObject *object = resource ? OSMetaClass::allocClassWithName("Tb321fuTouch") : nullptr;
    Tb321fuTouch *device = OSDynamicCast(Tb321fuTouch, object);
    report = IOBufferMemoryDescriptor::withCapacity(touch::kReportBytes, kIODirectionNone);
    bool attached = false, started = false, registered = false;
    if (device && report && device->init()) {
        device->product = product;
        device->setProperty("Built-In", true);
        device->setProperty("DisplayIntegrated", true);
        device->setProperty("displayUUID", uuid);
        device->setProperty("kUSBContainerID", uuid);
        if (!personalityAdd(product)) {
            OSSafeReleaseNULL(resource);
            OSSafeReleaseNULL(object);
            OSSafeReleaseNULL(report);
            refuse("hid personality");
        }
        attached = device->attach(resource);
    }
    if (attached) {
        started = device->start(resource);
    }
    if (started) {
        device->registerService();
        for (unsigned waited = 0; waited < 5000 && !registered; waited += 10) {
            registered = device->getState() & kIOServiceRegisteredState;
            if (!registered) {
                IOSleep(10);
            }
        }
    }
    const char *verdict = !resource ? "refused (hid resource)" : registered ? "ok" : "refused (hid device)";
    printf("tb321fu touch: hid %.32s, uuid %.8s length %u, resource %u attach %u start %u registered %u\n", verdict,
           uuid, static_cast<unsigned>(strlen(uuid)), static_cast<unsigned>(resource != nullptr),
           static_cast<unsigned>(attached), static_cast<unsigned>(started), static_cast<unsigned>(registered));
    if (registered) {
        OSSafeReleaseNULL(resource);
        report->setLength(touch::kReportBytes);
        return device;
    }
    if (attached && !started) {
        device->detach(resource);
    }
    const char *step = resource ? "hid device" : "hid resource";
    OSSafeReleaseNULL(resource);
    OSSafeReleaseNULL(object);
    OSSafeReleaseNULL(report);
    refuse(step);
}

static void contactLine(unsigned &lines, unsigned id, const char *what, uint16_t x, uint16_t y)
{
    if (lines < kContactLines) {
        lines++;
        printf("tb321fu touch: contact %u %.4s at %u %u, frame %u, %u ms\n", id, what, x, y, counts.frames,
               uptimeMs());
    }
}

static void frameUse(const uint8_t *frame, touch::Slots &slots, Tb321fuTouch *device,
                     IOBufferMemoryDescriptor *report, uint8_t *sent, unsigned &lines)
{
    const touch::Frame parsed = touch::frameParse(frame);
    switch (parsed.kind) {
    case touch::kFrameFault:
        counts.faults++;
        return;
    case touch::kFrameIdle:
        counts.idle++;
        return;
    case touch::kFrameSum:
        counts.sums++;
        return;
    case touch::kFrameStatus:
        counts.status++;
        return;
    default:
        break;
    }
    touch::Reports reports;
    const touch::Change change = touch::reportPack(slots, parsed, reports);
    counts.contacts += change.downs;
    counts.releases += change.ups;
    for (unsigned id = 1; id <= touch::kContacts; id++) {
        if (change.downIds & (1u << id)) {
            contactLine(lines, id, "down", slots.x[id], slots.y[id]);
        }
        if (change.upIds & (1u << id)) {
            contactLine(lines, id, "up", slots.x[id], slots.y[id]);
        }
    }
    if (!device || !__atomic_load_n(&kernelBound, __ATOMIC_ACQUIRE)) {
        return;
    }
    for (unsigned at = reports.first; at < reports.first + reports.count; at++) {
        memcpy(report->getBytesNoCopy(), reports.bytes[at], touch::kReportBytes);
        if (device->handleReport(report, kIOHIDReportTypeInput, 0) != kIOReturnSuccess) {
            continue;
        }
        const touch::Sent counted = touch::reportCount(reports.bytes[at], sent);
        counts.reports++;
        counts.inRange += counted.inRange;
        counts.changed += counted.changed;
        counts.lifts += counted.lifts;
        memcpy(sent, reports.bytes[at], touch::kReportBytes);
    }
}

static void eventsLine(IOService *device)
{
    IORegistryEntry *driver = eventDriver(device, 4), *client = nullptr;
    const bool found = driver != nullptr;
    const char *on = found ? driver->getMetaClass()->getClassName() : "none";
    unsigned clients = 0;
    OSIterator *children = found ? driver->getChildIterator(gIOServicePlane) : nullptr;
    while (OSObject *child = children ? children->getNextObject() : nullptr) {
        IORegistryEntry *entry = OSDynamicCast(IORegistryEntry, child);
        if (entry && entry->metaCast("IOHIDEventServiceUserClient") && !clients++) {
            entry->retain();
            client = entry;
        }
    }
    OSSafeReleaseNULL(children);
    OSObject *debug = client ? client->copyProperty("DebugState") : nullptr;
    OSSerialize *text = debug ? OSSerialize::withCapacity(4096) : nullptr;
    const bool serialized = text && debug->serialize(text);
    OSObject *parsed = serialized ? OSUnserializeXML(text->text()) : nullptr;
    OSDictionary *values = OSDynamicCast(OSDictionary, parsed);
    OSNumber *count = values ? OSDynamicCast(OSNumber, values->getObject("EnqueueEventCount")) : nullptr;
    OSNumber *type = values ? OSDynamicCast(OSNumber, values->getObject("LastEventType")) : nullptr;
    OSNumber *dropped = values ? OSDynamicCast(OSNumber, values->getObject("DroppedEventCount")) : nullptr;
    const unsigned state = !found        ? touch::kEventsNoDriver
                           : !client     ? touch::kEventsNoClient
                           : !debug      ? touch::kEventsNoState
                           : !serialized ? touch::kEventsNoSerialize
                           : !values     ? touch::kEventsNoParse
                                         : touch::kEventsRead;
    printf("tb321fu touch: events on %.32s, clients %u state %u, count %llu type %u dropped %u, in range %u changed %u "
           "lifts %u\n", on, clients, state, count ? count->unsigned64BitValue() : 0ull,
           type ? type->unsigned32BitValue() : 0u, dropped ? dropped->unsigned32BitValue() : 0u, counts.inRange,
           counts.changed, counts.lifts);
    OSSafeReleaseNULL(driver);
    OSSafeReleaseNULL(parsed);
    OSSafeReleaseNULL(text);
    OSSafeReleaseNULL(debug);
    OSSafeReleaseNULL(client);
}

static void touchLoop(uint32_t started, uint32_t product)
{
    touch::Slots slots = {};
    uint8_t frame[touch::kFrameBytes], last[touch::kFrameBytes] = {}, sent[touch::kReportBytes] = {};
    Tb321fuTouch *device = nullptr;
    IOBufferMemoryDescriptor *report = nullptr;
    unsigned lines = 0;
    bool stopped = false, faulted = false, readOnce = false;
    uint32_t io = mmioRead(tlmm[kIrq], kIo), now = uptimeMs(), lastLine = now, lastRead = now, lastLatch = 0;
    bool latchedSince = false;
    for (;;) {
        IOSleep(kPollMs);
        if (__atomic_load_n(&otherDriver, __ATOMIC_ACQUIRE)) {
            refuse("hid driver");
        }
        now = uptimeMs();
        const uint32_t status = mmioRead(tlmm[kIrq], kIntrStatus), level = mmioRead(tlmm[kIrq], kIo);
        if ((level & kIoIn) && !(io & kIoIn)) {
            counts.rises++;
        }
        io = level;
        bool grade = false;
        if (status & 1) {
            mmioWrite(tlmm[kIrq], kIntrStatus, 0);
            counts.latches++;
            latchedSince = true;
        } else if (!latchedSince && now - lastRead >= kGradeMs) {
            grade = true;
        }
        if (!stopped && ((status & 1) || grade)) {
            const int rc = chipRead(touch::kEventBase, frame, sizeof(frame));
            lastRead = now;
            if (rc) {
                counts.errors++;
                stopped = true;
                if (!faulted) {
                    faulted = true;
                    faultLine("frames");
                }
            } else if (grade) {
                counts.unlatched++;
                if (touch::frameSum(frame)) {
                    counts.good++;
                    if (!readOnce || memcmp(frame, last, sizeof(frame))) {
                        counts.fresh++;
                    }
                }
            } else {
                if (counts.frames && now - lastLatch > counts.gap) {
                    counts.gap = now - lastLatch;
                }
                counts.frames++;
                lastLatch = now;
                counts.last = now;
                latchedSince = false;
                frameUse(frame, slots, device, report, sent, lines);
            }
            if (!rc) {
                memcpy(last, frame, sizeof(frame));
                readOnce = true;
            }
        }
        if (!device && native_legacy_swap_accepted_count) {
            device = hidStart(product, report);
            device->retain();
            thread_t thread = nullptr;
            if (kernel_thread_start(publishMain, device, &thread) == KERN_SUCCESS) {
                thread_deallocate(thread);
            } else {
                device->release();
            }
        } else if (!device && now - started >= 300000) {
            refuse("no swap");
        }
        if (now - lastLine >= kReportMs) {
            lastLine = now;
            printf("tb321fu touch: frames %u latches %u rises %u unlatched %u good %u fresh %u, gap %u ms, last %u "
                   "ms\n", counts.frames, counts.latches, counts.rises, counts.unlatched, counts.good, counts.fresh,
                   counts.gap, counts.last);
            printf("tb321fu touch: reports %u contacts %u releases %u, faults %u sum %u status %u idle %u, spi errors "
                   "%u\n", counts.reports, counts.contacts, counts.releases, counts.faults, counts.sums, counts.status,
                   counts.idle, counts.errors);
            if (device) {
                eventsLine(device);
            }
            counts.gap = 0;
        }
    }
}

static void gpiLine(const uint32_t *before, uint32_t type, uint32_t channel, uint32_t event, const uint32_t *allocated,
                    bool readback, const uint32_t *started, uint64_t start, const char *verdict)
{
    printf("tb321fu touch: gpi, before %u %u %u type %08x src %08x %08x, allocated %u %u %u, readback %u, started %u "
           "%u, %u us, %.32s\n", before[0], before[1], before[2], type, channel, event, allocated[0], allocated[1],
           allocated[2], static_cast<unsigned>(readback), started[0], started[1], sinceUs(start), verdict);
}

static bool contextBack(const Window &window, uint32_t base, uint32_t length, uint64_t ring)
{
    const uint32_t words[3] = {mmioRead(window, base + touch::kContext1), mmioRead(window, base + touch::kContext2),
                               mmioRead(window, base + touch::kContext3)};
    return touch::contextGood(words, length, ring);
}

static void gpiiUp(void)
{
    const uint64_t start = mach_absolute_time();
    uint32_t before[3] = {chState(mmioRead(gpi.events, 0)), chState(mmioRead(gpi.channels, channelWord(0, 0))),
                          chState(mmioRead(gpi.channels, channelWord(1, 0)))};
    const uint32_t type = mmioRead(gpi.glob, globWord(touch::kTypeIrq));
    const uint32_t channelSource = mmioRead(gpi.glob, globWord(touch::kChSource));
    const uint32_t eventSource = mmioRead(gpi.glob, globWord(touch::kEvSource));
    uint32_t allocated[3] = {}, started[2] = {};
    bool readback = false;
    if (before[0] || before[1] || before[2]) {
        gpiLine(before, type, channelSource, eventSource, allocated, readback, started, start, "refused (gpii busy)");
        refuse("gpii busy");
    }
    const touch::Clears stale = touch::staleClears(type, channelSource, eventSource);
    for (unsigned at = 0; at < stale.count; at++) {
        mmioWrite(gpi.glob, globWord(stale.writes[at].offset), stale.writes[at].value);
    }
    update(gpi.glob, globWord(touch::kTypeIrqMask), 0x7f, 0x4f);
    update(gpi.glob, globWord(touch::kIeobMask), 1, 1);
    update(gpi.glob, globWord(touch::kChMask), 3, 3);
    update(gpi.glob, globWord(touch::kEvMask), 1, 1);
    update(gpi.glob, globWord(touch::kGlobEnable), 0xf, 0xf);
    update(gpi.glob, globWord(touch::kGpiiEnable), 0xf, 0xf);
    update(gpi.glob, globWord(touch::kMsiLow), UINT32_MAX, 0);
    update(gpi.glob, globWord(touch::kMsiHigh), UINT32_MAX, 0);
    update(gpi.glob, globWord(touch::kScratch0), UINT32_MAX, 0);
    update(gpi.glob, globWord(touch::kScratch1), UINT32_MAX, 0);
    update(gpi.glob, globWord(touch::kIntset), 1, 1);
    update(gpi.glob, globWord(touch::kErrorLog), UINT32_MAX, 0);
    const char *step = nullptr;
    const uint64_t eventRing = touch::partIova(gpi.iova, touch::kEventRing);
    if (!command(touch::kEvCmd, touch::kEvAllocate, -1, 1, allocated[0])) {
        step = "gpi ev alloc";
    } else {
        mmioWrite(gpi.events, 0, touch::kEvContext);
        mmioWrite(gpi.events, touch::kContext1, touch::kEventRingBytes);
        mmioWrite(gpi.events, touch::kContext2, static_cast<uint32_t>(eventRing));
        mmioWrite(gpi.events, touch::kContext3, static_cast<uint32_t>(eventRing >> 32));
        mmioWrite(gpi.doorbells, eventDoorbellWord() + 4, static_cast<uint32_t>(eventRing >> 32));
        mmioWrite(gpi.events, touch::kIntMod, 0);
        mmioWrite(gpi.events, touch::kMsiRingLow, 0);
        mmioWrite(gpi.events, touch::kMsiRingHigh, 0);
        mmioWrite(gpi.events, touch::kIntMod, 0);
        mmioWrite(gpi.events, touch::kRpUpdateLow, 0);
        mmioWrite(gpi.events, touch::kRpUpdateHigh, 0);
        barrier();
        readback = contextBack(gpi.events, 0, touch::kEventRingBytes, eventRing);
        if (!readback) {
            step = "gpi ev alloc";
        } else {
            gpi.ring = {eventRing, 0, touch::kEvents - 1};
            mmioWrite(gpi.doorbells, eventDoorbellWord(), touch::eventDoorbell(gpi.ring));
        }
    }
    static const uint32_t allocate[2] = {touch::kTxAllocate, touch::kRxAllocate};
    static const uint32_t contexts[2] = {touch::kTxContext, touch::kRxContext};
    static const uint32_t scratches[2] = {touch::kTxScratch, touch::kRxScratch};
    static const uint32_t starts[2] = {touch::kTxStart, touch::kRxStart};
    for (unsigned channel = 0; !step && channel < 2; channel++) {
        const uint64_t ring = touch::partIova(gpi.iova, channel ? touch::kRxRing : touch::kTxRing);
        if (!command(touch::kChCmd, allocate[channel], static_cast<int>(channel), 1, allocated[1 + channel])) {
            step = "gpi ch alloc";
            break;
        }
        const uint32_t base = channelWord(channel, 0);
        mmioWrite(gpi.channels, base, contexts[channel]);
        mmioWrite(gpi.channels, base + touch::kContext1, touch::kRingBytes);
        mmioWrite(gpi.channels, base + touch::kContext2, static_cast<uint32_t>(ring));
        mmioWrite(gpi.channels, base + touch::kContext3, static_cast<uint32_t>(ring >> 32));
        mmioWrite(gpi.doorbells, doorbellWord(channel) + 4, static_cast<uint32_t>(ring >> 32));
        mmioWrite(gpi.channels, channelPage(touch::gpiScratch(kGpiiId, channel, 0)), scratches[channel]);
        mmioWrite(gpi.channels, channelPage(touch::gpiScratch(kGpiiId, channel, 1)), 0);
        mmioWrite(gpi.channels, channelPage(touch::gpiScratch(kGpiiId, channel, 2)), 0);
        mmioWrite(gpi.channels, channelPage(touch::gpiScratch(kGpiiId, channel, 3)), 0);
        mmioWrite(gpi.channels, channelPage(touch::gpiQos(kGpiiId, channel)), 1);
        barrier();
        if (!contextBack(gpi.channels, base, touch::kRingBytes, ring)) {
            readback = false;
            step = "gpi ch alloc";
        }
    }
    for (unsigned channel = 0; !step && channel < 2; channel++) {
        if (!command(touch::kChCmd, starts[channel], static_cast<int>(channel), 2, started[channel])) {
            step = "gpi ch start";
        }
    }
    gpiLine(before, type, channelSource, eventSource, allocated, readback, started, start, step ? step : "ok");
    if (step) {
        faultLine(step);
        refuse(step);
    }
    gpi.tx = gpi.rx = 0;
}

static bool mapAll(void)
{
    bool mapped = mapWindow(gccVote, kGccVotePage, kPage, true) && mapWindow(gccSe4, kGccSe4Page, kPage, false) &&
                  mapWindow(gccAhb, kGccAhbPage, kPage, false) && mapWindow(se4, kSe4, kPage, true) &&
                  mapWindow(wrapper, kWrapper, kPage, false) && mapWindow(gpi.channels, kGpiiChannels, kPage, true) &&
                  mapWindow(gpi.events, kGpiiEvents, kPage, true) &&
                  mapWindow(gpi.doorbells, kGpiiDoorbells, kPage, true) && mapWindow(gpi.glob, kGpiiGlob, kPage, true);
    for (unsigned pin = 0; mapped && pin < kPinCount; pin++) {
        mapped = mapWindow(tlmm[pin], kTlmm + kPage * kPins[pin], kPage, true);
    }
    return mapped;
}

static void beatMain(void *, wait_result_t)
{
    const int cpu = native_tb321fu_tasks_bind(kBeatCpu);
    __atomic_store_n(&beatCpu, cpu, __ATOMIC_RELEASE);
    if (cpu == kBeatCpu) {
        uint64_t word = kPhaseNone;
        while ((word = __atomic_load_n(&phase, __ATOMIC_ACQUIRE)) == kPhaseNone) {
            IOSleep(1);
        }
        for (uint32_t count = 1; count <= kBeats; count++) {
            if (count > 1) {
                IOSleep(kBeatMs);
                word = __atomic_load_n(&phase, __ATOMIC_ACQUIRE);
            }
            const uint32_t now = uptimeMs();
            printf("tb321fu touch: beat %u at %u ms, phase %u for %u ms\n", count, now, touch::phaseOf(word),
                   now - touch::phaseMs(word));
            if (touch::phaseOf(word) == 5) {
                break;
            }
        }
    }
    thread_terminate(current_thread());
}

static void touchMain(void *, wait_result_t)
{
    const uint32_t started = uptimeMs();
    const bool loaded = touchLoad == kOSReturnSuccess || touchLoad == kOSKextReturnStartStopError;
    printf("tb321fu touch: start, IOHIDFamily load %#x %.8s, metaclass %d, panel %u by %u mm\n", touchLoad,
           loaded ? "ok" : "refused", native_legacy_meta_status, panelWidth, panelHeight);
    if (!loaded) {
        refuse("hid family");
    }
    uint32_t waited = 0;
    while (!__atomic_load_n(&native_gpu_ladder[1], __ATOMIC_ACQUIRE) && waited < 120000) {
        IOSleep(100);
        waited += 100;
    }
    const uint32_t done = __atomic_load_n(&native_gpu_ladder[1], __ATOMIC_ACQUIRE), ladderLevel = native_gpu_ladder[0];
    printf("tb321fu touch: gpu ladder level %u done %u, waited %u ms\n", ladderLevel, done, waited);
    if (!done || ladderLevel < 3) {
        refuse("gpu ladder");
    }

    const uint32_t stream = &native_ufs_touch_stream ? native_ufs_touch_stream : 0;
    const uint32_t dataStream = &native_ufs_touch_stream_a3 ? native_ufs_touch_stream_a3 : 0;
    gpi.iova = &native_ufs_touch_iova ? native_ufs_touch_iova : 0;
    gpi.pa = &native_ufs_touch_pa ? native_ufs_touch_pa : 0;
    gpi.va = &native_ufs_touch_va ? native_ufs_touch_va : nullptr;
    const uint32_t bytes = &native_ufs_touch_bytes ? native_ufs_touch_bytes : 0;
    const char *error = &native_ufs_touch_error ? native_ufs_touch_error : nullptr;
    const bool streamed = (stream & 0x80000000u) && (dataStream & 0x80000000u) && gpi.iova == touch::kIovaBase &&
                          gpi.va && gpi.pa && !(gpi.pa & (kPage - 1)) && bytes == touch::kBufferBytes;
    printf("tb321fu touch: gpi stream %08x %08x, buffer %llx bytes %u, iova %08x, %.32s\n", stream, dataStream,
           static_cast<unsigned long long>(gpi.pa), bytes, static_cast<uint32_t>(gpi.iova),
           streamed ? "ok" : error ? error : "absent");
    if (!streamed) {
        refuse("gpi stream");
    }
    uint32_t faults[kFaultWords];
    const IOReturn faultRc = faultWords(faults);
    printf("tb321fu touch: faults, rc %08x, gfsr %08x, b6 fsr %08x, a3 fsr %08x\n", faultRc, faults[0], faults[1],
           faults[5]);
    if (!mapAll()) {
        refuse("window map");
    }

    const uint32_t vote = mmioRead(gccVote, kVote), s4 = mmioRead(gccSe4, kS4Halt);
    const touch::Dfs dfs = touch::dfsRead([](uint32_t offset) { return mmioRead(gccSe4, offset - kGccSe4Base); });
    const uint32_t mahb = mmioRead(gccAhb, kMahbHalt), sahb = mmioRead(gccAhb, kSahbHalt);
    printf("tb321fu touch: clocks, vote %08x, s4 %08x m-ahb %08x s-ahb %08x, dfs %08x\n", vote, s4, mahb, sahb,
           dfs.command);
    if (!dfs.enabled) {
        refuse("dfs off");
    }
    printf("tb321fu touch: dfs words %08x %08x %08x %08x %08x %08x %08x %08x, mn %02x\n", dfs.perf[0], dfs.perf[1],
           dfs.perf[2], dfs.perf[3], dfs.perf[4], dfs.perf[5], dfs.perf[6], dfs.perf[7], dfs.mn);
    uint64_t levels[touch::kLevels], table[touch::kTableMax] = {};
    uint32_t khz[touch::kLevels];
    for (unsigned level = 0; level < touch::kLevels; level++) {
        levels[level] = touch::dfsRate(dfs.perf[level], dfs.m[level], dfs.n[level]);
        khz[level] = static_cast<uint32_t>(levels[level] / 1000);
    }
    const unsigned tableCount = touch::clockTable(levels, table);
    printf("tb321fu touch: dfs khz %u %u %u %u %u %u %u %u, table %u\n", khz[0], khz[1], khz[2], khz[3], khz[4], khz[5],
           khz[6], khz[7], tableCount);
    uint32_t ctl[kPinCount];
    for (unsigned pin = 0; pin < kPinCount; pin++) {
        ctl[pin] = mmioRead(tlmm[pin], kCtl);
    }
    const uint32_t resetIo = mmioRead(tlmm[kReset], kIo), irqIo = mmioRead(tlmm[kIrq], kIo);
    const uint32_t irqCfg = mmioRead(tlmm[kIrq], kIntrCfg), irqStatus = mmioRead(tlmm[kIrq], kIntrStatus);
    printf("tb321fu touch: pins, 48 %08x 49 %08x 50 %08x 51 %08x, 161 %08x %08x, 162 %08x %08x %08x %08x\n", ctl[0],
           ctl[1], ctl[2], ctl[3], ctl[kReset], resetIo, ctl[kIrq], irqIo, irqCfg, irqStatus);
    if ((ctl[kReset] & kOutputEnable) && !(resetIo & kIoOut)) {
        refuse("reset held");
    }
    const uint32_t se4Irq = bitSet(gicEnabled(kIsEnabler12, kSe4Irq));
    const uint32_t gpiIrq = bitSet(gicEnabled(kIsEnabler9, kGpiIrq));
    const uint32_t pdcIrq = bitSet(gicEnabled(kIsEnabler18, kPdcIrq));
    const uint32_t globalIrq = bitSet(gicEnabled(touch::spiEnabler(touch::kSmmuGlobalSpi),
                                                 touch::spiBit(touch::kSmmuGlobalSpi)));
    const uint32_t streams[2] = {stream, dataStream};
    uint32_t bankIrq[2] = {UINT32_MAX, UINT32_MAX};
    bool tabled = true;
    bool unmapped = se4Irq == UINT32_MAX || gpiIrq == UINT32_MAX || pdcIrq == UINT32_MAX || globalIrq == UINT32_MAX;
    for (unsigned at = 0; at < 2; at++) {
        uint32_t spi = 0;
        if (touch::bankSpi((streams[at] >> 16) & 0x7fff, spi)) {
            bankIrq[at] = bitSet(gicEnabled(touch::spiEnabler(spi), touch::spiBit(spi)));
            unmapped = unmapped || bankIrq[at] == UINT32_MAX;
        } else {
            tabled = false;
        }
    }
    printf("tb321fu touch: irqs, se4 %u gpi %u pdc %u global %u, banks %u %u\n", se4Irq, gpiIrq, pdcIrq, globalIrq,
           bankIrq[0], bankIrq[1]);
    if (unmapped) {
        refuse("window map");
    }
    if (se4Irq) {
        refuse("se4 irq enabled");
    }
    if (gpiIrq) {
        refuse("gpi irq enabled");
    }
    if (!tabled || globalIrq || bankIrq[0] || bankIrq[1]) {
        refuse("smmu irq enabled");
    }

    Floor floor = {};
    const char *voted = bcmFloor("QUP1", floor);
    printf("tb321fu touch: qup1 vote, bcm %05x unit %u, word %08x, status %08x, %.32s\n", floor.address, floor.unit,
           floor.word, floor.status, voted ? voted : "ok");
    if (!floor.found) {
        refuse("qup1 absent");
    }
    if (voted) {
        refuse("qup1 vote");
    }

    touch::Paths paths = {};
    const char *pathed = bcmPaths(paths);
    printf("tb321fu touch: paths linux, sn2 %u %u %u %u, sn0 %u %u %u %u, sh0 %u %u %u %u, mc0 %u %u %u %u\n",
           paths.unit[2], paths.width[2], paths.x[2], paths.y[2], paths.unit[3], paths.width[3], paths.x[3], paths.y[3],
           paths.unit[4], paths.width[4], paths.x[4], paths.y[4], paths.unit[5], paths.width[5], paths.x[5],
           paths.y[5]);
    printf("tb321fu touch: paths, sh1 %08x %08x %c, cn0 %08x %08x %c, sn2 %08x %08x %c, sn0 %08x %08x %c, sh0 %08x "
           "%08x %c, mc0 %08x %08x %c, acv %08x %08x %c, %.32s\n", paths.ledger[0], paths.word[0], paths.source[0],
           paths.ledger[1], paths.word[1], paths.source[1], paths.ledger[2], paths.word[2], paths.source[2],
           paths.ledger[3], paths.word[3], paths.source[3], paths.ledger[4], paths.word[4], paths.source[4],
           paths.ledger[5], paths.word[5], paths.source[5], paths.ledger[6], paths.word[6], paths.source[6],
           pathed ? pathed : "ok");
    if (pathed) {
        refuse("paths");
    }

    const uint64_t voteStart = mach_absolute_time();
    const uint32_t bits = (clockReady(s4, kHaltVoted) ? 0 : kS4Vote) |
                          (clockReady(mahb, kHaltVotedHwcg) ? 0 : kMahbVote) |
                          (clockReady(sahb, kHaltVotedHwcg) ? 0 : kSahbVote);
    if (bits) {
        mmioWrite(gccVote, kVote, mmioRead(gccVote, kVote) | bits);
    }
    uint32_t s4Now = s4, mahbNow = mahb, sahbNow = sahb;
    if (bits & kS4Vote) {
        branchWait(gccSe4, kS4Halt, kHaltVoted, s4Now);
    }
    if (bits & kMahbVote) {
        branchWait(gccAhb, kMahbHalt, kHaltVotedHwcg, mahbNow);
    }
    if (bits & kSahbVote) {
        branchWait(gccAhb, kSahbHalt, kHaltVotedHwcg, sahbNow);
    }
    s4Now = mmioRead(gccSe4, kS4Halt);
    mahbNow = mmioRead(gccAhb, kMahbHalt);
    sahbNow = mmioRead(gccAhb, kSahbHalt);
    const bool clocked = clockReady(s4Now, kHaltVoted) && clockReady(mahbNow, kHaltVotedHwcg) &&
                         clockReady(sahbNow, kHaltVotedHwcg);
    printf("tb321fu touch: votes, vote %08x, s4 %08x m-ahb %08x s-ahb %08x, %u us, %.32s\n", mmioRead(gccVote, kVote),
           s4Now, mahbNow, sahbNow, sinceUs(voteStart), clocked ? "ok" : "refused (se4 clocks off)");
    if (!clocked) {
        refuse("se4 clocks off");
    }

    for (unsigned pin = 0; pin < kSpiPins; pin++) {
        mmioWrite(tlmm[pin], kCtl,
                  (mmioRead(tlmm[pin], kCtl) & ~(kPull | kFunction | kDrive)) | kSpiFunction | kSpiDrive);
    }
    mmioWrite(tlmm[kIrq], kCtl, mmioRead(tlmm[kIrq], kCtl) & ~(kPull | kFunction | kDrive | kOutputEnable));
    barrier();
    bool pinsSet = true;
    for (unsigned pin = 0; pin < kSpiPins; pin++) {
        ctl[pin] = mmioRead(tlmm[pin], kCtl);
        pinsSet = pinsSet && (ctl[pin] & (kPull | kFunction | kDrive)) == (kSpiFunction | kSpiDrive);
    }
    ctl[kIrq] = mmioRead(tlmm[kIrq], kCtl);
    pinsSet = pinsSet && !(ctl[kIrq] & (kPull | kFunction | kDrive | kOutputEnable));
    printf("tb321fu touch: pins set, 48 %08x 49 %08x 50 %08x 51 %08x, 162 %08x\n", ctl[0], ctl[1], ctl[2], ctl[3],
           ctl[kIrq]);
    if (!pinsSet) {
        refuse("pins set");
    }

    const uint32_t firmware = mmioRead(se4, GENI_FW_REVISION_RO), param = mmioRead(se4, SE_HW_PARAM_0);
    const uint32_t qup = mmioRead(wrapper, QUPV3_HW_VER_REG), disabled = mmioRead(se4, GENI_IF_DISABLE_RO);
    const uint32_t protocol = (firmware >> GENI_FW_PROTO_SHIFT) & 0xff, major = qup >> 28, minor = (qup >> 16) & 0xfff;
    const uint32_t depth = (param & (((major == 3 && minor >= 10) || major > 3) ? 0xff0000u : 0x3f0000u)) >> 16;
    const uint32_t width = (param >> 24) & 0x3f, oversampling = major == 1 && minor == 0 ? 2 : 1;
    const bool gpiMode = disabled & GENI_FIFO_IF_DISABLE;
    printf("tb321fu touch: se4, fw %08x if %08x param %08x, qup %08x, protocol %u mode %.8s gpii %u, depth %u width "
           "%u, oversampling %u\n", firmware, disabled, param, qup, protocol, gpiMode ? "gpi" : "fifo", kGpiiId, depth,
           width, oversampling);
    if (protocol != GENI_PROTO_SPI) {
        refuse("se4 protocol");
    }
    if (!gpiMode) {
        refuse("fifo enabled");
    }
    const uint32_t clears[] = {SE_GENI_M_IRQ_CLEAR, SE_GENI_S_IRQ_CLEAR, SE_DMA_TX_IRQ_CLR, SE_DMA_RX_IRQ_CLR,
                               SE_IRQ_EN};
    mmioWrite(se4, SE_GSI_EVENT_EN, 0);
    for (uint32_t offset : clears) {
        mmioWrite(se4, offset, UINT32_MAX);
    }
    mmioWrite(se4, SE_GENI_CGC_CTRL, mmioRead(se4, SE_GENI_CGC_CTRL) | GENI_DEFAULT_CGC_EN);
    mmioWrite(se4, SE_DMA_GENERAL_CFG, mmioRead(se4, SE_DMA_GENERAL_CFG) | GENI_AHB_SEC_SLV_CGC_ON |
                                           GENI_DMA_AHB_SLV_CGC_ON | GENI_DMA_TX_CGC_ON | GENI_DMA_RX_CGC_ON);
    mmioWrite(se4, GENI_OUTPUT_CTRL, GENI_DEFAULT_IO_OUTPUT_CTRL);
    mmioWrite(se4, GENI_FORCE_DEFAULT_REG, GENI_FORCE_DEFAULT);
    mmioWrite(se4, SE_IRQ_EN, mmioRead(se4, SE_IRQ_EN) | GENI_IRQ_M | GENI_IRQ_S | GENI_IRQ_DMA_TX | GENI_IRQ_DMA_RX);
    mmioWrite(se4, SE_GENI_DMA_MODE_EN, mmioRead(se4, SE_GENI_DMA_MODE_EN) & ~GENI_DMA_MODE_EN);
    mmioWrite(se4, SE_GSI_EVENT_EN, 0);
    mmioWrite(se4, SE_GENI_RX_WATERMARK_REG, depth - 3);
    mmioWrite(se4, SE_GENI_RX_RFR_WATERMARK_REG, depth - 2);
    mmioWrite(se4, SE_GENI_M_IRQ_EN, mmioRead(se4, SE_GENI_M_IRQ_EN) | GENI_M_COMMON_IRQ_EN);
    mmioWrite(se4, SE_GENI_S_IRQ_EN, mmioRead(se4, SE_GENI_S_IRQ_EN) | GENI_S_COMMON_IRQ_EN);
    barrier();

    gpiiUp();

    mmioWrite(se4, SE_GSI_EVENT_EN, 0);
    for (uint32_t offset : clears) {
        mmioWrite(se4, offset, UINT32_MAX);
    }
    mmioWrite(se4, SE_IRQ_EN, 0);
    const uint32_t fifo = GENI_M_CMD_DONE | GENI_M_TX_FIFO_WATERMARK | GENI_M_RX_FIFO_WATERMARK | GENI_M_RX_FIFO_LAST;
    mmioWrite(se4, SE_GENI_M_IRQ_EN, mmioRead(se4, SE_GENI_M_IRQ_EN) & ~fifo);
    mmioWrite(se4, SE_GENI_DMA_MODE_EN, GENI_DMA_MODE_EN);
    const uint32_t events = mmioRead(se4, SE_GSI_EVENT_EN) | kGsiEvents;
    mmioWrite(se4, SE_GSI_EVENT_EN, events);
    const uint32_t trans = mmioRead(se4, SE_SPI_TRANS_CFG) & ~GENI_CS_TOGGLE;
    mmioWrite(se4, SE_SPI_TRANS_CFG, trans);
    barrier();
    const uint32_t dmaBack = mmioRead(se4, SE_GENI_DMA_MODE_EN), eventsBack = mmioRead(se4, SE_GSI_EVENT_EN);
    const uint32_t irqBack = mmioRead(se4, SE_IRQ_EN), transBack = mmioRead(se4, SE_SPI_TRANS_CFG);
    const bool selected = dmaBack == GENI_DMA_MODE_EN && eventsBack == events && !irqBack && transBack == trans;
    printf("tb321fu touch: gpi mode, dma %08x events %08x irq %08x trans %08x, %.32s\n", dmaBack, eventsBack, irqBack,
           transBack, selected ? "ok" : "refused (gpi mode)");
    if (!selected) {
        refuse("gpi mode");
    }

    unsigned index = 0;
    uint64_t sclk = 0;
    const uint64_t spi = static_cast<uint64_t>(oversampling) * kSpiHz;
    const bool matched = touch::clockMatch(table, tableCount, spi, index, sclk);
    const uint64_t divider = matched ? touch::spiDivider(sclk, spi) : 0;
    gpi.hz = divider ? static_cast<uint32_t>(sclk / (oversampling * divider)) : 0;
    printf("tb321fu touch: spi, level %u at %u khz, divider %u, %u hz\n", index, static_cast<uint32_t>(sclk / 1000),
           static_cast<uint32_t>(divider), gpi.hz);
    if (!matched || !divider || divider > 0xfff || !gpi.hz) {
        refuse("spi clock");
    }
    gpi.divider = static_cast<uint32_t>(divider);
    gpi.source = index;

    const int touchCpu = native_tb321fu_tasks_bind(kTouchCpu);
    thread_t beat = nullptr;
    if (kernel_thread_start(beatMain, nullptr, &beat) == KERN_SUCCESS) {
        thread_deallocate(beat);
        for (uint32_t waited = 0; __atomic_load_n(&beatCpu, __ATOMIC_ACQUIRE) == kBeatPending && waited < kBindMs;
             waited++) {
            IOSleep(1);
        }
    }
    const int beatOn = __atomic_load_n(&beatCpu, __ATOMIC_ACQUIRE);
    printf("tb321fu touch: beat start, beat cpu %d bound %d, touch cpu %d bound %d\n", beatOn,
           static_cast<int>(beatOn == kBeatCpu), touchCpu, static_cast<int>(touchCpu == kTouchCpu));
    phaseSet(0);
    if (beatOn != kBeatCpu || touchCpu != kTouchCpu) {
        refuse("beat cpu");
    }

    uint8_t id[6] = {}, state = 0, version[touch::kVersionBytes] = {};
    gpi.first = true;
    const int idRc = chipRead(touch::kChipId, id, sizeof(id));
    const int stateRc = idRc ? 0 : chipRead(touch::kEventState, &state, 1);
    const int versionRc = idRc || stateRc ? 0 : chipRead(touch::kEventVersion, version, sizeof(version));
    printf("tb321fu touch: identify %02x %02x %02x %02x %02x %02x, state %02x, version %02x %02x pid %04x, rc %d %d "
           "%d\n", id[0], id[1], id[2], id[3], id[4], id[5], state, version[0], version[1], touch::le16(version + 34),
           idRc, stateRc, versionRc);
    phaseSet(5);
    if (idRc || stateRc || versionRc) {
        faultLine("identify");
        refuse("identify");
    }
    const bool run = touch::running(state) && touch::versionGood(version);
    char reason[32];
    snprintf(reason, sizeof(reason), "state %02x sum %02x", state, static_cast<uint8_t>(version[0] + version[1]));
    printf("tb321fu touch: branch %.16s, %.32s\n", run ? "run" : "upload", reason);
    if (!run) {
        const uint8_t *addon = nullptr, *file = nullptr;
        uint64_t addonBytes = 0;
        uint32_t entries = 0;
        uint8_t *copy = nullptr;
        const char *verdict = addonFind(addon, addonBytes, entries)
                                  ? firmwareRead(addon, addonBytes, entries, kTouchFirmware, copy)
                                  : kTouchFirmware.absent;
        printf("tb321fu touch: firmware %.32s, %u bytes mode %o, sha256 %.16s, %.32s\n", kTouchFirmwareName,
               kTouchFirmwareBytes, kTouchFirmwareMode, kTouchFirmwareSha256, verdict ? verdict : "ok");
        if (verdict == kTouchFirmware.absent) {
            refuse("firmware absent");
        }
        if (verdict) {
            refuse("firmware not pinned");
        }
        file = copy;
        touch::Image image = {};
        Upload up = {};
        const uint64_t uploadStart = mach_absolute_time();
        bool uploaded = false;
        if (touch::imageParse(file, kTouchFirmwareBytes, image)) {
            uploaded = uploadSteps(file, image, up);
        } else {
            up.step = 8;
            up.rc = kFailTable;
        }
        IOFreeData(copy, kTouchFirmwareBytes);
        printf("tb321fu touch: upload, halt %d, detect try %u id %02x %02x %02x %02x, segments %u dual %u dma %u, "
               "step %u rc %d, segment %u, mirror %02x after %u, state %02x after %u, %u ms\n", up.halt, up.detect,
               up.id[0], up.id[3], up.id[4], up.id[5], image.count, static_cast<unsigned>(image.dual),
               static_cast<unsigned>(image.dma), up.step, up.rc, up.segment, up.mirror, up.mirrorPolls, up.state,
               up.statePolls, sinceUs(uploadStart) / 1000);
        if (!uploaded) {
            if (transferFailure(up.rc)) {
                faultLine("upload");
            }
            refuse("upload");
        }
    }
    unsigned tries = 1;
    int versionReadRc = 0;
    for (; tries <= 3; tries++) {
        if (tries > 1) {
            IOSleep(10);
        }
        if ((versionReadRc = chipRead(touch::kEventVersion, version, sizeof(version)))) {
            break;
        }
        if (touch::versionGood(version)) {
            break;
        }
    }
    if (tries > 3) {
        tries = 3;
        versionReadRc = kFailPoll;
    }
    const uint32_t product = touch::le16(version + 34);
    printf("tb321fu touch: running, version %02x %02x pid %04x, try %u, rc %d\n", version[0], version[1], product,
           tries, versionReadRc);
    if (versionReadRc) {
        if (transferFailure(versionReadRc)) {
            faultLine("running");
        }
        refuse("running");
    }

    const uint32_t cfg = (mmioRead(tlmm[kIrq], kIntrCfg) & ~kCfgFields) | kCfgRaw | kCfgRising | kCfgPolarity;
    mmioWrite(tlmm[kIrq], kIntrCfg, cfg);
    barrier();
    const uint32_t cfgBack = mmioRead(tlmm[kIrq], kIntrCfg);
    mmioWrite(tlmm[kIrq], kIntrStatus, 0);
    barrier();
    printf("tb321fu touch: armed, irq cfg %08x status %08x, poll %u ms\n", cfgBack, mmioRead(tlmm[kIrq], kIntrStatus),
           kPollMs);
    if (cfgBack != cfg) {
        refuse("armed");
    }
    touchLoop(started, product);
}

extern "C" bool native_touch_load(OSReturn *result)
{
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("tb321fu-touch", &enabled, sizeof(enabled)) || enabled != 1) {
        *result = kOSReturnSuccess;
        return false;
    }
    touchLoad = OSKextLoadKextWithIdentifier("com.apple.iokit.IOHIDFamily");
    *result = touchLoad;
    return touchLoad == kOSReturnSuccess || touchLoad == kOSKextReturnStartStopError;
}

extern "C" void native_touch_start(uint32_t widthMm, uint32_t heightMm)
{
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("tb321fu-touch", &enabled, sizeof(enabled)) || enabled != 1) {
        return;
    }
    panelWidth = widthMm;
    panelHeight = heightMm;
    thread_t thread = nullptr;
    if (kernel_thread_start(touchMain, nullptr, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        printf("tb321fu touch: not started (%.48s)\n", "no thread");
    }
}
