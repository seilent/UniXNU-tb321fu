// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include "DmaWords.h"
#include "../gpu/Gpu.h"

using namespace tb321fu;

extern "C" void tb321fu_access_open(void);
extern "C" void tb321fu_access_close(void);
extern "C" IOReturn armcpu_spi_attach(uint32_t intid, bool edge, void (*handler)(void *), void *context,
                                      uint32_t *readback, uint64_t *router);
extern "C" IOReturn armcpu_spi_mask(uint32_t intid, bool masked);

static const uint64_t kGicd = 0x17100000;
static const uint32_t kGicdPage = 0x1000, kTestMs = 200;

static uint32_t pending, called, taken, kept;
static bool attached;

static void messageInterrupt(void *)
{
    armcpu_spi_mask(wifi::kMessageLine, true);
    __atomic_add_fetch(&taken, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&pending, 1u, __ATOMIC_RELEASE);
    thread_wakeup(&pending);
}

const char *wifi::messagesOn(void)
{
    __atomic_store_n(&pending, 0u, __ATOMIC_RELEASE);
    for (const Field &field : kMessageSet) {
        portPut(field.offset, field.value);
    }
    for (const Field &field : kMessageSet) {
        const uint32_t value = portGet(field.offset);
        const uint32_t wanted = field.offset == kMessageEnable ? kMessageVectors : field.value;
        if (field.offset != kMessageStatus && value != wanted) {
            printf("tb321fu wifi: message word %03x reads %08x\n", field.offset, value);
            return "messages";
        }
    }
    uint32_t readback = 0;
    const bool first = !attached;
    const IOReturn result = !first ? armcpu_spi_mask(kMessageLine, false)
                                   : armcpu_spi_attach(kMessageLine, false, messageInterrupt, nullptr, &readback,
                                                       nullptr);
    attached = attached || result == kIOReturnSuccess;
    if (result != kIOReturnSuccess || (first && !lineArmed(readback))) {
        printf("tb321fu wifi: line %u attach %08x, reads %08x\n", kMessageLine, static_cast<uint32_t>(result),
               readback);
        return "message line";
    }
    portPut(kMessageOpen.offset, kMessageOpen.value);
    return portGet(kMessageOpen.offset) == kMessageOpen.value ? nullptr : "messages";
}

bool wifi::messagesPending(void)
{
    return __atomic_load_n(&pending, __ATOMIC_ACQUIRE);
}

void wifi::messagesCall(void)
{
    __atomic_store_n(&called, 1u, __ATOMIC_RELEASE);
    thread_wakeup(&pending);
}

bool wifi::messagesWait(uint32_t ms)
{
    assert_wait_timeout(&pending, THREAD_UNINT, ms, NSEC_PER_MSEC);
    if (messagesPending() || __atomic_exchange_n(&called, 0u, __ATOMIC_ACQ_REL)) {
        thread_wakeup(&pending);
    }
    thread_block(THREAD_CONTINUE_NULL);
    return messagesPending();
}

uint32_t wifi::messagesTake(void)
{
    __atomic_store_n(&pending, 0u, __ATOMIC_RELEASE);
    const uint32_t status = portGet(kMessageStatus);
    if (status == kWhole) {
        return status;
    }
    portPut(kMessageStatus, status);
    kept = portGet(kMessageStatus);
    armcpu_spi_mask(kMessageLine, false);
    return status;
}

uint32_t wifi::messagesKept(void)
{
    return kept;
}

const char *wifi::messagesTest(void)
{
    Window distributor = {};
    if (!mapWindow(distributor, kGicd, kGicdPage, true)) {
        return "gicd map";
    }
    if (messagesPending()) {
        messagesTake();
    }
    const uint32_t before = __atomic_load_n(&taken, __ATOMIC_ACQUIRE);
    tb321fu_access_open();
    mmioWrite(distributor, kLinePending, kLineBit);
    tb321fu_access_close();
    const bool came = messagesWait(kTestMs);
    const uint32_t count = __atomic_load_n(&taken, __ATOMIC_ACQUIRE) - before, status = messagesTake();
    IOSleep(1);
    const uint32_t again = __atomic_load_n(&taken, __ATOMIC_ACQUIRE) - before - count;
    tb321fu_access_open();
    mmioWrite(distributor, kLineClear, kLineBit);
    mmioRead(distributor, kLineClear);
    tb321fu_access_close();
    unmapWindow(distributor);
    if (messagesPending()) {
        messagesTake();
    }
    printf("tb321fu wifi: sid table ok, msi armed, test interrupts %u after %u, again %u, status %08x\n", count,
           before, again, status);
    return came && count == 1 && !status ? nullptr : "message test";
}

void wifi::messagesOff(void)
{
    if (attached) {
        armcpu_spi_mask(kMessageLine, true);
    }
    portPut(kMessageMask, kWhole);
    portPut(kMessageEnable, 0);
    portGet(kMessageEnable);
}
