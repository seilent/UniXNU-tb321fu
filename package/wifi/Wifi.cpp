// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include "PcieWords.h"
#include "../gpu/Gpu.h"

using namespace tb321fu;
using wifi::announce;

extern "C" void tb321fu_access_open(void);
extern "C" void tb321fu_access_close(void);
extern "C" int native_tb321fu_note(const char *text);
extern "C" void native_tb321fu_wifi_start(void);
extern "C" volatile uint32_t boot_log_rounds;
extern "C" volatile uint32_t native_touch_settled;

static const uint64_t kTlmm = 0x0f100000, kGcc = 0x00100000, kTcsr = 0x01fc0000, kPage = 0x1000;
static const uint32_t kPinIo = 0x4, kWaitMs = 180000, kLogMs = 5000, kCxLevel = 3;
static const uint32_t kSfTbu = 0x10058, kVote0 = 0x52000, kVote8 = 0x52008, kCollapse = 0x5214c;
static const uint32_t kPcieReset = 0x6b000, kPcieGdsc = 0x6b004, kPcieStatus = 0x6b008, kSlaveQ2a = 0x6b01c;
static const uint32_t kSlaveAxi = 0x6b020, kConfigAhb = 0x6b038, kAux = 0x6b03c, kRchng = 0x6b054;
static const uint32_t kRchngSource = 0x6b058, kPipeMux = 0x6b070, kAuxSource = 0x6b074;
static const uint32_t kPhyGdsc = 0x6c000, kPhyStatus = 0x6c004, kPhyReset = 0x6c01c, kReference = 0x31100;

static unsigned level, hang;

__attribute__((noreturn)) static void refuse(const char *step)
{
    printf("tb321fu wifi: not started (%.48s)\n", step);
    thread_terminate(current_thread());
    __builtin_unreachable();
}

static uint32_t marked(const Window &window, uint32_t offset)
{
    tb321fu_access_open();
    const uint32_t value = mmioRead(window, offset);
    tb321fu_access_close();
    return value;
}

void wifi::announce(const char *block, unsigned step)
{
    const uint32_t rounds = boot_log_rounds;
    printf("tb321fu wifi: next %.16s\n", block);
    for (uint32_t waited = 0; step >= level && waited < kLogMs && boot_log_rounds - rounds < 2; waited += 100) {
        IOSleep(100);
    }
}

static uint32_t pageRead(uint64_t block, uint32_t offset, const char *step)
{
    Window page = {};
    if (!mapWindow(page, block + (offset & ~static_cast<uint32_t>(kPage - 1)), kPage, false)) {
        refuse(step);
    }
    const uint32_t value = marked(page, offset & static_cast<uint32_t>(kPage - 1));
    unmapWindow(page);
    return value;
}

static uint32_t gcc(uint32_t offset)
{
    return pageRead(kGcc, offset, "gcc map");
}

static void pinsRead(void)
{
    char text[224] = "";
    size_t at = 0;
    announce("pins", 1);
    for (const uint8_t pin : wifi::kPin) {
        const uint32_t base = static_cast<uint32_t>(kPage) * pin;
        const uint32_t control = pageRead(kTlmm, base, "pin map"), io = pageRead(kTlmm, base + kPinIo, "pin map");
        at += static_cast<size_t>(snprintf(text + at, sizeof(text) - at, ", %u %08x %x", pin, control, io));
    }
    printf("tb321fu wifi: pins%s\n", text);
}

static void clocksRead(void)
{
    announce("gcc", 1);
    const uint32_t collapse = gcc(kCollapse), pcie = gcc(kPcieStatus), phy = gcc(kPhyStatus);
    printf("tb321fu wifi: switches, vote %08x, pcie %08x %08x on %u, phy %08x %08x on %u\n", collapse, gcc(kPcieGdsc),
           pcie, wifi::switchOn(wifi::kPcieSwitch, collapse, pcie), gcc(kPhyGdsc), phy,
           wifi::switchOn(wifi::kPhySwitch, collapse, phy));
    printf("tb321fu wifi: votes, %08x %08x, aux %08x ahb %08x axi %08x q2a %08x sf %08x rchng %08x, resets %08x "
           "%08x\n",
           gcc(kVote0), gcc(kVote8), gcc(kAux), gcc(kConfigAhb), gcc(kSlaveAxi), gcc(kSlaveQ2a), gcc(kSfTbu),
           gcc(kRchng), gcc(kPcieReset), gcc(kPhyReset));
    const uint32_t aux[2] = {gcc(kAuxSource), gcc(kAuxSource + 4)}, pipe = gcc(kPipeMux);
    const uint32_t rchng[2] = {gcc(kRchngSource), gcc(kRchngSource + 4)};
    announce("tcsr", 1);
    const uint32_t reference = pageRead(kTcsr, kReference, "tcsr map");
    printf("tb321fu wifi: sources, aux %08x %08x, rchng %08x %08x, pipe %08x, reference %08x\n", aux[0], aux[1],
           rchng[0], rchng[1], pipe, reference);
}

static wifi::Rails railsRead(void)
{
    wifi::Rails rails = {};
    VrmRead rows[wifi::kRails] = {};
    uint32_t status[2] = {};
    char text[320] = "";
    size_t at = 0;
    unsigned whole = 0, listed = 0;
    announce("rpmh", 1);
    for (unsigned index = 0; index < wifi::kRails; index++) {
        rows[index].name = wifi::kRail[index].name;
        rows[index].first = wifi::kRail[index].millivolts ? 0 : 1;
        rows[index].last = wifi::kRail[index].millivolts ? 2 : 1;
    }
    const char *verdict = vrmRead(rows, wifi::kRails, status);
    for (const VrmRead &row : rows) {
        listed += row.address != 0;
    }
    for (unsigned index = 0; index < wifi::kRails; index++) {
        const VrmRead &row = rows[index];
        const wifi::Reading read = wifi::reading(row.words);
        if (!row.done) {
            printf("tb321fu wifi: rail %.8s %.8s\n", row.name,
                   row.address || (verdict && !listed) ? "not read" : "absent");
            at += static_cast<size_t>(snprintf(text + at, sizeof(text) - at, ", %.8s none", row.name));
            continue;
        }
        whole++;
        rails.read[index] = read;
        rails.done |= 1u << index;
        rails.proven += wifi::atVoltage(wifi::kRail[index], read);
        printf("tb321fu wifi: rail %.8s %u mV on %u mode %u, at %05x words %08x %08x %08x\n", row.name,
               read.millivolts, read.on, read.mode, row.address, row.words[0], row.words[1], row.words[2]);
        at += static_cast<size_t>(snprintf(text + at, sizeof(text) - at, ", %.8s %u %u %u", row.name, read.millivolts,
                                           read.on, read.mode));
    }
    printf("tb321fu wifi: rails, %u of %u read, %u at their voltage or more, status %08x %08x, %.40s\n", whole,
           wifi::kRails, rails.proven, status[0], status[1], verdict ? verdict : "ok");
    char line[400];
    snprintf(line, sizeof(line), "wifi rails %.8s, %.40s, mV on mode%s", rails.proven ? "proven" : "unproven",
             verdict ? verdict : "ok", text);
    native_tb321fu_note(line);
    return rails;
}

static void wifiMain(void *, wait_result_t)
{
    uint32_t waited = 0;
    while (!(__atomic_load_n(&native_gpu_ladder[1], __ATOMIC_ACQUIRE) &&
             __atomic_load_n(&native_touch_settled, __ATOMIC_ACQUIRE)) && waited < kWaitMs) {
        IOSleep(100);
        waited += 100;
    }
    const uint32_t done = __atomic_load_n(&native_gpu_ladder[1], __ATOMIC_ACQUIRE), passed = native_gpu_ladder[0];
    const uint32_t settled = __atomic_load_n(&native_touch_settled, __ATOMIC_ACQUIRE);
    printf("tb321fu wifi: level %u, gpu ladder level %u done %u, touch %u, waited %u ms\n", level, passed, done, settled,
           waited);
    if (!done || passed < kCxLevel) {
        refuse("gpu ladder");
    }
    if (!settled) {
        refuse("touch");
    }
    pinsRead();
    clocksRead();
    const wifi::Rails rails = railsRead();
    if (hang && level == 1) {
        announce("hang test", 1);
        tb321fu_access_open();
        for (;;) {
            __asm__ volatile("yield");
        }
    }
    if (level == 1) {
        printf("tb321fu wifi: level 1 ended, nothing changed\n");
        thread_terminate(current_thread());
        return;
    }
    const char *verdict = wifi::linkRead(rails, level);
    if (verdict) {
        refuse(verdict);
    }
    printf("tb321fu wifi: level %u ended\n", level);
    thread_terminate(current_thread());
}

void native_tb321fu_wifi_start(void)
{
    unsigned wanted = 0;
    if (!PE_parse_boot_argn("tb321fu-wifi", &wanted, sizeof(wanted)) || !wanted) {
        return;
    }
    if (wanted > wifi::kLevels) {
        printf("tb321fu wifi: tb321fu-wifi=%u is not a level of 1 to %u\n", wanted, wifi::kLevels);
        return;
    }
    level = wanted;
    hang = PE_parse_boot_argn("tb321fu-wifi-hang", &hang, sizeof(hang)) && hang == 1;
    thread_t thread = nullptr;
    if (kernel_thread_start(wifiMain, nullptr, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        printf("tb321fu wifi: not started (%.48s)\n", "no thread");
    }
}
