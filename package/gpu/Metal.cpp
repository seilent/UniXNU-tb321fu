// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include "AdrenoPM4.h"
#include "Gpu.h"
#include "NativeAdrenoABI.h"
#include "NativeAdrenoGpuContext.h"
#include "NativeAdrenoSubmit.h"
#include "NativeAdrenoTimer.h"

using namespace tb321fu;

extern kmod_info_t g_kernel_kmod_info;
extern "C" kern_return_t OSKextLoadKextWithIdentifier(const char *identifier);
extern "C" void native_adreno_accelerator_static_init(void) __asm__("__GLOBAL__sub_I_NativeAdrenoAccelerator.cpp");
extern "C" IOService *native_adreno_accelerator_allocate(void);
extern "C" unsigned native_adreno_accelerator_instance_size(void);
extern "C" IOReturn native_adreno_publish(NativeAdrenoVm *, NativeAdrenoSubmit *, NativeAdrenoRing *,
                                         const NativeAdrenoRingClock *, const NativeAdrenoTimer *,
                                         const NativeAdrenoAbiDeviceInfo *, uint32_t, uint32_t);
extern "C" void native_adreno_set_restart(NativeAdrenoRestart restart, void *cookie);
extern "C" void native_adreno_gpu_interrupt(uint32_t status);
extern "C" uint32_t native_adreno_publish_stats(uint32_t *closed);
extern "C" bool native_adreno_fences(uint32_t *submitted, uint32_t *retired);
extern "C" IOReturn armcpu_spi_attach(uint32_t intid, bool edge, void (*handler)(void *), void *context,
                                      uint32_t *readback, uint64_t *router);
extern "C" IOReturn armcpu_spi_mask(uint32_t intid, bool masked);
extern "C" uint64_t gPhysBase, gPhysSize;
extern "C" unsigned int vm_page_free_count, vm_page_free_target, vm_page_wire_count, vm_page_speculative_count;
extern "C" unsigned int vm_page_pageable_external_count, vm_page_pageable_internal_count;
extern "C" uint32_t c_segment_pages_compressed;

extern "C" {
struct NativeAdrenoMetalDiag {
    uint32_t opens, busy, bad, closes, reports, property_reads, foreign_opens, foreign_type, name_reads, calls,
        last_selector, last_status, ext_entries, ext_selector, ext_status, ext_in, ext_out, tunnel_calls, probes,
        sel_bits[8], mb_maps, mb_calls, marks_total, marks[16], chk_macf, chk_res, chk_type, type_pass_lo,
        type_pass_hi, attach_status, inflight, inflight_since_calls, forced_unmaps;
    char opener[3][17];
    char reader[3][17];
    char name_reader[17];
    char starter[3][17];
    char report[64];
    char report2[64];
    uint32_t grants;
};
struct NativeAdrenoOpenRecord {
    char name[20];
    uint32_t type, macf, res, attach, foreign;
};
extern struct NativeAdrenoMetalDiag native_adreno_metal_diag;
extern struct NativeAdrenoOpenRecord native_adreno_open_log[8];
extern volatile uint32_t native_adreno_open_log_count;
extern volatile uint32_t native_adreno_cp_aperture[4], native_adreno_cp_check[6], native_adreno_cp_image[22];
extern volatile uint32_t native_adreno_owned_coherent, native_adreno_io_coherent;
extern volatile uint64_t native_adreno_fence_wake[8];
extern volatile uint32_t native_adreno_recovery[8], native_adreno_recovery_fault[5];
extern volatile uint32_t native_adreno_client_stats[5][6], native_adreno_client_bytes[5][2];
extern volatile uint32_t native_adreno_client_calls[8][9], native_adreno_client_unrecorded;
extern volatile uint64_t native_adreno_client_slots[8][4][2];
extern char native_adreno_client_names[8][20];
extern volatile uint64_t native_adreno_import_diag[10];
extern volatile uint32_t native_adreno_import_memory[4], native_adreno_import_owners[24][4];
extern volatile uint64_t native_adreno_hang_watch[4], native_adreno_hung_job[8];
extern volatile uint32_t native_adreno_stall[2 + NativeAdrenoRingStallWords], native_adreno_stall_ring[10];
extern volatile uint32_t native_adreno_stall_mem[4 + 3 * 17 + 4], native_adreno_stall_find[14];
extern volatile uint32_t native_adreno_stall_br_ib2[17];
extern volatile uint64_t native_adreno_owner_time[4];
volatile uint32_t native_gpu_dcvs[15];
}

static const uint32_t kGpuIntid = 332, kIntMask = 0x33d283c2, kFatal = 0x33c002c2, kRIntClear = 0x37, kStorm = 10000;
static const uint32_t kMaskAllOnes = 2, kMaskStorm = 3, kAcceleratorBytes = 136, kCpChecks = 5;
static const uint64_t kCoherenceIova = 0x18000000;
static const uint32_t kRIb1Base = 0x928, kRIb1Rem = 0x92a, kRIb2Base = 0x92b, kRIb2Rem = 0x92d, kRBvRptr = 0xa66;
static const uint32_t kRRoqIb1 = 0x93a, kRRoqIb2 = 0x93b, kRRoqAvail1 = 0x949, kRRoqAvail2 = 0x94a, kRPerfCp0 = 0x300;
static const uint32_t kRAlwaysOn = 0x980, kPowerXoclk0 = 0x14110, kStallRptr = 10, kRingWords = GpuRingBytes / 4;
static const uint32_t kRbbmSamples = 32, kRbbmBlocks = 0x003ffff8, kRbbmCp = 0x00c00007, kRbbmCxAhb = 0x1;

static NativeAdrenoSubmit submitter;
static NativeAdrenoTimer cpTimer;
static NativeAdrenoMemory coherenceMemory[2], importMemory[2];
static IOBufferMemoryDescriptor *importBacking[2];
static IOService *accelerator;
static NativeAdrenoAbiDeviceInfo deviceInfo = {0x43051401, 0x300000, 0x1000000, 0x1fffffffff000ull,
                                               GpuClientVaStart, (1ull << kCpInputBits) - GpuClientVaStart, 16, 6, 1,
                                               4, NativeAdrenoDeviceClientIova, 0};
static volatile uint32_t irqStreak, irqFatal, irqCp, irqProtect, irqHw, irqRbbm, irqMasked, faultCalls;

static uint64_t ringNow(void *)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000;
}

static int ringIdle(void *)
{
    IODelay(100);
    return 0;
}

static int timeRead(void *, uint32_t reg, uint32_t *value)
{
    *value = gpuRead(reg);
    return 0;
}

static const NativeAdrenoRingClock kClock = {nullptr, ringNow, ringIdle};
static const NativeAdrenoTimeIo kTimeIo = {nullptr, timeRead};

static void spiMask(uint32_t cause)
{
    irqMasked = cause;
    armcpu_spi_mask(kGpuIntid, true);
}

static void gpuInterrupt(void *)
{
    uint32_t status = gpuRead(kRIntStatus);
    if (status == UINT32_MAX) {
        spiMask(kMaskAllOnes);
        return;
    }
    status &= kIntMask;
    if (!status) {
        if (__atomic_add_fetch(&irqStreak, 1u, __ATOMIC_RELAXED) > kStorm) {
            gpuWrite(kRIntMask, 0);
            spiMask(kMaskStorm);
        }
        return;
    }
    __atomic_store_n(&irqStreak, 0u, __ATOMIC_RELAXED);
    if (status & kFatal) {
        irqCp = gpuRead(kRCpInterrupt);
        irqProtect = gpuRead(kRProtectStatus);
        irqHw = gpuRead(kRHwFault);
        irqRbbm = gpuRead(kRStatus);
        __atomic_store_n(&irqFatal, status, __ATOMIC_RELEASE);
        gpuWrite(kRIntMask, kIntMask & ~kFatal);
    }
    gpuWrite(kRIntClear, status);
    barrier();
    native_adreno_gpu_interrupt(status);
}

static void wordLine(char *line, size_t size, int used, const volatile uint32_t *words, unsigned count)
{
    for (unsigned index = 0; index < count && used > 0 && static_cast<size_t>(used) < size; index++) {
        used += snprintf(line + used, size - static_cast<size_t>(used), " %08x", words[index]);
    }
    printf("%s\n", line);
}

static void hungJobLine(void)
{
    const volatile uint64_t *job = native_adreno_hung_job;
    const uint32_t pid = static_cast<uint32_t>(job[1]);
    char name[sizeof(native_adreno_client_names[0])] = "none";
    for (unsigned i = 0; job[7] && i < 8; i++) {
        if (native_adreno_client_calls[i][0] == pid + 1) {
            memcpy(name, native_adreno_client_names[i], sizeof(name));
            name[sizeof(name) - 1] = '\0';
            break;
        }
    }
    printf("tb321fu gpu: metal hung job, fence %u, pid %d %.16s, age %llu ms run %llu ms, ib %u bytes, ibs %u, "
           "context %u, replays %u\n", static_cast<uint32_t>(job[0]), static_cast<int>(pid), name,
           static_cast<unsigned long long>(job[5] > job[2] ? (job[5] - job[2]) / 1000 : 0),
           static_cast<unsigned long long>(job[5] > job[6] ? (job[5] - job[6]) / 1000 : 0),
           static_cast<uint32_t>(job[3]), static_cast<uint32_t>(job[3] >> 32) / 4, static_cast<uint32_t>(job[4]),
           static_cast<uint32_t>(job[4] >> 32));
}

static IOReturn restartHook(void *, NativeAdrenoRing *, uint32_t hung)
{
    char rptr[12] = "none", wptr[12] = "none", line[256];
    faultCalls = faultCalls + 1;
    const bool gxOn = !(mmioRead(gmu.core, kSptprac) & kGxOff);
    if (gxOn) {
        snprintf(rptr, sizeof(rptr), "%08x", gpuRead(kRRbRptr));
        snprintf(wptr, sizeof(wptr), "%08x", gpuRead(kRRbWptr));
    }
    const uint32_t fatal = __atomic_load_n(&irqFatal, __ATOMIC_ACQUIRE);
    printf("tb321fu gpu: metal fault, fence %u, fsr %08x far %08x%08x fsynr %08x, irq %08x cp %08x protect %08x "
           "hw %08x rbbm %08x, rptr %s wptr %s\n", hung, native_adreno_recovery_fault[1],
           native_adreno_recovery_fault[3], native_adreno_recovery_fault[2], native_adreno_recovery_fault[4], fatal,
           irqCp, irqProtect, irqHw, irqRbbm, rptr, wptr);
    hungJobLine();
    if (gxOn) {
        printf("tb321fu gpu: metal live, rbbm %08x %08x %08x %08x, ib1 %08x%08x %08x, ib2 %08x%08x %08x, bv %08x, "
               "roq %08x %08x, avail %08x %08x\n", gpuRead(kRStatus), gpuRead(kRStatus + 1), gpuRead(kRStatus + 2),
               gpuRead(kRStatus + 3), gpuRead(kRIb1Base + 1), gpuRead(kRIb1Base), gpuRead(kRIb1Rem),
               gpuRead(kRIb2Base + 1), gpuRead(kRIb2Base), gpuRead(kRIb2Rem), gpuRead(kRBvRptr), gpuRead(kRRoqIb1),
               gpuRead(kRRoqIb2), gpuRead(kRRoqAvail1), gpuRead(kRRoqAvail2));
    }
    for (unsigned part = 0; part < 2; part++) {
        wordLine(line, sizeof(line), snprintf(line, sizeof(line), "tb321fu gpu: metal stall %u,", part),
                 &native_adreno_stall[12 * part], 12);
    }
    wordLine(line, sizeof(line), snprintf(line, sizeof(line), "tb321fu gpu: metal stall ring,"),
             native_adreno_stall_ring, 10);
    for (unsigned part = 0; part < 5; part++) {
        wordLine(line, sizeof(line), snprintf(line, sizeof(line), "tb321fu gpu: metal stall mem %u,", part),
                 &native_adreno_stall_mem[12 * part], part < 4 ? 12 : 11);
    }
    wordLine(line, sizeof(line), snprintf(line, sizeof(line), "tb321fu gpu: metal stall br ib2,"),
             native_adreno_stall_br_ib2, 17);
    wordLine(line, sizeof(line), snprintf(line, sizeof(line), "tb321fu gpu: metal stall find,"),
             native_adreno_stall_find, 14);
    const uint32_t at = native_adreno_stall[kStallRptr];
    const volatile uint32_t *ring = reinterpret_cast<volatile uint32_t *>(gmu.cp[kRing]);
    uint32_t around[16];
    barrier();
    for (unsigned index = 0; index < 16; index++) {
        around[index] = ring[(at + kRingWords - 8 + index) & (kRingWords - 1)];
    }
    wordLine(line, sizeof(line), snprintf(line, sizeof(line), "tb321fu gpu: metal ring words at %08x,", at), around,
             16);
    return kIOReturnUnsupported;
}

static bool copyCommand(uint32_t *command, uint64_t source, uint64_t target)
{
    if (AdrenoPM4Type7(0x75, 5, command) != AdrenoPM4Success) {
        return false;
    }
    command[1] = 1024;
    command[2] = static_cast<uint32_t>(source);
    command[3] = static_cast<uint32_t>(source >> 32);
    command[4] = static_cast<uint32_t>(target);
    command[5] = static_cast<uint32_t>(target >> 32);
    return true;
}

static const char *ringRun(const uint32_t *commands, size_t count)
{
    uint32_t fence = 0, retired = 0;
    if (cpRing.submit(commands, count, &fence)) {
        return "refused (coherence submit)";
    }
    if (cpRing.wait(fence, &kClock, 20000, &retired) != NativeAdrenoRingFenceComplete) {
        return "refused (coherence no fence)";
    }
    return cpRing.idle(&kClock, 20000) ? "refused (ring idle)" : nullptr;
}

static bool ringStopped(const char *verdict)
{
    return verdict && (!strcmp(verdict, "refused (coherence no fence)") || !strcmp(verdict, "refused (ring idle)"));
}

static const char *importedReads(NativeAdrenoVm *vm, uint64_t base, uint64_t destination, uint32_t *observed)
{
    const unsigned bytes = 16384, lines = 64, stride = 16;
    uint64_t handles[2] = {};
    unsigned mapped = 0;
    volatile uint32_t *source[2] = {};
    uint32_t *result = static_cast<uint32_t *>(coherenceMemory[0].mapping());
    uint32_t commands[13] = {};
    const char *verdict = nullptr;
    for (unsigned index = 0; index < 2 && !verdict; index++) {
        const IOOptionBits options = static_cast<IOOptionBits>(kIODirectionInOut) |
                                     static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous);
        importBacking[index] = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, options, bytes, ((1ull << kCpOutputBits) - 1) & ~static_cast<uint64_t>(bytes - 1));
        uint32_t *address = importBacking[index] ? static_cast<uint32_t *>(importBacking[index]->getBytesNoCopy())
                                                 : nullptr;
        if (!address || (reinterpret_cast<uintptr_t>(address) & (bytes - 1)) ||
            importMemory[index].importTask(kernel_task, reinterpret_cast<uintptr_t>(address), bytes, kCpOutputBits,
                                           bytes)) {
            verdict = "refused (no memory)";
            break;
        }
        source[index] = address;
        const uint64_t va = base + index * bytes;
        if (vm->map(&importMemory[index], 0, va, ArmSmmu4KRead, index, index ? 3 : 2, &handles[index])) {
            verdict = "refused (coherence map)";
            break;
        }
        mapped++;
        if (!copyCommand(commands + 6 * index, va, destination + index * 4096)) {
            verdict = "refused (coherence submit)";
        }
    }
    if (!verdict && AdrenoPM4Type7(0x12, 0, &commands[12]) != AdrenoPM4Success) {
        verdict = "refused (coherence submit)";
    }
    for (unsigned attempt = 0; attempt < 3 && !verdict; attempt++) {
        const uint32_t salt = 0xa7500000 + 0x10000 * attempt;
        for (unsigned index = 0; index < 2 && !verdict; index++) {
            for (unsigned word = 0; word < 1024; word++) {
                source[index][word] = salt + word;
            }
            if (NativeAdrenoMaintainOwnedPages(importBacking[index]->getBytesNoCopy(), 4096,
                                               NativeAdrenoCleanInvalidate)) {
                verdict = "refused (coherence map)";
            }
        }
        bzero(result, 8192);
        if (!verdict && NativeAdrenoMaintainOwnedPages(result, 8192, NativeAdrenoCleanInvalidate)) {
            verdict = "refused (coherence map)";
        }
        if (verdict) {
            break;
        }
        for (unsigned line = 0; line < lines; line++) {
            const unsigned word = ((17 * line + attempt) % lines) * stride;
            for (volatile uint32_t *words : source) {
                words[word] = words[word] + 0x2000;
            }
        }
        barrier();
        verdict = ringRun(commands, 13);
        if (ringStopped(verdict)) {
            return verdict;
        }
        if (!verdict && NativeAdrenoMaintainOwnedPages(result, 8192, NativeAdrenoInvalidate)) {
            verdict = "refused (coherence map)";
        }
        if (verdict) {
            break;
        }
        observed[0] = observed[1] = 0;
        for (unsigned word = 0; word < 1024; word += stride) {
            observed[0] += result[word] == salt + word;
            observed[1] += result[1024 + word] == salt + 0x2000 + word;
        }
        if (observed[0] >= 3 * lines / 4 && observed[1] == lines) {
            break;
        }
    }
    while (mapped) {
        if (vm->unmap(handles[--mapped]) && !verdict) {
            verdict = "refused (coherence map)";
        }
    }
    for (unsigned index = 0; index < 2; index++) {
        if (importMemory[index].backed() && importMemory[index].release() && !verdict) {
            verdict = "refused (coherence map)";
        }
        OSSafeReleaseNULL(importBacking[index]);
    }
    if (!verdict && !(observed[0] >= 48 && observed[1] == lines)) {
        verdict = "refused (import not coherent)";
    }
    return verdict;
}

static const char *coherence(NativeAdrenoVm *vm, uint32_t (*counts)[3], uint32_t *observed, unsigned &tries)
{
    const unsigned bytes = 16384, words = 1024, perLine = 16, lines = words / perLine;
    uint64_t handles[2] = {};
    volatile uint32_t *cpu[2] = {};
    uint32_t commands[25] = {};
    unsigned mapped = 0, allocated = 0, cursor = 0;
    bool qualified = false;
    const char *verdict = nullptr;
    for (unsigned index = 0; index < 2 && !verdict; index++) {
        if (coherenceMemory[index].allocate(bytes, kCpOutputBits, false, bytes)) {
            verdict = "refused (no memory)";
            break;
        }
        allocated++;
        cpu[index] = static_cast<volatile uint32_t *>(coherenceMemory[index].mapping());
        const uint64_t base = kCoherenceIova + index * bytes;
        if (vm->map(&coherenceMemory[index], 0, base, ArmSmmu4KRead | ArmSmmu4KWrite, index, index ? 3 : 2,
                    &handles[index])) {
            verdict = "refused (coherence map)";
            break;
        }
        mapped++;
        for (unsigned pair = 0; pair < 2 && !verdict; pair++) {
            const uint64_t source = base + 8192 * pair;
            if (!copyCommand(&commands[cursor], source, source + 4096)) {
                verdict = "refused (coherence submit)";
            }
            cursor += 6;
        }
    }
    if (!verdict && AdrenoPM4Type7(0x12, 0, &commands[cursor]) != AdrenoPM4Success) {
        verdict = "refused (coherence submit)";
    }
    for (unsigned attempt = 0; attempt < 3 && !qualified && !verdict; attempt++) {
        tries = attempt + 1;
        const uint32_t salt = 0x12500000 + attempt * 0x100000;
        for (unsigned index = 0; index < 2 && !verdict; index++) {
            for (unsigned word = 0; word < words; word++) {
                cpu[index][word] = salt + word;
                cpu[index][1024 + word] = 0;
                cpu[index][2048 + word] = salt + 0x4000 + word;
                cpu[index][3072 + word] = 0;
            }
            if (NativeAdrenoMaintainOwnedPages(coherenceMemory[index].mapping(), bytes, NativeAdrenoCleanInvalidate)) {
                verdict = "refused (coherence map)";
            }
        }
        if (verdict) {
            break;
        }
        for (unsigned line = 0; line < lines; line++) {
            const unsigned word = ((line * 17 + attempt) % lines) * perLine;
            for (unsigned index = 0; index < 2; index++) {
                cpu[index][word] = cpu[index][word] + 0x2000;
                (void)cpu[index][3072 + word];
            }
        }
        barrier();
        verdict = ringRun(commands, cursor + 1);
        if (ringStopped(verdict)) {
            return verdict;
        }
        if (verdict) {
            break;
        }
        bzero(counts, 2 * sizeof(*counts));
        for (unsigned index = 0; index < 2 && !verdict; index++) {
            for (unsigned word = 0; word < words; word++) {
                counts[index][0] += cpu[index][3072 + word] == salt + 0x4000 + word;
            }
            uint8_t *readback = static_cast<uint8_t *>(coherenceMemory[index].mapping()) + 4096;
            if (NativeAdrenoMaintainOwnedPages(readback, 4096, NativeAdrenoInvalidate)) {
                verdict = "refused (coherence map)";
                break;
            }
            for (unsigned word = 0; word < words; word += perLine) {
                const uint32_t value = cpu[index][1024 + word];
                counts[index][1] += value == salt + word;
                counts[index][2] += value == salt + 0x2000 + word;
            }
        }
        qualified = !verdict && counts[0][0] <= words / 4 && counts[0][1] >= 3 * lines / 4 && counts[1][0] == words &&
                    counts[1][2] == lines;
    }
    if (qualified) {
        verdict = importedReads(vm, kCoherenceIova + 2 * bytes, kCoherenceIova, observed);
        if (ringStopped(verdict)) {
            return verdict;
        }
    } else if (!verdict) {
        verdict = "refused (not coherent)";
    }
    while (mapped) {
        if (vm->unmap(handles[--mapped]) && !verdict) {
            verdict = "refused (coherence map)";
        }
    }
    while (allocated) {
        if (coherenceMemory[--allocated].release() && !verdict) {
            verdict = "refused (coherence map)";
        }
    }
    if (!verdict) {
        native_adreno_owned_coherent = 1;
        native_adreno_io_coherent = 1;
        deviceInfo.flags |= NativeAdrenoDeviceCachedCoherent;
    }
    return verdict;
}

static uint32_t sinceMs(uint64_t then)
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time() - then, &ns);
    return static_cast<uint32_t>(ns / 1000000);
}

static void clientReport(void)
{
    bool named[5] = {};
    for (unsigned i = 0; i < 8; i++) {
        const volatile uint32_t *record = native_adreno_client_calls[i];
        const uint32_t key = record[0];
        if (!key) {
            continue;
        }
        uint64_t oldest = 0, method = 0;
        for (unsigned slot = 0; slot < 4; slot++) {
            const uint64_t since = native_adreno_client_slots[i][slot][0];
            if (since && (!oldest || since < oldest)) {
                oldest = since;
                method = native_adreno_client_slots[i][slot][1];
            }
        }
        char name[sizeof(native_adreno_client_names[i])];
        memcpy(name, native_adreno_client_names[i], sizeof(name));
        name[sizeof(name) - 1] = '\0';
        const uint32_t row = record[1];
        if (row < 5) {
            named[row] = true;
        }
        printf("tb321fu gpu: metal client %.16s pid %d row %u, entered %u returned %u, submits %u allocs %u "
               "imports %u, last %u %08x, oldest %u %u ms\n", name, static_cast<int>(key - 1), row, record[2],
               record[3], record[4], record[5], record[6], record[7], record[8], static_cast<uint32_t>(method),
               oldest ? sinceMs(oldest) : 0);
    }
    for (unsigned row = 0; row < 5; row++) {
        if (named[row] || native_adreno_client_stats[row][1]) {
            printf("tb321fu gpu: metal row %u, live %u peak %u\n", row, native_adreno_client_stats[row][0],
                   native_adreno_client_stats[row][1]);
        }
    }
    printf("tb321fu gpu: metal calls, mailbox %u, unrecorded %u\n", native_adreno_metal_diag.mb_calls,
           native_adreno_client_unrecorded);
    printf("tb321fu gpu: metal imports, calls %llu refused %llu last %08llx stage %llu, alive %u kib %u peak %u "
           "made %u\n", (unsigned long long)native_adreno_import_diag[0],
           (unsigned long long)native_adreno_import_diag[1], (unsigned long long)native_adreno_import_diag[2],
           (unsigned long long)native_adreno_import_diag[3], native_adreno_import_memory[0],
           native_adreno_import_memory[1], native_adreno_import_memory[2], native_adreno_import_memory[3]);
    for (unsigned i = 0, shown = 0; i < 24 && shown < 4; i++) {
        const volatile uint32_t *owner = native_adreno_import_owners[i];
        if (owner[2]) {
            printf("tb321fu gpu: metal import owner %d, kib %u imports %u peak %u\n", static_cast<int>(owner[0]),
                   owner[1], owner[2], owner[3]);
            shown++;
        }
    }
    printf("tb321fu gpu: metal vm, free %u target %u, wired %u, external %u, internal %u, speculative %u, "
           "compressed %u\n", vm_page_free_count, vm_page_free_target, vm_page_wire_count,
           vm_page_pageable_external_count, vm_page_pageable_internal_count, vm_page_speculative_count,
           c_segment_pages_compressed);
}

static uint64_t gpuCounter(uint32_t reg)
{
    const uint32_t high = gpuRead(reg + 1);
    uint32_t low = gpuRead(reg);
    const uint32_t again = gpuRead(reg + 1);
    if (again != high) {
        low = gpuRead(reg);
    }
    return static_cast<uint64_t>(again) << 32 | low;
}

static uint64_t gmuCounter(uint32_t offset)
{
    const uint32_t high = mmioRead(gmu.core, offset + 4);
    uint32_t low = mmioRead(gmu.core, offset);
    const uint32_t again = mmioRead(gmu.core, offset + 4);
    if (again != high) {
        low = mmioRead(gmu.core, offset);
    }
    return static_cast<uint64_t>(again) << 32 | low;
}

static void rbbmReport(void)
{
    unsigned samples = 0, pending = 0, unknown = 0, blocks = 0, cp = 0, idle = 0, other = 0, clear = 0;
    uint32_t any = 0, last = 0;
    for (; samples < kRbbmSamples && !(mmioRead(gmu.core, kSptprac) & kGxOff); samples++) {
        uint32_t submitted = 0, retired = 0;
        const bool known = native_adreno_fences(&submitted, &retired);
        const uint32_t status = gpuRead(kRStatus);
        any |= status;
        last = status;
        clear += !(status & kRbbmCxAhb);
        if (!known) {
            unknown++;
        } else if (static_cast<int32_t>(retired - submitted) < 0) {
            pending++;
            if (status & kRbbmBlocks) {
                blocks++;
            } else if (!(status & ~kRbbmCxAhb)) {
                idle++;
            } else if (!(status & ~kRbbmCp)) {
                cp++;
            } else {
                other++;
            }
        }
        IOSleep(1);
    }
    if (!samples) {
        printf("tb321fu gpu: metal rbbm, gx off\n");
        return;
    }
    printf("tb321fu gpu: metal rbbm, samples %u pending %u unknown %u, blocks %u cp %u idle %u other %u, bit0 clear "
           "%u, any %08x last %08x\n", samples, pending, unknown, blocks, cp, idle, other, clear, any, last);
}

static void ringReport(void)
{
    const volatile uint32_t *shadow = reinterpret_cast<volatile uint32_t *>(gmu.cp[kShadow]);
    barrier();
    const uint32_t fence = shadow[1], copy = shadow[0];
    const uint64_t busy = gmuCounter(kPowerXoclk0);
    if (!(mmioRead(gmu.core, kSptprac) & kGxOff)) {
        printf("tb321fu gpu: metal ring, fence %u, rptr %08x wptr %08x shadow %08x, cycles %llu busy %llu always %llu, "
               "sel %08x\n", fence, gpuRead(kRRbRptr), gpuRead(kRRbWptr), copy,
               static_cast<unsigned long long>(gpuCounter(kRPerfCp0)), static_cast<unsigned long long>(busy),
               static_cast<unsigned long long>(gpuCounter(kRAlwaysOn)), gpuRead(kRCpSel));
        rbbmReport();
    } else {
        printf("tb321fu gpu: metal ring, fence %u, shadow %08x, busy %llu, gx off\n", fence, copy,
               static_cast<unsigned long long>(busy));
        printf("tb321fu gpu: metal rbbm, gx off\n");
    }
}

static void jobsReport(void)
{
    static bool shown[8];
    static uint64_t printed[8];
    const volatile uint32_t *times = native_adreno_job_time;
    printf("tb321fu gpu: metal jobs, timed %u stamped %u, over 8 ms %u 16 ms %u 33 ms %u 100 ms %u, longest %u us, "
           "slow %u\n", times[0], times[1], times[2], times[3], times[4], times[5], times[6], times[7]);
    printf("tb321fu gpu: metal windowserver, jobs %u ms %llu, others %u ms %llu\n",
           static_cast<uint32_t>(native_adreno_owner_time[0]),
           static_cast<unsigned long long>(native_adreno_owner_time[1] / 1000),
           static_cast<uint32_t>(native_adreno_owner_time[2]),
           static_cast<unsigned long long>(native_adreno_owner_time[3] / 1000));
    uint64_t jobs[8][8];
    uint32_t numbers[8];
    bool whole[8];
    for (unsigned row = 0; row < 8; row++) {
        const uint64_t number = native_adreno_long_jobs[row][7];
        barrier();
        for (unsigned word = 0; word < 8; word++) {
            jobs[row][word] = native_adreno_long_jobs[row][word];
        }
        barrier();
        whole[row] = number == native_adreno_long_jobs[row][7];
        numbers[row] = static_cast<uint32_t>(jobs[row][7]);
    }
    printf("tb321fu gpu: metal long jobs, %u %u %u %u %u %u %u %u\n", numbers[0], numbers[1], numbers[2], numbers[3],
           numbers[4], numbers[5], numbers[6], numbers[7]);
    for (unsigned row = 0; row < 8; row++) {
        const uint64_t *job = jobs[row];
        const uint64_t number = job[7];
        if (!whole[row] || !job[1] || (shown[row] && printed[row] == number)) {
            continue;
        }
        shown[row] = true;
        printed[row] = number;
        printf("tb321fu gpu: metal long job %u, number %u fence %u ibs %u ring %u src %u replays %u, %u us, "
               "ib %u bytes, pid %d level %u, queued to retire %llu us\n", row, static_cast<uint32_t>(number),
               static_cast<uint32_t>(job[0]), static_cast<uint32_t>(job[0] >> 32) & 0xff,
               static_cast<uint32_t>(job[0] >> 40) & 0xf, static_cast<uint32_t>(job[0] >> 52) & 0xf,
               static_cast<uint32_t>(job[0] >> 56), static_cast<uint32_t>(job[1] > UINT32_MAX ? UINT32_MAX : job[1]),
               static_cast<uint32_t>(job[2]), static_cast<int>(static_cast<uint32_t>(job[3])),
               static_cast<uint32_t>(job[3] >> 40) & 0xffff, static_cast<unsigned long long>(job[6]));
    }
    printf("tb321fu gpu: metal checks, near %u, last %u ms longest %u ms\n",
           static_cast<uint32_t>(native_adreno_hang_watch[1]), static_cast<uint32_t>(native_adreno_hang_watch[2]),
           static_cast<uint32_t>(native_adreno_hang_watch[3]));
}

static void metalReport(void *, wait_result_t)
{
    uint32_t printed = 0, submitted = 0, retired = 0;
    for (;;) {
        IOSleep(10000);
        const uint32_t logged = native_adreno_open_log_count;
        for (uint32_t entry = logged - printed > 8 ? logged - 8 : printed; entry != logged; entry++) {
            const NativeAdrenoOpenRecord &record = native_adreno_open_log[entry & 7];
            char name[sizeof(record.name)];
            memcpy(name, record.name, sizeof(name));
            name[sizeof(name) - 1] = '\0';
            printf("tb321fu gpu: metal open %u %s, type %x, macf %d, resolver %x, attach %u\n", entry + 1, name,
                   record.type, static_cast<int>(record.macf), record.res, record.attach);
        }
        printed = logged;
        uint32_t closed = 0;
        const uint32_t opened = native_adreno_publish_stats(&closed);
        printf("tb321fu gpu: metal clients, opens %u closes %u foreign %u busy %u grants %u, log %u\n", opened, closed,
               native_adreno_metal_diag.foreign_opens, native_adreno_metal_diag.busy, native_adreno_metal_diag.grants,
               logged);
        for (unsigned tries = 0; tries < 100; tries++) {
            uint32_t issued = 0, done = 0;
            if (native_adreno_fences(&issued, &done)) {
                submitted = issued;
                retired = done;
                break;
            }
            IOSleep(1);
        }
        printf("tb321fu gpu: metal gpu, fences %u %u, wake %u %u %u, hangs %u %u, faults %u, fsr %08x far %016llx, "
               "irq %08x spi %u, gx %08x\n", submitted, retired, static_cast<uint32_t>(native_adreno_fence_wake[0]),
               static_cast<uint32_t>(native_adreno_fence_wake[1]), static_cast<uint32_t>(native_adreno_fence_wake[6]),
               native_adreno_recovery[0], native_adreno_recovery[2], faultCalls, mmioRead(gmu.smmu, gmu.cb0 + kCbFsr),
               (unsigned long long)mmioRead64(gmu.smmu, gmu.cb0 + kCbFar), __atomic_load_n(&irqFatal, __ATOMIC_ACQUIRE),
               irqMasked, mmioRead(gmu.core, kSptprac));
        ringReport();
        jobsReport();
        printf("tb321fu gpu: metal memory, free %u, refused %u %u %u %u %u, status %08x %08x %08x %08x %08x, "
               "mib %u %u %u %u %u\n", vm_page_free_count, native_adreno_client_stats[0][2],
               native_adreno_client_stats[1][2], native_adreno_client_stats[2][2], native_adreno_client_stats[3][2],
               native_adreno_client_stats[4][2], native_adreno_client_stats[0][3], native_adreno_client_stats[1][3],
               native_adreno_client_stats[2][3], native_adreno_client_stats[3][3], native_adreno_client_stats[4][3],
               native_adreno_client_bytes[0][0], native_adreno_client_bytes[1][0], native_adreno_client_bytes[2][0],
               native_adreno_client_bytes[3][0], native_adreno_client_bytes[4][0]);
        clientReport();
    }
}

static void gxRefusal(const char *&verdict)
{
    if (!verdict && (mmioRead(gmu.core, kSptprac) & kGxOff)) {
        verdict = "refused (gx off)";
    }
}

const char *tb321fu::levelTen(Ladder &, char *fields, size_t size)
{
    char text[128], rptr[12] = "none", wptr[12] = "none";
    const uint64_t began = mach_absolute_time();
    uint32_t set[5] = {}, counts[2][3] = {}, observed[2] = {}, irq = 0, published = UINT32_MAX, base = 0;
    unsigned tries = 0;
    IOReturn kext = kIOReturnSuccess, attached = kIOReturnSuccess, timed = kIOReturnSuccess;
    NativeAdrenoVm *vm = NativeAdrenoGpuContextVm();
    IOService *platform = IOService::getPlatform();
    const char *verdict = nullptr;
    gxRefusal(verdict);
    if (!verdict) {
        snprintf(text, sizeof(text), "gx %08x, rptr %08x wptr %08x, status %08x", mmioRead(gmu.core, kSptprac),
                 gpuRead(kRRbRptr), gpuRead(kRRbWptr), gpuRead(kRStatus));
        stepLine(10, 1, "iographics", text);
        kext = OSKextLoadKextWithIdentifier("com.apple.iokit.IOGraphicsFamily");
        const OSSymbol *name = kext ? nullptr : OSSymbol::withCString("IOAccelerator");
        const OSMetaClass *parent = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
        OSSafeReleaseNULL(name);
        base = parent ? parent->getClassSize() : 0;
        if (!parent) {
            verdict = "refused (iographics)";
        } else if (base != kAcceleratorBytes) {
            verdict = "refused (instance size)";
        }
    }
    gxRefusal(verdict);
    if (!verdict) {
        snprintf(text, sizeof(text), "kext %d, base %u bytes", static_cast<int>(kext), base);
        stepLine(10, 2, "class", text);
        void *registration = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
        if (registration) {
            native_adreno_accelerator_static_init();
        }
        if (!registration || OSMetaClass::postModLoad(registration) ||
            native_adreno_accelerator_instance_size() != kAcceleratorBytes) {
            verdict = "refused (class)";
        } else {
            accelerator = native_adreno_accelerator_allocate();
            if (!accelerator || !accelerator->init() ||
                !accelerator->setProperty("MetalPluginName", "NativeAdrenoMetal") ||
                !accelerator->setProperty("MetalPluginClassName", "NativeAdrenoMetalDevice")) {
                OSSafeReleaseNULL(accelerator);
                verdict = "refused (class)";
            }
        }
    }
    gxRefusal(verdict);
    if (!verdict) {
        snprintf(text, sizeof(text), "instance %u bytes", native_adreno_accelerator_instance_size());
        stepLine(10, 3, "submit", text);
        attached = vm ? submitter.attach(vm, &cpRing) : kIOReturnNotReady;
        timed = cpTimer.attach(&kTimeIo, NativeAdrenoTimeCp);
        if (attached || timed) {
            verdict = "refused (submit)";
        }
    }
    gxRefusal(verdict);
    if (!verdict) {
        snprintf(text, sizeof(text), "submit %x timer %x", static_cast<uint32_t>(attached),
                 static_cast<uint32_t>(timed));
        stepLine(10, 4, "coherence", text);
        verdict = coherence(vm, counts, observed, tries);
    }
    gxRefusal(verdict);
    if (!verdict) {
        snprintf(text, sizeof(text), "coherent %u %u %u %u %u %u, import %u %u, tries %u", counts[0][0], counts[0][1],
                 counts[0][2], counts[1][0], counts[1][1], counts[1][2], observed[0], observed[1], tries);
        stepLine(10, 5, "irq", text);
        if (armcpu_spi_attach(kGpuIntid, false, gpuInterrupt, nullptr, &irq, nullptr)) {
            verdict = "refused (irq attach)";
        } else if ((irq & 7) != 3) {
            verdict = "refused (irq config)";
        }
    }
    gxRefusal(verdict);
    if (!verdict) {
        snprintf(text, sizeof(text), "irq %08x, aperture %u %x, window %016llx %016llx, free %u", irq, gmu.aperture[0],
                 gmu.aperture[1], (unsigned long long)gPhysBase, (unsigned long long)gPhysSize, vm_page_free_count);
        stepLine(10, 6, "publish", text);
        oobClear();
        native_adreno_cp_aperture[0] = gmu.aperture[0];
        native_adreno_cp_aperture[1] = gmu.aperture[1];
        if (!gmu.aperture[0] || gmu.aperture[1]) {
            verdict = "refused (aperture)";
        } else if (!platform || !accelerator->attach(platform)) {
            verdict = "refused (publish)";
        }
    }
    const bool onPlatform = !verdict;
    if (onPlatform) {
        native_adreno_set_restart(restartHook, nullptr);
        published = static_cast<uint32_t>(native_adreno_publish(vm, &submitter, &cpRing, &kClock, &cpTimer, &deviceInfo,
                                                                kCpInputBits, kCpOutputBits));
        bool steps = false;
        for (unsigned index = 0; index < kCpChecks; index++) {
            steps |= native_adreno_cp_check[index] != 0;
        }
        if (published) {
            verdict = native_adreno_cp_aperture[2] ? "refused (cp switch)" : "refused (publish)";
        } else if (native_adreno_cp_aperture[2] || steps || native_adreno_cp_aperture[3] != 2 ||
                   native_adreno_cp_image[17]) {
            verdict = "refused (cp switch)";
        }
        if (!verdict) {
            gpuWrite(kRIntClear, kIntMask);
            gpuWrite(kRIntMask, kIntMask);
            barrier();
            if (gpuRead(kRIntMask) != kIntMask) {
                verdict = "refused (irq mask)";
            } else if (mmioRead(gmu.core, kSptprac) & kGxOff) {
                verdict = "refused (gx off)";
            }
        }
    }
    faultReads(set);
    const uint32_t fsr = mmioRead(gmu.smmu, gmu.cb0 + kCbFsr), sgfsr = mmioRead(gmu.smmu, kSgfsr);
    const uint64_t far = mmioRead64(gmu.smmu, gmu.cb0 + kCbFar);
    if (fsr & kFsrFault) {
        verdict = "refused (gpu smmu fault)";
    } else if ((set[2] & kFsrFault) || sgfsr) {
        verdict = "refused (gmu smmu fault)";
    }
    if (verdict && onPlatform) {
        accelerator->detach(platform);
    }
    if (verdict) {
        OSSafeReleaseNULL(accelerator);
    } else {
        accelerator->registerService();
        thread_t thread = nullptr;
        if (kernel_thread_start(metalReport, nullptr, &thread) == KERN_SUCCESS) {
            thread_deallocate(thread);
        } else {
            printf("tb321fu gpu: no metal report thread\n");
        }
    }
    const uint32_t sptprac = mmioRead(gmu.core, kSptprac);
    if (!(sptprac & kGxOff)) {
        snprintf(rptr, sizeof(rptr), "%08x", gpuRead(kRRbRptr));
        snprintf(wptr, sizeof(wptr), "%08x", gpuRead(kRRbWptr));
    }
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time() - began, &ns);
    snprintf(fields, size, "publish %x, coherent %u, mode %u check %x bank %x, gx %08x, rptr %s wptr %s, cb0 %08x "
             "%016llx, sgfsr %08x, %u us", published, native_adreno_io_coherent, native_adreno_cp_aperture[3],
             native_adreno_cp_aperture[2], native_adreno_cp_image[17], sptprac, rptr, wptr, fsr,
             (unsigned long long)far, sgfsr, static_cast<uint32_t>(ns / 1000));
    return verdict ? verdict : "ok";
}
