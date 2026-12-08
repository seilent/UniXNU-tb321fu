// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/storage/IOBlockStorageDevice.h>
#include <libkern/OSKextLib.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <IOKit/IOLib.h>
#include <kern/debug.h>
#include "SourceStorageGate.h"

extern kmod_info_t g_kernel_kmod_info;
extern "C" void source_storage_base_init(void) __asm__("__GLOBAL__sub_I_IOBlockStorageDevice.cpp");
extern "C" void source_storage_ufs_init(void) __asm__("__GLOBAL__sub_I_NativeUfs.cpp");
extern "C" void source_storage_ram_init(void) __asm__("__GLOBAL__sub_I_NativeRamBlock.cpp");
extern "C" IOService *native_ufs_source_create(void);
extern "C" bool native_source_root_policies_load(void);
extern "C" void boot_log_start(void);
extern "C" volatile uint32_t native_ufs_root_step;
extern "C" const char *volatile native_ufs_root_failure;

extern "C" __attribute__((weak)) void boot_progress_poll(void) {}

static const OSMetaClass *storageParent;
static IOService *storageDriver;
static bool attempted;

extern "C" const OSMetaClass *native_source_storage_parent(void)
{
    if (!storageParent) panic("SourceStorage: metaclass initialized before original family");
    return storageParent;
}

static SourceStorageStart start_mode(const char **why)
{
    SourceStorageArguments arguments = {};
    unsigned value = 0;
    arguments.probe = PE_parse_boot_argn("native-ufs-probe", &arguments.probeValue, sizeof(arguments.probeValue));
    arguments.root = PE_parse_boot_argn("native-ufs-root", &arguments.rootValue, sizeof(arguments.rootValue));
    arguments.storage = PE_parse_boot_argn("native-source-storage", &arguments.storageValue,
                                           sizeof(arguments.storageValue));
    arguments.wifi = PE_parse_boot_argn("sheng-wifi", &value, sizeof(value));
    arguments.dpu = PE_parse_boot_argn("sheng-dpu", &value, sizeof(value));
    arguments.scanout = PE_parse_boot_argn("sheng-dpu-scanout", &value, sizeof(value));
    return source_storage_gate(arguments, why);
}

static void start_data_disk(IOService *provider)
{
    IORegistryEntry *map = IORegistryEntry::fromPath("/chosen/memory-map", gIODTPlane);
    const bool seed = map && (map->getProperty("PackedRAMDisk") || map->getProperty("RAMDisk"));
    OSSafeReleaseNULL(map);
    if (!seed) panic("SourceStorage: no Data seed in /chosen/memory-map");
    IOService *disk = OSDynamicCast(IOService, OSMetaClass::allocClassWithName("NativeRamBlock"));
    if (!disk) panic("SourceStorage: cannot allocate the Data disk");
    const char *step = !disk->init() ? "init" : !disk->attach(provider) ? "attach" :
                       !disk->start(provider) ? "start" : nullptr;
    if (step) panic("SourceStorage: Data disk %s failed", step);
    printf("SourceStorage: Data disk started\n");
}

static void load_family(const char *identifier)
{
    OSReturn status = OSKextLoadKextWithIdentifier(identifier);
    if (status != kOSReturnSuccess)
        panic("SourceStorage: %s load failed %x", identifier, status);
}

extern "C" void native_source_storage_start(void)
{
    if (attempted) return;
    attempted = true;
    const char *why = "";
    const SourceStorageStart mode = start_mode(&why);
    if (mode == SourceStorageStart::Off) return;
    if (mode == SourceStorageStart::Refuse) panic("SourceStorage: %s", why);
    load_family("com.apple.iokit.IOStorageFamily");
    const OSSymbol *name = OSSymbol::withCString("IOBlockStorageDevice");
    storageParent = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
    if (name) name->release();
    if (!storageParent || storageParent->getClassSize() != sizeof(IOBlockStorageDevice))
        panic("SourceStorage: original base layout %u differs from source %lu",
              storageParent ? storageParent->getClassSize() : 0, sizeof(IOBlockStorageDevice));
    if (mode == SourceStorageStart::Root) {
        if (!native_source_root_policies_load())
            panic("SourceStorage: root policy handoff or authentication failed");
        load_family("com.apple.filesystems.apfs");
    }
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) panic("SourceStorage: cannot begin class registration");
    source_storage_base_init();
    source_storage_ufs_init();
    if (mode == SourceStorageStart::Root) source_storage_ram_init();
    OSReturn status = OSMetaClass::postModLoad(handle);
    if (status != kOSReturnSuccess)
        panic("SourceStorage: class registration failed %x", status);
    printf("SourceStorage: classes registered below IOStorageFamily, base size %u\n", storageParent->getClassSize());
    OSDictionary *matching = IOService::serviceMatching("IOPlatformExpertDevice");
    IOService *provider = matching ? IOService::waitForMatchingService(matching, 5000000000ULL) : nullptr;
    if (!provider) panic("SourceStorage: platform root unavailable");
    storageDriver = native_ufs_source_create();
    if (!storageDriver) panic("SourceStorage: cannot allocate UFS service");
    const char *step = !storageDriver->init() ? "init" : !storageDriver->attach(provider) ? "attach" :
                       !storageDriver->start(provider) ? "start" : nullptr;
    if (step)
        panic("SourceStorage: UFS %s failed (root step %u: %s)", step, native_ufs_root_step,
              native_ufs_root_failure ? native_ufs_root_failure : "no reason recorded");
    printf("SourceStorage: UFS started through public IOStorageFamily interface\n");
    if (mode != SourceStorageStart::Root) return;
    start_data_disk(provider);
    boot_log_start();
}
