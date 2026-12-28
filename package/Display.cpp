// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOService.h>
#include <IOKit/IOCatalogue.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <kern/debug.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/proc.h>

extern kmod_info_t g_kernel_kmod_info;
extern "C" void native_legacy_display_static_init(void) __asm__("__GLOBAL__sub_I_NativeLegacyDisplay.cpp");
extern "C" void native_gop_presenter_static_init(void) __asm__("__GLOBAL__sub_I_NativeGOPPresenter.cpp");
extern "C" void native_aes_static_init(void) __asm__("__GLOBAL__sub_I_NativeAES.cpp");
extern "C" void native_ethernet_static_init(void) __asm__("__GLOBAL__sub_I_Ethernet.cpp");
extern "C" void native_touch_static_init(void) __asm__("__GLOBAL__sub_I_Touch.cpp");
extern "C" IOService *native_legacy_display_allocate(void);
extern "C" bool native_software_aes_load(kern_return_t *result);
extern "C" void native_software_aes_start(void);
extern "C" bool native_ethernet_load(kern_return_t *result);
extern "C" void native_ethernet_start(void);
extern "C" bool native_touch_load(kern_return_t *result);
extern "C" void native_touch_start(uint32_t widthMm, uint32_t heightMm);
extern "C" void native_tb321fu_gpu_start(void);
extern "C" void native_tb321fu_tour_start(void);
extern "C" void native_tb321fu_copy_time(uint64_t *ticks, uint64_t *peak, int restart);
extern "C" kern_return_t OSKextLoadKextWithIdentifier(const char *identifier);
extern "C" volatile uint32_t native_legacy_formats[10];
extern "C" volatile uint64_t native_legacy_half_rows[11];
extern "C" volatile uint32_t native_legacy_refused[19];
extern "C" volatile uint64_t native_legacy_frame_waits[5], native_legacy_frame_gaps[8];
extern "C" volatile uint64_t native_legacy_half_copies[13];
extern "C" volatile uint64_t native_legacy_half_checks[13];
extern "C" volatile uint64_t native_legacy_slices[9];
extern "C" volatile uint64_t native_legacy_gpu_waits[3];
extern "C" volatile uint64_t native_legacy_slice_parts[4][5], native_legacy_slice_modes[2][3];
extern "C" unsigned native_legacy_slice_turns(void);
extern "C" unsigned native_legacy_map_keep(void);
extern "C" volatile uint64_t native_legacy_maps[12];
extern "C" volatile uint64_t native_legacy_half_first[5];
extern "C" volatile uint32_t native_legacy_half_rate;
extern "C" volatile uint64_t native_legacy_swap_timeouts;
extern "C" void native_tb321fu_tasks_cpu(int cpu, uint32_t ticks[3], uint32_t *idle_ms, uint64_t *visits);
extern "C" int native_tb321fu_tasks_copy_thread(void);
extern "C" void native_tb321fu_tasks_swap_accepted(uint32_t submitted, int known, uint32_t waiting);
extern "C" void native_tb321fu_tasks_event(int shown);
extern "C" bool native_adreno_fences(uint32_t *submitted, uint32_t *retired);
extern "C" void native_tb321fu_tasks_swap_cores(void);
extern "C" void native_tb321fu_tasks_swap_thread(int *pid, uint64_t *tid, int *state, uint32_t *hint,
                                                 uint32_t *user, uint32_t *system, int *cpu);
extern "C" void native_tb321fu_tasks_copier(int slot);
extern "C" void native_tb321fu_tasks_slice_bind(unsigned index);
extern "C" unsigned native_legacy_slice_count(void);
extern "C" void native_tb321fu_tasks_copier_report(uint64_t *tid, uint32_t *user, uint32_t *system,
                                                   uint32_t classes[4]);
extern "C" void native_tb321fu_tasks_report(void);
extern "C" void native_tb321fu_heat_report(void);
extern "C" int native_tb321fu_tasks_cores(void);
extern "C" void native_tb321fu_tasks_core(int cpu, uint32_t *mpidr, uint32_t *disabled, uint32_t *copier,
                                          uint32_t *swap);
extern "C" volatile uint32_t armcpu_core_timer[8], armcpu_core_sgi[8], armcpu_gic_boot[8];
extern "C" unsigned armcpu_stats_row(unsigned index, char *row, unsigned size);
extern "C" bool armcpu_ipi_spi_read(uint32_t core, uint32_t *state, uint64_t *route);
extern "C" bool armcpu_ipi_route_halves(uint32_t core, uint32_t words[2]);
extern "C" OSObject *native_legacy_surface_create(OSObject *, void *, OSDictionary *);
extern "C" IOReturn native_legacy_surface_allocate(OSObject *);
extern "C" IOMemoryDescriptor *native_legacy_surface_descriptor(OSObject *);
extern "C" uint64_t native_legacy_surface_width(OSObject *);
extern "C" uint64_t native_legacy_surface_height(OSObject *);
extern "C" uint64_t native_legacy_surface_stride(OSObject *);
extern "C" uint32_t native_legacy_surface_format(OSObject *);
extern "C" uint32_t native_legacy_surface_planes(OSObject *);

static const uint32_t kPanelWidthMm = 118;
static const uint32_t kPanelHeightMm = 190;
static const unsigned kClientLines = 8;
static const unsigned kBusyLeaves = 8, kBusyPerLine = 3, kBusyStanding = 3, kBusyCandidates = 8;
static const size_t kLineBytes = 244;
static const unsigned kCores = 8, kIpiSpiBase = 1008, kGicReportMs = 60000, kRouteReportMs = 840000;

static IOService *pendingDisplay;
static IORegistryEntry *unitScaleChosen;
static bool unitScaleAdded, unitRotationAdded;
static uint64_t copyTicks, copyLongest, copyPeak, lastSwap;
static uint32_t copyConversions, copyOthers;

extern "C" {
volatile uint32_t native_legacy_stage;
volatile int native_legacy_meta_status = -1;
volatile uint32_t native_legacy_init_result, native_legacy_start_result, native_legacy_probe_match;
volatile uint32_t native_legacy_parent_match, native_legacy_released, native_legacy_dt_attached;
volatile uint64_t native_legacy_object, native_legacy_nub;
volatile int native_legacy_surface_status = -1;
volatile uint32_t native_legacy_surface_found;
volatile uint64_t native_legacy_video_base, native_legacy_video_bytes;
volatile uint64_t native_legacy_gop_physical, native_legacy_gop_bytes;
volatile uint32_t native_legacy_gop_width, native_legacy_gop_height;
volatile int native_legacy_unit_scale_status = -1;
volatile uint32_t native_legacy_chosen_scale, native_legacy_chosen_rotation;
volatile uint32_t native_legacy_pm_stage, native_legacy_pm_calls, native_legacy_pm_ordinal;
volatile int native_legacy_pm_status = -1;
volatile uint32_t native_legacy_prepare_calls;
volatile uint32_t native_legacy_swap_accepted_count, native_legacy_swap_rejected_count;
volatile uint32_t native_legacy_swap_rejected_reason;
volatile uint32_t native_legacy_swap_stages[3];
volatile uint32_t native_legacy_transfer_calls;
volatile int native_legacy_transfer_status = -1;
volatile uint64_t native_legacy_copy_count, native_legacy_copy_bytes;
volatile uint64_t native_tb321fu_panel[4], native_tb321fu_copies_started;
volatile uint32_t native_legacy_retirement_calls, native_legacy_registration_calls;
volatile uint32_t native_legacy_frame_count, native_legacy_vsync_events, native_legacy_vsync_hz;
volatile uint32_t native_legacy_gpu_fallbacks;
volatile uint64_t native_legacy_rejected_surface[7];
volatile uint32_t native_legacy_client_calls, native_legacy_client_opens;
volatile int native_legacy_client_pid;
volatile uint32_t native_legacy_guard_slot;
volatile uint64_t native_legacy_guard_caller;
}

static void finishUnitScalePolicy(bool keep)
{
    if (unitScaleChosen && !keep) {
        if (unitScaleAdded) {
            unitScaleChosen->removeProperty("display-scale");
        }
        if (unitRotationAdded) {
            unitScaleChosen->removeProperty("display-rotation");
        }
    }
    OSSafeReleaseNULL(unitScaleChosen);
    unitScaleAdded = false;
    unitRotationAdded = false;
}

static bool publishOrMatchWord(IORegistryEntry *entry, const char *key, uint32_t value, bool &added)
{
    OSObject *previous = entry->getProperty(key);
    if (previous) {
        OSData *data = OSDynamicCast(OSData, previous);
        uint32_t word = 0;
        if (!data || data->getLength() != sizeof(word)) {
            return false;
        }
        memcpy(&word, data->getBytesNoCopy(), sizeof(word));
        return word == value;
    }
    OSData *data = OSData::withBytes(&value, sizeof(value));
    bool result = data && entry->setProperty(key, data);
    OSSafeReleaseNULL(data);
    added = result;
    return result;
}

static bool bootVideo(PE_Video &video)
{
    return !PE_current_console(&video) && video.v_baseAddr && video.v_width && video.v_height && video.v_depth == 32 &&
           !video.v_rotate && video.v_width <= 16384 && video.v_height <= 16384 &&
           video.v_rowBytes >= video.v_width * 4 && video.v_rowBytes <= UINT64_MAX / video.v_height;
}

static uint32_t dotsPerInch(const PE_Video &video)
{
    uint64_t across = (uint64_t)video.v_width * 254 * 2 + kPanelWidthMm * 10;
    uint64_t down = (uint64_t)video.v_height * 254 * 2 + kPanelHeightMm * 10;
    return (uint32_t)((across / (kPanelWidthMm * 20) + down / (kPanelHeightMm * 20) + 1) / 2);
}

static bool busyChild(IOService *service)
{
    bool found = false;
    OSIterator *children = service->getChildIterator(gIOServicePlane);
    if (children) {
        while (OSObject *child = children->getNextObject()) {
            IOService *candidate = OSDynamicCast(IOService, child);
            if (candidate && candidate->getBusyState()) {
                found = true;
                break;
            }
        }
        children->release();
    }
    return found;
}

static uint64_t busyLeaves(IOService **first)
{
    IORegistryIterator *iterator = IORegistryIterator::iterateOver(gIOServicePlane, kIORegistryIterateRecursively);
    if (!iterator) {
        printf("tb321fu display: busy services not listed\n");
        return 0;
    }
    char line[400];
    int at = 0;
    unsigned shown = 0;
    uint64_t set = 0;
    while (shown < kBusyLeaves) {
        OSObject *object = iterator->getNextObject();
        if (!object) {
            break;
        }
        IOService *service = OSDynamicCast(IOService, object);
        if (!service || !service->getBusyState() || busyChild(service)) {
            continue;
        }
        if (!shown) {
            service->retain();
            *first = service;
        }
        set = set * 31 + service->getRegistryEntryID();
        at += snprintf(line + at, sizeof(line) - at, "%s%.28s (%.28s) %u", at ? ", " : "", service->getName(),
                       service->getMetaClass()->getClassName(), (unsigned)service->getBusyState());
        if (++shown % kBusyPerLine == 0) {
            printf("tb321fu display: busy %s\n", line);
            at = 0;
        }
    }
    iterator->release();
    if (at) {
        printf("tb321fu display: busy %s\n", line);
    }
    return set;
}

static void busyCandidates(IOService *service)
{
    char line[kLineBytes + 2], entry[160];
    size_t at = (size_t)snprintf(line, sizeof(line), "tb321fu display: busy %.28s (%.28s) state %x, candidates",
                                 service->getName(), service->getMetaClass()->getClassName(),
                                 (unsigned)service->getState());
    bool first = true;
    unsigned shown = 0;
    SInt32 generation = 0;
    OSOrderedSet *drivers = gIOCatalogue->findDrivers(service, &generation);
    for (unsigned i = 0; drivers && shown < kBusyCandidates; i++) {
        OSDictionary *personality = OSDynamicCast(OSDictionary, drivers->getObject(i));
        if (!personality) {
            break;
        }
        if (!service->passiveMatch(personality)) {
            continue;
        }
        OSString *driver = OSDynamicCast(OSString, personality->getObject(gIOClassKey));
        OSString *bundle = OSDynamicCast(OSString, personality->getObject(gIOModuleIdentifierKey));
        OSNumber *score = OSDynamicCast(OSNumber, personality->getObject(gIOProbeScoreKey));
        size_t length = (size_t)snprintf(entry, sizeof(entry), "%.48s (%.64s) %d",
                                         driver ? driver->getCStringNoCopy() : "?",
                                         bundle ? bundle->getCStringNoCopy() : "?",
                                         score ? (int)score->unsigned32BitValue() : 0);
        if (at + 2 + length + 1 > kLineBytes) {
            printf("%s\n", line);
            at = (size_t)snprintf(line, sizeof(line), "tb321fu display: candidates+");
            first = true;
        }
        at += (size_t)snprintf(line + at, sizeof(line) - at, "%s%s", first ? " " : ", ", entry);
        first = false;
        shown++;
    }
    if (drivers) {
        drivers->release();
    }
    printf("%s%s\n", line, shown ? "" : " none");
}

static uint32_t milliseconds(uint64_t abstime)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(abstime, &ns);
    return (uint32_t)(ns / 1000000);
}

static void loadReport(void)
{
    uint32_t ticks[3] = {}, idle = 0;
    uint64_t visits = 0;
    native_tb321fu_tasks_cpu(0, ticks, &idle, &visits);
    const uint32_t now = milliseconds(mach_absolute_time());
    printf("tb321fu display: cpu %u idle %u user %u system %u, idle thread %u ms visits %llu, now %u ms, "
           "last swap %u ms, copy %u ms longest %u ms\n", 0U, ticks[0], ticks[1], ticks[2], idle,
           (unsigned long long)visits, now, milliseconds(lastSwap), milliseconds(copyTicks), milliseconds(copyLongest));
    const unsigned cores = (unsigned)native_tb321fu_tasks_cores();
    for (unsigned cpu = 0; cpu < cores && cpu < kCores; cpu++) {
        uint32_t coreTicks[3] = {}, coreIdle = 0, mpidr = 0, disabled = 0, copies = 0, swaps = 0;
        uint64_t coreVisits = 0;
        native_tb321fu_tasks_cpu((int)cpu, coreTicks, &coreIdle, &coreVisits);
        native_tb321fu_tasks_core((int)cpu, &mpidr, &disabled, &copies, &swaps);
        printf("tb321fu display: core %u mpidr %x, idle %u user %u system %u, idle thread %u ms visits %llu, timer %u "
               "ipi %u sigp disabled %u, copier %u swap %u\n", cpu, mpidr, coreTicks[0], coreTicks[1], coreTicks[2],
               coreIdle, (unsigned long long)coreVisits, armcpu_core_timer[cpu], armcpu_core_sgi[cpu], disabled, copies,
               swaps);
    }
    char row[231];
    if (armcpu_stats_row(0, row, sizeof(row))) {
        printf("tb321fu display: armcpu %s\n", row);
    }
    static bool gicShown;
    if (!gicShown && now >= kGicReportMs) {
        gicShown = true;
        const uint32_t typer = armcpu_gic_boot[3];
        printf("tb321fu display: gic typer %08x, %u lines\n", typer, ((typer & 31) + 1) * 32);
        for (uint32_t core = 0; core < kCores; core++) {
            uint32_t ipiState = 0;
            uint64_t route = 0;
            if (armcpu_ipi_spi_read(core, &ipiState, &route)) {
                printf("tb321fu display: ipi spi %u, set %u group %u edge %u enabled %u, route %llx\n",
                       kIpiSpiBase + core, ipiState & 1, (ipiState >> 1) & 1, (ipiState >> 2) & 1, (ipiState >> 3) & 1,
                       (unsigned long long)route);
            }
        }
    }
    static bool routesShown;
    if (!routesShown && now >= kRouteReportMs) {
        routesShown = true;
        for (uint32_t core = 0; core < kCores; core++) {
            uint32_t words[2] = {};
            if (armcpu_ipi_route_halves(core, words)) {
                printf("tb321fu display: ipi route %u, words %08x %08x\n", core, words[0], words[1]);
            }
        }
    }
    int pid = 0, state = 0, swapCpu = -1;
    uint64_t tid = 0;
    uint32_t hint = 0, user = 0, system = 0;
    native_tb321fu_tasks_swap_thread(&pid, &tid, &state, &hint, &user, &system, &swapCpu);
    printf("tb321fu display: swap thread pid %d tid %llu, state %d hint %u, user %u system %u ms, conversions %u "
           "other %u, cpu %d\n", pid, (unsigned long long)tid, state, hint, user, system, copyConversions, copyOthers,
           swapCpu);
    uint64_t half[11];
    for (unsigned i = 0; i < 11; i++) {
        half[i] = native_legacy_half_rows[i];
    }
    printf("tb321fu display: half rows converted %llu skipped %llu, frames %llu full %llu, hash %u ms map %u ms, "
           "last %u to %u\n", (unsigned long long)half[0], (unsigned long long)half[1], (unsigned long long)half[4],
           (unsigned long long)half[2], milliseconds(half[3]), milliseconds(half[5]), (uint32_t)(half[6] >> 32),
           (uint32_t)half[6]);
    uint64_t waits[5], gaps[8];
    for (unsigned i = 0; i < 5; i++) {
        waits[i] = native_legacy_frame_waits[i];
    }
    for (unsigned i = 0; i < 8; i++) {
        gaps[i] = native_legacy_frame_gaps[i];
    }
    printf("tb321fu display: gaps, under 17 %u 25 %u 34 %u 50 %u 67 %u 100 %u 200 %u over %u\n", (uint32_t)gaps[0],
           (uint32_t)gaps[1], (uint32_t)gaps[2], (uint32_t)gaps[3], (uint32_t)gaps[4], (uint32_t)gaps[5],
           (uint32_t)gaps[6], (uint32_t)gaps[7]);
    printf("tb321fu display: waits, frames %llu handed %llu started %llu retired %llu next %llu us\n",
           (unsigned long long)waits[0], (unsigned long long)waits[1], (unsigned long long)waits[2],
           (unsigned long long)waits[3], (unsigned long long)waits[4]);
    native_tb321fu_tasks_swap_cores();
    static bool firstShown;
    if (!firstShown && __atomic_load_n(&native_legacy_half_first[0], __ATOMIC_ACQUIRE)) {
        firstShown = true;
        printf("tb321fu display: first half swap, stride %llu allocation %llu, length %llu, %u by %u\n",
               (unsigned long long)native_legacy_half_first[0], (unsigned long long)native_legacy_half_first[1],
               (unsigned long long)native_legacy_half_first[2], (uint32_t)native_legacy_half_first[3],
               (uint32_t)native_legacy_half_first[4]);
    }
    uint64_t held[13];
    for (unsigned i = 0; i < 13; i++) {
        held[i] = native_legacy_half_copies[i];
    }
    printf("tb321fu display: held copies %llu of %llu, failed %llu dropped %llu noloop %llu cancelled %llu "
           "timeouts %llu, rate %u\n", (unsigned long long)held[1], (unsigned long long)held[0],
           (unsigned long long)held[2], (unsigned long long)held[3], (unsigned long long)held[12],
           (unsigned long long)held[4], (unsigned long long)native_legacy_swap_timeouts, native_legacy_half_rate);
    printf("tb321fu display: held waited %u ms longest %u ms, back %u ms longest %u ms, refused %llu ungated %llu\n",
           milliseconds(held[5]), milliseconds(held[6]), milliseconds(held[7]), milliseconds(held[8]),
           (unsigned long long)held[9], (unsigned long long)held[10]);
    uint64_t copier = 0;
    uint32_t copierUser = 0, copierSystem = 0, classes[4] = {};
    native_tb321fu_tasks_copier_report(&copier, &copierUser, &copierSystem, classes);
    printf("tb321fu display: copy parts, flush %u ms release %u ms, convert %u ms checks %u ms, copier tid %llu "
           "user %u system %u ms, at the slots running %u set %u port %u other %u, at hand overs %u\n",
           milliseconds(half[7]), milliseconds(half[8]), milliseconds(half[9]), milliseconds(half[10]),
           (unsigned long long)copier, copierUser, copierSystem, classes[0], classes[1], classes[2], classes[3],
           (uint32_t)held[11]);
    uint64_t slices[9], latest = 0;
    for (unsigned i = 0; i < 9; i++) {
        slices[i] = native_legacy_slices[i];
    }
    absolutetime_to_nanoseconds(slices[4], &latest);
    printf("tb321fu display: copy slices, %u a copy, copies %llu, own %u ms whole %u ms sum %u ms, latest start %u "
           "us\n",
           (uint32_t)slices[5], (unsigned long long)slices[0], milliseconds(slices[1]), milliseconds(slices[2]),
           milliseconds(slices[3]), (uint32_t)(latest / 1000));
    for (unsigned i = 0; i < slices[5] && i < 4; i++) {
        const volatile uint64_t *part = native_legacy_slice_parts[i];
        printf("tb321fu display: copy slice %u, cpu %u, flush %u hash %u convert %u checks %u ms\n", i,
               (uint32_t)part[4], milliseconds(part[0]), milliseconds(part[1]), milliseconds(part[2]),
               milliseconds(part[3]));
    }
    uint64_t maps[12];
    for (unsigned i = 0; i < 12; i++) {
        maps[i] = native_legacy_maps[i];
    }
    printf("tb321fu display: kept maps, new %llu used %llu, dropped freed %llu unused %llu idle %llu short %llu oldest "
           "%llu backing %llu uncached %llu turn %llu, most %u freed %u MB\n", (unsigned long long)maps[0],
           (unsigned long long)maps[9], (unsigned long long)maps[1], (unsigned long long)maps[2],
           (unsigned long long)maps[3], (unsigned long long)maps[4], (unsigned long long)maps[5],
           (unsigned long long)maps[6], (unsigned long long)maps[7], (unsigned long long)maps[8],
           (uint32_t)(maps[10] >> 20), (uint32_t)(maps[11] >> 20));
    printf("tb321fu display: copy cores, one %llu copies %u ms %llu rows, more %llu copies %u ms %llu rows\n",
           (unsigned long long)native_legacy_slice_modes[0][0], milliseconds(native_legacy_slice_modes[0][1]),
           (unsigned long long)native_legacy_slice_modes[0][2], (unsigned long long)native_legacy_slice_modes[1][0],
           milliseconds(native_legacy_slice_modes[1][1]), (unsigned long long)native_legacy_slice_modes[1][2]);
    if (native_legacy_swap_accepted_count) {
        uint64_t checks[13];
        checks[6] = native_legacy_half_checks[6];
        for (unsigned i = 0; i < 13; i++) {
            if (i != 6) {
                checks[i] = native_legacy_half_checks[i];
            }
        }
        printf("tb321fu display: copy fences, checked %llu behind %llu unknown %llu, most behind %llu\n",
               (unsigned long long)checks[0], (unsigned long long)checks[1], (unsigned long long)checks[2],
               (unsigned long long)checks[3]);
        uint64_t longest = 0;
        absolutetime_to_nanoseconds(native_legacy_gpu_waits[2], &longest);
        printf("tb321fu display: copy gpu waits, %llu copies %u ms, longest %u us\n",
               (unsigned long long)native_legacy_gpu_waits[0], milliseconds(native_legacy_gpu_waits[1]),
               (uint32_t)(longest / 1000));
        unsigned rowChecks = 0;
        PE_parse_boot_argn("fb-half-checks", &rowChecks, sizeof(rowChecks));
        if (rowChecks != 1) {
            printf("tb321fu display: copy rows, off\n");
            printf("tb321fu display: copy band, off\n");
        } else {
            printf("tb321fu display: copy rows, moved %llu of %llu in %llu copies, skipped moved %llu of %llu\n",
                   (unsigned long long)checks[5], (unsigned long long)checks[4], (unsigned long long)checks[6],
                   (unsigned long long)checks[8], (unsigned long long)checks[7]);
            printf("tb321fu display: copy skips, after the fence moved %llu of %llu, last slice %u row %d\n",
                   (unsigned long long)slices[7], (unsigned long long)slices[6], (uint32_t)(slices[8] & 0xff),
                   (int)(slices[8] >> 8) - 1);
            static const char *const kinds[4] = {"none", "behind", "not", "unknown"};
            const uint64_t band = checks[12];
            printf("tb321fu display: copy band, moved copies behind %llu not %llu unknown %llu, last rows %u to %u at "
                   "%llu ms, %.7s\n", (unsigned long long)checks[9], (unsigned long long)checks[10],
                   (unsigned long long)checks[11], (uint32_t)((band >> 13) & 0x1fff), (uint32_t)(band & 0x1fff),
                   (unsigned long long)(band >> 28), kinds[(band >> 26) & 3]);
        }
    }
    native_tb321fu_tasks_report();
    native_tb321fu_heat_report();
}

static void swapReport(void *, wait_result_t)
{
    uint64_t busySet = 0;
    unsigned standing = 0;
    bool candidatesShown = false;
    for (;;) {
        IOSleep(10000);
        const volatile uint32_t *formats = native_legacy_formats;
        printf("tb321fu display: swaps %u accepted %u rejected, bgra %u compressed %u half %u refused %u (%08x), "
               "cpu %u/%u, copies %llu, retired %u, clients %u\n",
               native_legacy_swap_accepted_count, native_legacy_swap_rejected_count, formats[0], formats[1], formats[2],
               formats[3], formats[4], formats[8], formats[9], native_legacy_copy_count,
               native_legacy_retirement_calls, native_legacy_client_opens);
        IOService *root = IOService::getServiceRoot();
        UInt32 busy = root ? root->getBusyState() : 0;
        if (!root) {
            printf("tb321fu display: IOKit busy ?\n");
        } else {
            printf("tb321fu display: IOKit busy %u\n", (unsigned)busy);
        }
        loadReport();
        if (busy) {
            IOService *first = nullptr;
            uint64_t set = busyLeaves(&first);
            standing = set == busySet ? standing + 1 : 1;
            busySet = set;
            if (first && !candidatesShown && standing == kBusyStanding) {
                candidatesShown = true;
                busyCandidates(first);
            }
            if (first) {
                first->release();
            }
        } else {
            standing = 0;
        }
    }
}

static void startSwapReport(void)
{
    thread_t thread = nullptr;
    if (kernel_thread_start(swapReport, nullptr, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        printf("tb321fu display: swap report thread refused\n");
    }
}

extern "C" {

__attribute__((noinline)) void native_legacy_display_checkpoint(void)
{
    if (native_legacy_stage == 10) {
        return;
    }
    printf("tb321fu display: not published, stage %u meta %d init %u surface %d/%u probe %u start %u dt %u scale %d\n",
           native_legacy_stage, native_legacy_meta_status, native_legacy_init_result, native_legacy_surface_status,
           native_legacy_surface_found, native_legacy_probe_match, native_legacy_start_result,
           native_legacy_dt_attached, native_legacy_unit_scale_status);
}

bool native_legacy_prepare_scanout(void)
{
    __atomic_fetch_add(&native_legacy_prepare_calls, 1, __ATOMIC_RELAXED);
    return true;
}

void native_legacy_pm_observed(unsigned stage, IOReturn status, unsigned long ordinal)
{
    native_legacy_pm_stage = stage;
    native_legacy_pm_status = status;
    native_legacy_pm_ordinal = (uint32_t)ordinal;
    __atomic_fetch_add(&native_legacy_pm_calls, 1, __ATOMIC_RELAXED);
}

void native_legacy_surface_rejected(uint64_t width, uint64_t height, uint32_t format, uint32_t planes, uint64_t stride,
                                    uint64_t allocation, uint64_t bytes)
{
    native_legacy_rejected_surface[0] = width;
    native_legacy_rejected_surface[1] = height;
    native_legacy_rejected_surface[2] = format;
    native_legacy_rejected_surface[3] = planes;
    native_legacy_rejected_surface[4] = stride;
    native_legacy_rejected_surface[5] = allocation;
    native_legacy_rejected_surface[6] = bytes;
}

void native_legacy_frame_observed(unsigned kind, uint64_t count, uint64_t minx, uint64_t miny, uint64_t maxx,
                                  uint64_t maxy)
{
    __atomic_fetch_add(&native_legacy_frame_count, 1, __ATOMIC_RELAXED);
}

void native_legacy_frame_colors_observed(const uint32_t *colors, const uint64_t *counts, uint64_t other)
{
}

void native_legacy_swap_stage(unsigned stage)
{
    if (stage < 3) {
        __atomic_fetch_add(&native_legacy_swap_stages[stage], 1, __ATOMIC_RELAXED);
    }
}

void native_legacy_vsync_observed(unsigned event, unsigned hz)
{
    __atomic_fetch_add(&native_legacy_vsync_events, 1, __ATOMIC_RELAXED);
    native_legacy_vsync_hz = hz;
    if (event == 1) {
        native_tb321fu_tasks_event(0);
    }
}

void native_legacy_swap_validation_observed(bool accepted, unsigned reason, const void *request, const void *surface)
{
    if (accepted) {
        native_legacy_swap_stage(0);
        __atomic_fetch_add(&native_legacy_swap_accepted_count, 1, __ATOMIC_RELAXED);
        lastSwap = mach_absolute_time();
        uint32_t submitted = 0, retired = 0;
        const bool known = native_adreno_fences(&submitted, &retired);
        const uint32_t waiting = native_legacy_swap_accepted_count - 1 - native_legacy_retirement_calls;
        native_tb321fu_tasks_swap_accepted(submitted, known, waiting);
    } else {
        __atomic_fetch_add(&native_legacy_swap_rejected_count, 1, __ATOMIC_RELAXED);
        native_legacy_swap_rejected_reason = reason;
        static uint32_t refusedShown;
        if (native_legacy_refused[0] != refusedShown) {
            uint32_t kept[19];
            for (unsigned i = 0; i < 19; i++) {
                kept[i] = native_legacy_refused[i];
            }
            refusedShown = kept[0];
            printf("tb321fu display: refused swap %u, reason %u, rects %u %u %u %u and %u %u %u %u, size %u by %u, "
                   "surface %u by %u format %08x planes %u, options %x %x %x\n", native_legacy_swap_rejected_count,
                   kept[1], kept[2], kept[3], kept[4], kept[5], kept[6], kept[7], kept[8], kept[9], kept[10], kept[11],
                   kept[12], kept[13], kept[14], kept[15], kept[16], kept[17], kept[18]);
        }
    }
}

void native_legacy_copy_timing_observed(uint64_t ticks, uint64_t bytes)
{
    __atomic_fetch_add(&native_legacy_copy_count, 1, __ATOMIC_RELAXED);
    native_legacy_copy_bytes = bytes;
    __atomic_fetch_add(&copyTicks, ticks, __ATOMIC_RELAXED);
    if (ticks > copyLongest) {
        copyLongest = ticks;
    }
    if (ticks > copyPeak) {
        copyPeak = ticks;
    }
    if (native_tb321fu_tasks_copy_thread()) {
        __atomic_fetch_add(&copyConversions, 1, __ATOMIC_RELAXED);
    } else {
        __atomic_fetch_add(&copyOthers, 1, __ATOMIC_RELAXED);
    }
}

void native_tb321fu_copy_time(uint64_t *ticks, uint64_t *peak, int restart)
{
    *ticks = copyTicks;
    *peak = copyPeak;
    if (restart) {
        copyPeak = 0;
    }
}

void native_legacy_held_observed(unsigned event, int status)
{
    if (event == 0) {
        printf("tb321fu display: copier start %d, rate %u\n", status, native_legacy_half_rate);
    } else if (event == 1 || event == 2) {
        __atomic_fetch_add(&native_tb321fu_copies_started, 1, __ATOMIC_RELAXED);
        native_tb321fu_tasks_copier(event == 1);
    } else if (event == 3) {
        printf("tb321fu display: copier hand back with no work loop, copy %llu\n",
               (unsigned long long)(unsigned)status);
    }
}

unsigned native_legacy_slice_count(void)
{
    unsigned smp = 0, count = 1;
    if (!PE_parse_boot_argn("smp", &smp, sizeof(smp)) || !smp) {
        return 1;
    }
    PE_parse_boot_argn("fb-half-slices", &count, sizeof(count));
    return count < 1 ? 1 : count > 4 ? 4 : count;
}

unsigned native_legacy_slice_turns(void)
{
    unsigned turns = 0;
    return PE_parse_boot_argn("fb-half-turns", &turns, sizeof(turns)) && turns == 1;
}

unsigned native_legacy_map_keep(void)
{
    unsigned keep = 1;
    PE_parse_boot_argn("fb-half-keep", &keep, sizeof(keep));
    return keep > 2 ? 1 : keep;
}

void native_legacy_slice_bind(unsigned index)
{
    native_tb321fu_tasks_slice_bind(index);
}

void native_legacy_gpu_wait_late(uint32_t fence, uint32_t state, uint32_t submitted, uint32_t retired,
                                 unsigned seconds)
{
    if (seconds & (seconds - 1)) {
        return;
    }
    printf("tb321fu display: the copy waits %u s for the gpu, state %u fence %u submitted %u retired %u\n", seconds,
           state, fence, submitted, retired);
}

void native_legacy_slice_late(unsigned left, unsigned seconds)
{
    if (seconds == 1) {
        printf("tb321fu display: copy helpers silent for 1 s, %u left\n", left);
    } else if (seconds >= 4) {
        panic("tb321fu display: copy helpers silent for %u s, %u left", seconds, left);
    }
}

void native_legacy_transfer_observed(IOReturn status, const void *request, uint64_t bytes)
{
    __atomic_fetch_add(&native_legacy_transfer_calls, 1, __ATOMIC_RELAXED);
    if (status == kIOReturnSuccess) {
        native_legacy_swap_stage(2);
        native_tb321fu_tasks_event(1);
    }
    native_legacy_transfer_status = status;
}

bool native_legacy_gpu_offer(void *display, IOMemoryDescriptor *memory, uint64_t stride, uint32_t width,
                             uint32_t height, uint32_t format)
{
    return false;
}

void native_legacy_gpu_fallback_observed(int status)
{
    __atomic_fetch_add(&native_legacy_gpu_fallbacks, 1, __ATOMIC_RELAXED);
}

void native_legacy_retirement_observed(IOService *display)
{
    __atomic_fetch_add(&native_legacy_retirement_calls, 1, __ATOMIC_RELAXED);
}

void native_legacy_registration_observed(IOService *display)
{
    const uint32_t call = __atomic_add_fetch(&native_legacy_registration_calls, 1, __ATOMIC_RELAXED);
    printf("tb321fu display: NativeLegacyDisplay registered, call %u\n", call);
}

void native_legacy_client_enter(task_t task, uint32_t type)
{
    __atomic_fetch_add(&native_legacy_client_calls, 1, __ATOMIC_RELAXED);
    native_legacy_client_pid = task ? proc_pid((proc_t)get_bsdtask_info(task)) : 0;
}

void native_legacy_client_observed(IOReturn status, IOUserClient *client)
{
    if (client && status == kIOReturnSuccess) {
        __atomic_fetch_add(&native_legacy_client_opens, 1, __ATOMIC_RELAXED);
    }
    if (native_legacy_client_calls <= kClientLines) {
        printf("tb321fu display: user client %.64s for pid %d, status %#x\n",
               client ? client->getMetaClass()->getClassName() : "none", native_legacy_client_pid, status);
    }
}

static void panelMapReport(IOMemoryMap *mapping)
{
    const uintptr_t address = (uintptr_t)mapping->getVirtualAddress();
    (void)*(const volatile uint32_t *)address;
    uint64_t masks, par;
    __asm__ volatile("mrs %0, daif\n\tmsr daifset, #3\n\tat s1e1r, %2\n\tisb\n\tmrs %1, par_el1\n\tmsr daif, %0"
                     : "=&r"(masks), "=&r"(par) : "r"(address) : "memory");
    printf("tb321fu display: panel map, par %llx, attribute %02x\n", (unsigned long long)par, (uint32_t)(par >> 56));
}

__attribute__((noinline)) bool native_legacy_gop_mapping_observed(IOService *object, IOMemoryMap *mapping,
                                                                  uint32_t width, uint32_t height)
{
    if ((uintptr_t)object != native_legacy_object) {
        panic("NativeLegacyDisplay: wrong mapping owner");
    }
    native_legacy_gop_physical = mapping->getPhysicalAddress();
    native_legacy_gop_bytes = mapping->getLength();
    native_legacy_gop_width = width;
    native_legacy_gop_height = height;
    panelMapReport(mapping);
    native_tb321fu_panel[1] = width;
    native_tb321fu_panel[2] = height;
    native_tb321fu_panel[3] = height ? mapping->getLength() / height : 0;
    __atomic_store_n(&native_tb321fu_panel[0], mapping->getVirtualAddress(), __ATOMIC_RELEASE);
    unsigned enabled = 0;
    PE_parse_boot_argn("offline-legacy-unit-scale", &enabled, sizeof(enabled));
    if (!enabled) {
        return true;
    }
    native_legacy_unit_scale_status = 1;
    unsigned phase = 0;
    PE_parse_boot_argn("offline-legacy-phase", &phase, sizeof(phase));
    PE_Video video = {};
    if (enabled > 3 || phase != 4 || unitScaleChosen || PE_current_console(&video) || video.v_width != width ||
        video.v_height != height || video.v_rotate || mapping->getPhysicalAddress() != video.v_baseAddr) {
        return false;
    }
    unitScaleChosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
    if (!unitScaleChosen || !publishOrMatchWord(unitScaleChosen, "display-scale", enabled, unitScaleAdded) ||
        !publishOrMatchWord(unitScaleChosen, "display-rotation", video.v_rotate, unitRotationAdded)) {
        finishUnitScalePolicy(false);
        return false;
    }
    OSData *scale = OSDynamicCast(OSData, unitScaleChosen->getProperty("display-scale"));
    OSData *rotation = OSDynamicCast(OSData, unitScaleChosen->getProperty("display-rotation"));
    uint32_t actualScale = 0, actualRotation = 0;
    if (!scale || !rotation || scale->getLength() != 4 || rotation->getLength() != 4) {
        finishUnitScalePolicy(false);
        return false;
    }
    memcpy(&actualScale, scale->getBytesNoCopy(), 4);
    memcpy(&actualRotation, rotation->getBytesNoCopy(), 4);
    native_legacy_chosen_scale = actualScale;
    native_legacy_chosen_rotation = actualRotation;
    native_legacy_unit_scale_status = actualScale == enabled && actualRotation == video.v_rotate ? 0 : 2;
    printf("tb321fu display: GOP mapping %#llx+%#llx %ux%u, display-scale %u rotation %u, status %d\n",
           native_legacy_gop_physical, native_legacy_gop_bytes, width, height, actualScale, actualRotation,
           native_legacy_unit_scale_status);
    if (native_legacy_unit_scale_status) {
        finishUnitScalePolicy(false);
        return false;
    }
    return true;
}

__attribute__((noreturn, noinline)) void native_legacy_backend_guard(unsigned slot, void *object, void *caller)
{
    native_legacy_guard_slot = slot;
    native_legacy_guard_caller = (uintptr_t)caller;
    panic("NativeLegacyDisplay: leaf=%u caller=%llx stage=%u PM=%u swaps=%u/%u copy=%08x retire=%u", slot,
          (uint64_t)(uintptr_t)caller, native_legacy_stage, native_legacy_pm_stage, native_legacy_swap_accepted_count,
          native_legacy_swap_rejected_count, (unsigned)native_legacy_transfer_status, native_legacy_retirement_calls);
}

OSObject *native_legacy_default_surface_create(OSObject *root, uint32_t width, uint32_t height)
{
    if (!root || !width || !height || width > 16384 || height > 16384) {
        return nullptr;
    }
    const uint64_t stride = ((uint64_t)width * 4 + 127) & ~(uint64_t)127;
    const uint64_t bytes = (stride * height + 4095) & ~(uint64_t)4095;
    OSDictionary *properties = OSDictionary::withCapacity(6);
    if (!properties) {
        return nullptr;
    }
    const char *keys[] = {"IOSurfaceWidth", "IOSurfaceHeight", "IOSurfaceBytesPerRow", "IOSurfaceBytesPerElement",
                          "IOSurfacePixelFormat", "IOSurfaceAllocSize"};
    const uint64_t values[] = {width, height, stride, 4, 0x42475241, bytes};
    bool valid = true;
    for (unsigned i = 0; i < 6 && valid; ++i) {
        OSNumber *number = OSNumber::withNumber(values[i], 64);
        valid = number && properties->setObject(keys[i], number);
        OSSafeReleaseNULL(number);
    }
    OSObject *surface = valid ? native_legacy_surface_create(root, nullptr, properties) : nullptr;
    properties->release();
    if (!surface) {
        printf("tb321fu display: default surface %ux%u refused\n", width, height);
        return nullptr;
    }
    IOReturn status = native_legacy_surface_allocate(surface);
    IOMemoryDescriptor *memory = native_legacy_surface_descriptor(surface);
    valid = status == kIOReturnSuccess && memory && memory->getLength() >= bytes &&
            native_legacy_surface_width(surface) == width && native_legacy_surface_height(surface) == height &&
            native_legacy_surface_stride(surface) == stride && native_legacy_surface_format(surface) == 0x42475241 &&
            native_legacy_surface_planes(surface) == 0;
    printf("tb321fu display: default surface %ux%u stride %llu bytes %llu, status %#x valid %u\n", width, height,
           stride, bytes, status, valid);
    if (!valid) {
        surface->release();
        return nullptr;
    }
    return surface;
}

uint64_t native_legacy_surface_allocation(OSObject *surface)
{
    IOMemoryDescriptor *memory = native_legacy_surface_descriptor(surface);
    return memory ? memory->getLength() : 0;
}

void native_legacy_display_probe(void)
{
    if (native_legacy_stage) {
        return;
    }
    native_legacy_stage = 1;
    kern_return_t crypto = KERN_SUCCESS, network = KERN_SUCCESS, hid = KERN_SUCCESS;
    bool aes = native_software_aes_load(&crypto);
    bool net = native_ethernet_load(&network);
    bool touch = native_touch_load(&hid);
    printf("tb321fu display: metaclass registration starts\n");
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) {
        printf("tb321fu display: metaclass registration refused\n");
        native_legacy_display_checkpoint();
        return;
    }
    native_legacy_display_static_init();
    native_gop_presenter_static_init();
    if (__builtin_expect(aes, 1)) {
        native_aes_static_init();
    }
    if (__builtin_expect(net, 1)) {
        native_ethernet_static_init();
    }
    if (__builtin_expect(touch, 1)) {
        native_touch_static_init();
    }
    native_legacy_meta_status = OSMetaClass::postModLoad(handle);
    printf("tb321fu display: metaclass NativeLegacyDisplay, status %d, IOCryptoAcceleratorFamily load %#x, "
           "IONetworkingFamily load %#x\n", native_legacy_meta_status, crypto, network);
    if (native_legacy_meta_status) {
        native_legacy_display_checkpoint();
        return;
    }
    PE_Video video = {};
    native_legacy_stage = 2;
    if (!bootVideo(video)) {
        printf("tb321fu display: boot video %#lx %lux%lu depth %lu rowbytes %lu refused\n", video.v_baseAddr,
               video.v_width, video.v_height, video.v_depth, video.v_rowBytes);
        native_legacy_display_checkpoint();
        return;
    }
    IOService *display = native_legacy_display_allocate();
    native_legacy_object = (uintptr_t)display;
    if (!display) {
        printf("tb321fu display: NativeLegacyDisplay allocation refused\n");
        native_legacy_display_checkpoint();
        return;
    }
    native_legacy_parent_match = display->metaCast("IOMobileFramebufferLegacy") &&
                                 display->metaCast("IOMobileFramebuffer") && display->metaCast("IOService");
    native_legacy_stage = 3;
    native_legacy_init_result = display->init();
    unsigned phase = 0;
    PE_parse_boot_argn("offline-legacy-phase", &phase, sizeof(phase));
    printf("tb321fu display: NativeLegacyDisplay allocated, parent %u, init %u, phase %u\n", native_legacy_parent_match,
           native_legacy_init_result, phase);
    if (native_legacy_init_result && phase == 4) {
        pendingDisplay = display;
        return;
    }
    native_legacy_stage = 7;
    display->release();
    native_legacy_released = 1;
    native_legacy_stage = 8;
    native_legacy_display_checkpoint();
}

void native_legacy_display_late_probe(void)
{
    native_tb321fu_gpu_start();
    native_touch_start(kPanelWidthMm, kPanelHeightMm);
    native_tb321fu_tour_start();
    if (!native_legacy_meta_status) {
        native_software_aes_start();
        native_ethernet_start();
        startSwapReport();
    }
    IOService *display = pendingDisplay;
    if (!display) {
        native_legacy_display_checkpoint();
        return;
    }
    pendingDisplay = nullptr;
    native_legacy_surface_status = OSKextLoadKextWithIdentifier("com.apple.iokit.IOSurface");
    OSDictionary *matching = OSDictionary::withCapacity(1);
    const OSObject *names[] = {OSString::withCString("IOCoreSurfaceRoot"), OSString::withCString("IOSurfaceRoot")};
    OSArray *list = names[0] && names[1] ? OSArray::withObjects(names, 2) : nullptr;
    if (!matching || !list || !matching->setObject(gIONameMatchKey, list)) {
        OSSafeReleaseNULL(matching);
    }
    OSSafeReleaseNULL(list);
    for (const OSObject *name : names) {
        if (name) {
            name->release();
        }
    }
    IOService *surface = matching ? IOService::waitForMatchingService(matching, 5000000000ULL) : nullptr;
    native_legacy_surface_found = surface != nullptr;
    OSSafeReleaseNULL(surface);
    OSSafeReleaseNULL(matching);
    printf("tb321fu display: IOSurface load %d, IOSurfaceRoot %s\n", native_legacy_surface_status,
           native_legacy_surface_found ? "found" : "not found in 5 s");
    PE_Video video = {};
    if (!native_legacy_surface_status && native_legacy_surface_found && bootVideo(video)) {
        native_legacy_video_base = video.v_baseAddr;
        native_legacy_video_bytes = video.v_rowBytes * video.v_height;
        native_legacy_stage = 4;
        IOService *nub = new IOService;
        native_legacy_nub = (uintptr_t)nub;
        bool nubAttached = false, nubStarted = false, attached = false, started = false, dtAttached = false;
        IORegistryEntry *armIO = nullptr;
        IOService *parent = IOService::getResourceService();
        IODeviceMemory *memory = IODeviceMemory::withRange(video.v_baseAddr, native_legacy_video_bytes);
        OSArray *ranges = OSArray::withCapacity(1);
        if (nub && memory && ranges && parent && nub->init()) {
            ranges->setObject(memory);
            nub->setDeviceMemory(ranges);
            OSSafeReleaseNULL(ranges);
            OSSafeReleaseNULL(memory);
            nub->setName("NativeGOPFramebuffer");
            uint32_t pitch = dotsPerInch(video);
            OSData *data = OSData::withBytes(&pitch, sizeof(pitch));
            if (data) {
                nub->setProperty("dot-pitch", data);
                data->release();
            }
            nubAttached = nub->attach(parent);
            if (nubAttached) {
                nubStarted = nub->start(parent);
            }
            printf("tb321fu display: nub NativeGOPFramebuffer %#llx+%#llx dot-pitch %u, attach %u start %u\n",
                   native_legacy_video_base, native_legacy_video_bytes, pitch, nubAttached, nubStarted);
            if (nubStarted) {
                armIO = IORegistryEntry::fromPath("/arm-io", gIODTPlane);
                const char type[] = "display-subsystem";
                OSData *kind = OSData::withBytes(type, sizeof(type));
                if (armIO && kind && nub->setProperty("device_type", kind)) {
                    nub->setName("gop-display", gIODTPlane);
                    dtAttached = nub->attachToParent(armIO, gIODTPlane);
                }
                OSSafeReleaseNULL(kind);
                native_legacy_dt_attached = dtAttached;
                SInt32 score = 0;
                native_legacy_probe_match = dtAttached && display->probe(nub, &score) == display;
                if (native_legacy_probe_match) {
                    attached = display->attach(nub);
                }
                printf("tb321fu display: gop-display under /arm-io %u, probe %u, attach %u\n", dtAttached,
                       native_legacy_probe_match, attached);
                if (attached) {
                    native_legacy_stage = 5;
                    started = display->start(nub);
                    native_legacy_start_result = started;
                }
                printf("tb321fu display: NativeLegacyDisplay start %u\n", started);
                if (started) {
                    native_legacy_stage = 10;
                    finishUnitScalePolicy(true);
                    OSSafeReleaseNULL(armIO);
                    return;
                }
            }
        }
        native_legacy_stage = 6;
        __atomic_store_n(&native_tb321fu_panel[0], 0, __ATOMIC_RELEASE);
        finishUnitScalePolicy(false);
        if (attached) {
            display->detach(nub);
        }
        if (dtAttached) {
            nub->detachFromParent(armIO, gIODTPlane);
        }
        if (nubStarted) {
            nub->stop(parent);
        }
        if (nubAttached) {
            nub->detach(parent);
        }
        OSSafeReleaseNULL(ranges);
        OSSafeReleaseNULL(memory);
        OSSafeReleaseNULL(nub);
        OSSafeReleaseNULL(armIO);
    }
    native_legacy_stage = 7;
    display->release();
    native_legacy_released = 1;
    native_legacy_stage = 8;
    native_legacy_display_checkpoint();
}

}
