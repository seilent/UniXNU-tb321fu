// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <libkern/OSKextLib.h>
#include <libkern/c++/OSMetaClass.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-anon-enum-enum-conversion"
#define __PRIVATE_SPI__
#include <IOKit/network/IOEthernetController.h>
#include <IOKit/network/IOEthernetInterface.h>
#include <IOKit/network/IONetworkMedium.h>
#include <IOKit/network/IOOutputQueue.h>
#include "Address.h"
#include "FrameCount.h"
#include "LinkRule.h"
#pragma clang diagnostic pop

static_assert(sizeof(IOEthernetController) == TB321FU_ETHERNET_CONTROLLER_SIZE,
              "IOEthernetController as the collection has it");
static_assert(sizeof(IOEthernetInterface) == TB321FU_ETHERNET_INTERFACE_SIZE,
              "IOEthernetInterface as the collection has it");

extern "C" {
volatile int native_ethernet_state;
bool native_wifi_output(mbuf_t frame);
}

static const UInt64 kSpeed = 1000ULL * 1000 * 1000;

struct InputChain {
    static mbuf_t next(mbuf_t frame)
    {
        return mbuf_nextpkt(frame);
    }
    static void set(mbuf_t frame, mbuf_t next)
    {
        mbuf_setnextpkt(frame, next);
    }
    static uint32_t length(mbuf_t frame)
    {
        return static_cast<uint32_t>(mbuf_pkthdr_len(frame));
    }
};

struct InputQueue {
    IOEthernetInterface *interface;
    void queue(mbuf_t frame)
    {
        interface->inputPacket(frame, 0, IONetworkInterface::kInputOptionQueuePacket);
    }
    void count(uint32_t frames, uint32_t bytes)
    {
        (void)ifnet_stat_increment_in(interface->getIfnet(), frames, bytes, 0);
    }
    void push()
    {
        interface->flushInputQueue();
    }
};

class Tb321fuEthernet : public IOEthernetController {
    OSDeclareDefaultStructors(Tb321fuEthernet)
    IOEthernetInterface *interface = nullptr;
    const IONetworkMedium *medium = nullptr;
    uint32_t linkState = 0;

    void linkTell()
    {
        uint32_t told;
        do {
            told = __atomic_load_n(&linkState, __ATOMIC_ACQUIRE);
            if (network::linkShown(told)) {
                setLinkStatus(kIONetworkLinkValid | kIONetworkLinkActive, medium, kSpeed);
            } else {
                setLinkStatus(kIONetworkLinkValid, nullptr);
            }
        } while (told != __atomic_load_n(&linkState, __ATOMIC_ACQUIRE));
    }

public:
    using IOEthernetController::disable;
    using IOEthernetController::enable;
    using IOEthernetController::getHardwareAddress;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    UInt32 getFeatures() const override
    {
        return kIONetworkFeatureNoBSDWait;
    }
    IOReturn getHardwareAddress(IOEthernetAddress *address) override
    {
        if (!address) {
            return kIOReturnBadArgument;
        }
        memcpy(address->bytes, kStationAddress, sizeof(kStationAddress));
        return kIOReturnSuccess;
    }
    IOReturn enable(IONetworkInterface *) override
    {
        __atomic_fetch_or(&linkState, network::kEnabled, __ATOMIC_ACQ_REL);
        linkTell();
        return kIOReturnSuccess;
    }
    IOReturn disable(IONetworkInterface *) override
    {
        __atomic_fetch_and(&linkState, ~network::kEnabled, __ATOMIC_ACQ_REL);
        linkTell();
        return kIOReturnSuccess;
    }
    void linkSet(bool up)
    {
        if (up) {
            __atomic_fetch_and(&linkState, ~network::kNoRadio, __ATOMIC_ACQ_REL);
        } else {
            __atomic_fetch_or(&linkState, network::kNoRadio, __ATOMIC_ACQ_REL);
        }
        linkTell();
    }
    UInt32 outputPacket(mbuf_t frame, void *) override
    {
        if (!native_wifi_output(frame)) {
            freePacket(frame);
        } else {
            (void)ifnet_stat_increment_out(interface->getIfnet(), 1, 0, 0);
        }
        return kIOReturnOutputSuccess;
    }
    void receive(mbuf_t chain)
    {
        InputQueue queue = {interface};
        network::framesGive<InputChain>(queue, chain);
    }
    IOReturn setPromiscuousMode(bool) override
    {
        return kIOReturnSuccess;
    }
    IOReturn setMulticastMode(bool) override
    {
        return kIOReturnSuccess;
    }
    IOReturn setMulticastList(IOEthernetAddress *, UInt32) override
    {
        return kIOReturnSuccess;
    }
};

OSDefineMetaClassAndStructors(Tb321fuEthernet, IOEthernetController)

static Tb321fuEthernet *station;

bool Tb321fuEthernet::start(IOService *provider)
{
    if (!IOEthernetController::start(provider)) {
        return false;
    }
    unsigned level = 0;
    if (PE_parse_boot_argn("tb321fu-wifi", &level, sizeof(level))) {
        linkState = network::linkFirst(level);
    }
    OSDictionary *media = OSDictionary::withCapacity(1);
    IONetworkMedium *automatic = IONetworkMedium::medium(IOMediumType(kIOMediumEthernetAuto), kSpeed);
    bool published = media && automatic && IONetworkMedium::addMedium(media, automatic) &&
                     publishMediumDictionary(media);
    medium = published ? IONetworkMedium::getMediumWithType(getMediumDictionary(), automatic->getType()) : nullptr;
    OSSafeReleaseNULL(automatic);
    OSSafeReleaseNULL(media);
    if (!medium) {
        return false;
    }
    setProperty("IOBuiltin", true);
    if (!attachInterface(reinterpret_cast<IONetworkInterface **>(&interface), false)) {
        return false;
    }
    interface->setProperty("IOBuiltin", true);
    interface->setProperty("IOPrimaryInterface", true);
    interface->registerService();
    return true;
}

void Tb321fuEthernet::stop(IOService *provider)
{
    if (interface) {
        detachInterface(interface);
        OSSafeReleaseNULL(interface);
    }
    IOEthernetController::stop(provider);
}

__attribute__((noreturn)) static void refuse(int step)
{
    native_ethernet_state = -step;
    printf("tb321fu net: not started (%d)\n", -step);
    thread_terminate(current_thread());
    __builtin_unreachable();
}

static void startController(void *, wait_result_t)
{
    if (native_ethernet_state) {
        refuse(1);
    }
    OSObject *object = OSMetaClass::allocClassWithName("Tb321fuEthernet");
    Tb321fuEthernet *controller = OSDynamicCast(Tb321fuEthernet, object);
    IOService *parent = IOService::getResourceService();
    if (!controller || !parent || !controller->init(nullptr)) {
        OSSafeReleaseNULL(object);
        refuse(2);
    }
    if (!controller->attach(parent)) {
        controller->release();
        refuse(3);
    }
    if (!controller->start(parent)) {
        controller->detach(parent);
        controller->release();
        refuse(4);
    }
    controller->registerService();
    __atomic_store_n(&station, controller, __ATOMIC_RELEASE);
    native_ethernet_state = 1;
    printf("tb321fu net: Ethernet controller started, hardware address %02x:%02x:%02x:%02x:%02x:%02x\n",
           kStationAddress[0], kStationAddress[1], kStationAddress[2], kStationAddress[3], kStationAddress[4],
           kStationAddress[5]);
    thread_terminate(current_thread());
}

extern "C" bool native_ethernet_load(OSReturn *result)
{
    OSReturn loaded = OSKextLoadKextWithIdentifier("com.apple.iokit.IONetworkingFamily");
    *result = loaded;
    if (loaded != kOSReturnSuccess && loaded != kOSKextReturnStartStopError) {
        native_ethernet_state = -1;
        return false;
    }
    return true;
}

extern "C" bool native_ethernet_link(bool up)
{
    Tb321fuEthernet *controller = __atomic_load_n(&station, __ATOMIC_ACQUIRE);
    if (!controller) {
        return false;
    }
    controller->linkSet(up);
    printf("tb321fu net: link %.4s\n", up ? "up" : "down");
    return true;
}

extern "C" void native_ethernet_input(mbuf_t chain)
{
    Tb321fuEthernet *controller = __atomic_load_n(&station, __ATOMIC_ACQUIRE);
    if (controller) {
        controller->receive(chain);
        return;
    }
    while (chain) {
        mbuf_t next = mbuf_nextpkt(chain);
        mbuf_setnextpkt(chain, nullptr);
        mbuf_freem(chain);
        chain = next;
    }
}

extern "C" void native_ethernet_start(void)
{
    thread_t thread = nullptr;
    if (kernel_thread_start(startController, nullptr, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        native_ethernet_state = -5;
        printf("tb321fu net: not started (-5)\n");
    }
}
