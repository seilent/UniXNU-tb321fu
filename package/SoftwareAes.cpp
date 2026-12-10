// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <libkern/OSKextLib.h>
#include <libkern/c++/OSMetaClass.h>
#include <kern/thread.h>

extern "C" {
volatile int native_software_aes_state;
extern volatile uint32_t native_aes_kat_status, native_aes_interface_status;
}

__attribute__((noreturn)) static void refuse(int step)
{
    native_software_aes_state = -step;
    printf("tb321fu aes: not started (%d), known answers %u, interface %u\n", -step, native_aes_kat_status,
           native_aes_interface_status);
    thread_terminate(current_thread());
    __builtin_unreachable();
}

static void startProvider(void *, wait_result_t)
{
    if (native_software_aes_state) {
        refuse(1);
    }
    OSObject *object = OSMetaClass::allocClassWithName("NativeAES");
    IOService *provider = OSDynamicCast(IOService, object);
    IOService *parent = IOService::getResourceService();
    if (!provider || !parent || !provider->init()) {
        OSSafeReleaseNULL(object);
        refuse(2);
    }
    if (!provider->attach(parent)) {
        provider->release();
        refuse(3);
    }
    if (!provider->start(parent)) {
        provider->detach(parent);
        provider->release();
        refuse(4);
    }
    provider->release();
    native_software_aes_state = 1;
    printf("tb321fu aes: IOAESAccelerator registered\n");
    thread_terminate(current_thread());
}

extern "C" bool native_software_aes_load(OSReturn *result)
{
    OSReturn loaded = OSKextLoadKextWithIdentifier("com.apple.iokit.IOCryptoAcceleratorFamily");
    *result = loaded;
    if (loaded != kOSReturnSuccess && loaded != kOSKextReturnStartStopError) {
        native_software_aes_state = -1;
        return false;
    }
    return true;
}

extern "C" void native_software_aes_start(void)
{
    thread_t thread = nullptr;
    if (kernel_thread_start(startProvider, nullptr, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        native_software_aes_state = -5;
        printf("tb321fu aes: not started (-5)\n");
    }
}
