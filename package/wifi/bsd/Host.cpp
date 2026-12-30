// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include <libkern/libkern.h>
#include <sys/random.h>
#include "../../gpu/Gpu.h"
#include "../../network/Address.h"
#include "Host.h"

using namespace tb321fu;

extern "C" int native_tb321fu_note(const char *text);
extern "C" bool native_ethernet_link(bool up);

static const uint32_t kDown = 1, kUp = 2;
static uint32_t linkWord;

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
    __atomic_store_n(&linkWord, up ? kUp : kDown, __ATOMIC_RELEASE);
}

void wifiHostLinkPass(void)
{
    uint32_t wanted = __atomic_load_n(&linkWord, __ATOMIC_ACQUIRE);
    if (wanted && native_ethernet_link(wanted == kUp)) {
        __atomic_compare_exchange_n(&linkWord, &wanted, 0u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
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
