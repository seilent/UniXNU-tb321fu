// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include <libkern/libkern.h>
#include <sys/kpi_mbuf.h>
#include <sys/random.h>
#include "../../gpu/Gpu.h"
#include "../../network/Address.h"
#include "../../network/FrameList.h"
#include "../../network/LinkRule.h"
#include "Frames.h"

using namespace tb321fu;

static_assert(network::kRadioLevel == WIFI_STATION, "the first level that has a station");

extern "C" int native_tb321fu_note(const char *text);
extern "C" bool native_ethernet_link(bool up);
extern "C" void native_ethernet_input(mbuf_t chain);
extern "C" bool native_wifi_output(mbuf_t frame);
extern "C" void native_wifi_settings_read(uint32_t which);

struct Chain {
    static void set(mbuf_t frame, mbuf_t next)
    {
        mbuf_setnextpkt(frame, next);
    }
};

static const uint32_t kFramesOut = 256, kFramesIn = 1024, kTurns = 16;
static network::FrameList<mbuf_t, Chain, kFramesOut> out;
static network::FrameList<mbuf_t, Chain, kFramesIn> in;
static IOSimpleLock *frameLock;
static mbuf_t sending;
static uint32_t linkWord, linkOpen, settingsRead, settingsSaid, shutDropped;

struct Firmware {
    const char *asked;
    Pin pin;
    uint8_t *bytes;
};

static const uint32_t kAmssMode = 0644, kAmssBytes = 6090816;
static const uint32_t kM3Mode = 0644, kM3Bytes = 299660;
static const uint32_t kBoardsMode = 0644, kBoardsBytes = 2431968;
static const char kAmssName[] = "firmware/wcn7850_amss.bin", kM3Name[] = "firmware/wcn7850_m3.bin";
static const char kBoardsName[] = "firmware/wcn7850_board-2.bin";
static Firmware firmware[] = {
    {"qwz-wcn7850-hw2.0-amss",
     {kAmssName, sizeof(kAmssName), kAmssMode, kAmssBytes,
      "43aadfd3df887f27de74020273aee484bac6a31dd53068f91baf2a9b094d6a68", "absent", "not pinned"},
     nullptr},
    {"qwz-wcn7850-hw2.0-m3",
     {kM3Name, sizeof(kM3Name), kM3Mode, kM3Bytes, "0e72f44df7defc269fe92dcea25d4d409046c04b77d41c510c52879b3dfc1055",
      "absent", "not pinned"},
     nullptr},
    {"qwz-wcn7850-hw2.0-board-2",
     {kBoardsName, sizeof(kBoardsName), kBoardsMode, kBoardsBytes,
      "6a98237c743d864773a547e81e23f0c6dc721dcd7331926bee7381e2152e00fd", "absent", "not pinned"},
     nullptr}};

bool wifiFirmwareRead(void)
{
    const uint8_t *addon = nullptr;
    uint64_t bytes = 0;
    uint32_t entries = 0;
    bool all = addonFind(addon, bytes, entries);
    frameLock = frameLock ? frameLock : IOSimpleLockAlloc();
    all = all && frameLock;
    for (Firmware &file : firmware) {
        const char *verdict = file.bytes ? nullptr
                              : entries  ? firmwareRead(addon, bytes, entries, file.pin, file.bytes)
                                         : file.pin.absent;
        printf("tb321fu wifi: firmware %.32s, %u bytes, %.24s\n", file.pin.name, file.pin.bytes,
               verdict ? verdict : "ok");
        all = all && !verdict;
    }
    return all;
}

void wifiFirmwareDrop(void)
{
    for (Firmware &file : firmware) {
        if (file.bytes) {
            IOFreeData(file.bytes, file.pin.bytes);
            file.bytes = nullptr;
        }
    }
}

const void *wifiHostFirmware(const char *name, size_t *bytes)
{
    for (const Firmware &file : firmware) {
        if (file.bytes && !strcmp(name, file.asked)) {
            *bytes = file.pin.bytes;
            return file.bytes;
        }
    }
    return nullptr;
}

void wifiAddress(uint8_t address[6])
{
    memcpy(address, kStationAddress, sizeof(kStationAddress));
}

void wifiHostSay(const char *line)
{
    printf("tb321fu wifi: %s\n", line);
}

void wifiHostNote(const char *line)
{
    native_tb321fu_note(line);
}

void wifiHostLink(bool up)
{
    uint32_t told = __atomic_load_n(&linkWord, __ATOMIC_ACQUIRE);
    while (!__atomic_compare_exchange_n(&linkWord, &told, network::linkTold(told, up), false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE)) {
    }
}

static void framesFree(mbuf_t chain)
{
    while (chain) {
        mbuf_t next = mbuf_nextpkt(chain);
        mbuf_setnextpkt(chain, nullptr);
        mbuf_freem(chain);
        chain = next;
    }
}

static void framesSend(void *)
{
    IOSimpleLockLock(frameLock);
    mbuf_t chain = out.take();
    sending = chain;
    IOSimpleLockUnlock(frameLock);
    uint32_t good = 0, bad = 0;
    for (mbuf_t frame = chain; frame; frame = mbuf_nextpkt(frame)) {
        const bool sent = wifiFrameOut(frame, static_cast<uint32_t>(mbuf_pkthdr_len(frame)));
        good += sent;
        bad += !sent;
    }
    IOSimpleLockLock(frameLock);
    sending = nullptr;
    IOSimpleLockUnlock(frameLock);
    framesFree(chain);
    IOSimpleLockLock(frameLock);
    out.settle(good, bad);
    const bool ended = out.end();
    IOSimpleLockUnlock(frameLock);
    if (!ended && !wifiPost(framesSend, nullptr)) {
        IOSimpleLockLock(frameLock);
        chain = out.spill();
        IOSimpleLockUnlock(frameLock);
        framesFree(chain);
    }
}

bool native_wifi_output(mbuf_t frame)
{
    if (!__atomic_load_n(&linkOpen, __ATOMIC_ACQUIRE)) {
        return false;
    }
    IOSimpleLockLock(frameLock);
    const bool taken = out.add(frame), first = taken && out.begin();
    IOSimpleLockUnlock(frameLock);
    if (first && !wifiPost(framesSend, nullptr)) {
        IOSimpleLockLock(frameLock);
        mbuf_t chain = out.spill();
        IOSimpleLockUnlock(frameLock);
        framesFree(chain);
    }
    return taken;
}

void native_wifi_settings_read(uint32_t which)
{
    __atomic_fetch_or(&settingsRead, which, __ATOMIC_RELEASE);
}

void wifiHostFrameCopy(const void *frame, uint32_t size, void *to)
{
    mbuf_copydata(static_cast<mbuf_t>(const_cast<void *>(frame)), 0, size, to);
}

void *wifiHostFrameMake(uint32_t size, void **data)
{
    static const size_t kAlign = 2;
    mbuf_t frame = nullptr;
    const bool shut = !__atomic_load_n(&linkOpen, __ATOMIC_ACQUIRE);
    if (shut || mbuf_getpacket(MBUF_DONTWAIT, &frame) ||
        mbuf_setdata(frame, static_cast<uint8_t *>(mbuf_datastart(frame)) + kAlign, size)) {
        if (frame) {
            mbuf_freem(frame);
        }
        IOSimpleLockLock(frameLock);
        in.settle(0, 1);
        shutDropped += shut;
        IOSimpleLockUnlock(frameLock);
        return nullptr;
    }
    mbuf_pkthdr_setlen(frame, size);
    *data = mbuf_data(frame);
    return frame;
}

void wifiHostFrameGive(void *frame)
{
    IOSimpleLockLock(frameLock);
    const bool taken = in.add(static_cast<mbuf_t>(frame));
    IOSimpleLockUnlock(frameLock);
    if (!taken) {
        mbuf_freem(static_cast<mbuf_t>(frame));
    }
}

static void framesTurn(void *)
{
}

void wifiHostDeliver(void)
{
    if (!frameLock) {
        return;
    }
    IOSimpleLockLock(frameLock);
    unsigned turns = 0;
    bool left = false;
    for (bool more = in.begin(); more; more = !in.end()) {
        if (turns++ == kTurns) {
            in.rest();
            left = true;
            break;
        }
        in.settle(in.count, 0);
        mbuf_t chain = in.take();
        IOSimpleLockUnlock(frameLock);
        native_ethernet_input(chain);
        IOSimpleLockLock(frameLock);
    }
    IOSimpleLockUnlock(frameLock);
    if (left) {
        (void)wifiPost(framesTurn, nullptr);
    }
}

void wifiHostFrames(uint32_t *received, uint32_t *sent, uint32_t *dropped, uint32_t *shut)
{
    IOSimpleLockLock(frameLock);
    *received = in.passed;
    *sent = out.passed;
    *dropped = in.dropped + out.dropped;
    *shut = shutDropped;
    IOSimpleLockUnlock(frameLock);
}

static void framesSpill(void)
{
    if (!frameLock) {
        return;
    }
    IOSimpleLockLock(frameLock);
    mbuf_t sent = out.spill();
    in.settle(0, in.count);
    mbuf_t received = in.take();
    IOSimpleLockUnlock(frameLock);
    framesFree(sent);
    framesFree(received);
}

void wifiHostSpill(void)
{
    __atomic_store_n(&linkOpen, 0u, __ATOMIC_RELEASE);
    framesSpill();
    framesFree(sending);
    sending = nullptr;
}

void wifiHostLinkPass(void)
{
    const bool open = __atomic_load_n(&linkOpen, __ATOMIC_RELAXED), gone = wifiGone();
    uint32_t told = __atomic_load_n(&linkWord, __ATOMIC_ACQUIRE);
    if (gone) {
        __atomic_store_n(&linkOpen, 0u, __ATOMIC_RELEASE);
        framesSpill();
    }
    const bool allowed = __atomic_load_n(&settingsRead, __ATOMIC_ACQUIRE) == network::kSettingsRead;
    switch (network::linkStep(told, open, gone, allowed)) {
    case network::LinkStep::None:
        return;
    case network::LinkStep::Wait:
        if (!settingsSaid) {
            settingsSaid = 1;
            printf("tb321fu wifi: joined, link waits for the settings notes\n");
        }
        return;
    case network::LinkStep::Down:
        __atomic_store_n(&linkOpen, 0u, __ATOMIC_RELEASE);
        if (native_ethernet_link(false)) {
            __atomic_compare_exchange_n(&linkWord, &told, told & ~network::kLinkDown, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE);
        }
        return;
    case network::LinkStep::Up:
        __atomic_store_n(&linkOpen, 1u, __ATOMIC_RELEASE);
        if (native_ethernet_link(true)) {
            __atomic_compare_exchange_n(&linkWord, &told, 0u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
        } else {
            __atomic_store_n(&linkOpen, open, __ATOMIC_RELEASE);
        }
        return;
    }
}

int wifiHostFormat(char *text, size_t size, const char *format, va_list arguments)
{
    return vsnprintf(text, size, format, arguments);
}

void *wifiHostTake(size_t bytes)
{
    return IOMallocZero(bytes);
}

void wifiHostGive(void *memory, size_t bytes)
{
    IOFree(memory, bytes);
}

void wifiHostRandom(void *to, size_t bytes)
{
    read_random(to, static_cast<u_int>(bytes));
}
