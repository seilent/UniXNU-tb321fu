#!/usr/bin/env python3
# Copyright (c) 2026, UniXNU contributors. All rights reserved.
# SPDX-License-Identifier: BSD-2-Clause-Patent
import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import struct
import subprocess
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = '26C5035r'
FIXTURE = f'legacy-display-{BUILD}.json'
INIT = '__GLOBAL__sub_I_NativeLegacyDisplay.cpp'
DATA = ('10gMetaClassE', '10superClassE', '9metaClassE')
AES_FIXTURE = f'software-aes-{BUILD}.json'
AES_INIT = '__GLOBAL__sub_I_NativeAES.cpp'
AES_SOURCES = ('NativeAES.cpp', 'OriginalAESABI.h')
AES_FAMILY = ('IOCryptoAccelerator', 'IOAESAccelerator')
AES_INSTANCE = 0x120
NET_FIXTURE = f'net-ether-{BUILD}.json'
NET_INIT = '__GLOBAL__sub_I_Ethernet.cpp'
NET_FAMILY = ('IONetworkController', 'IOEthernetController', 'IONetworkMedium', 'IONetworkInterface',
              'IOEthernetInterface', 'IOOutputQueue')
NET_HEADERS = 'IONetworkingFamily-188'
NET_HEADERS_COMMIT = 'bb910e2b458939f6b1f53c0fa6907f258b431ea4'
NET_HEADERS_GIT = 'https://github.com/apple-oss-distributions/IONetworkingFamily.git'
TOUCH_FIXTURE = f'hid-device-{BUILD}.json'
TOUCH_INIT = '__GLOBAL__sub_I_Touch.cpp'
TOUCH_FAMILY = ('IOHIDDevice',)
HID_HEADERS = 'IOHIDFamily-2238.120.5'
HID_HEADERS_COMMIT = 'e31e90a24c27ad6cbe981650d12a1a4124065b03'
HID_HEADERS_GIT = 'https://github.com/apple-oss-distributions/IOHIDFamily.git'
KERNEL_TEXT = ('d1003b5143ffd88439b4d45b6017f587171cfe6855660bed05370a2ea5db9fe9',
               0xfffffe000ba90000, 0xfffffe000c4a0000)
DRIVER = ('NativeLegacyDisplay.cpp', 'NativeLegacyRequest.h', 'NativeGpuTrace.h', 'NativeGOPWire.h',
          'NativeHalfCodes.h', 'NativeGOPPresenter.cpp')
BOARD = ('_native_', '_sheng_')
KIT = ('ArmSmmu4K', 'ArmSmmu4KContext', 'ArmSmmu4KProgram', 'ArmSmmu4KStreams', 'ArmSmmu4KMmio', 'ArmSmmu4KLive')
GOP_INIT = '__GLOBAL__sub_I_NativeGOPPresenter.cpp'
ACCELERATOR_INIT = '__GLOBAL__sub_I_NativeAdrenoAccelerator.cpp'
DEFINED = ('_native_legacy_display_probe', '_native_legacy_display_late_probe', '_native_legacy_display_allocate',
           '_native_legacy_backend_guard', '_native_legacy_gop_mapping_observed', '_native_legacy_half_rows',
           '_native_legacy_half_copies', '_native_legacy_half_checks', '_native_legacy_half_first', INIT,
           '_native_software_aes_load', '_native_software_aes_start', AES_INIT, '_native_ethernet_load',
           '_native_ethernet_start', NET_INIT, '_native_touch_load', '_native_touch_start', TOUCH_INIT, GOP_INIT,
           ACCELERATOR_INIT)
ADRENO = ('NativeAdrenoGpuContext', 'NativeAdrenoSmmuContext', 'NativeAdrenoSmmuMemory', 'NativeAdrenoPool',
          'NativeAdrenoCpu', 'NativeAdrenoRing', 'NativeAdrenoCpInit', 'NativeAdrenoPreempt', 'NativeAdrenoPwrup',
          'NativeAdrenoSha256', 'NativeAdrenoTimer', 'NativeAdrenoVm', 'NativeAdrenoUserClient', 'NativeAdrenoMemory',
          'NativeAdrenoSubmit', 'NativeAdrenoPublish')
ACCELERATOR = ('NativeAdrenoAccelerator.late.o', 'original-bindings.o', 'original-addresses.o')
ACCELERATOR_FIXTURE = f'ioaccelerator-base-abi-{BUILD}.json'
VIEWS = {
    'NativeAdrenoGpuContext.cpp': (
        ('static const uint64_t kIovas[GpuBufferCount]={GpuSqeIova,GpuRingIova,GpuMemptrsIova,'
         'GpuPwrupIova,GpuScratchIova,\n'
         '    GpuPreemptRecordIova,GpuPreemptRecord1Iova,GpuPreemptSmmuIova,GpuPreemptSmmu1Iova,'
         'GpuRing1Iova,GpuMemptrs1Iova};\n'
         'static const size_t kBytes[GpuBufferCount]={GpuSqeBytes,GpuRingBytes,GpuPageBytes,'
         'GpuPageBytes,GpuPageBytes,\n'
         '    GpuPreemptRecordBytes,GpuPreemptRecordBytes,GpuPageBytes,GpuPageBytes,GpuRingBytes,'
         'GpuPageBytes};\n',
         'static const unsigned kKernelBuffers=5;\n'
         'static const uint64_t kIovas[kKernelBuffers]={GpuSqeIova,GpuRingIova,GpuMemptrsIova,'
         'GpuPwrupIova,GpuScratchIova};\n'
         'static const size_t kBytes[kKernelBuffers]={0x15000,GpuRingBytes,GpuPageBytes,GpuPageBytes,'
         'GpuPageBytes};\n'
         'static const unsigned kPermissions[kKernelBuffers]={5u,13u,15u,15u,7u};\n', 1),
        ('        input_bits_=NativeAdrenoSmmuInputBits(report->id2);\n',
         '        input_bits_=NativeAdrenoSmmuInputBits(report->id2);\n'
         '        if(input_bits_>39)input_bits_=39;\n', 1),
        ('unsigned i=0;!status && i<GpuBufferCount;++i',
         'unsigned i=0;!status && i<kKernelBuffers;++i', 3),
        ('        if(!status)status=buffers_[i].declareSynchronized();\n',
         '        if(!status)status=buffers_[i].declareSynchronized();\n'
         '        if(!status && i)status=buffers_[i].makeWriteCombined();\n', 1),
        ('status=vm_.map(&buffers_[i],0,kIovas[i],i?3u:5u,0,2,&handles_[i]);',
         'status=vm_.map(&buffers_[i],0,kIovas[i],kPermissions[i],0,2,&handles_[i]);', 1),
        ('status=p->vm_.map(&buffers_[i],0,kIovas[i],i?3u:5u,0,2,&p->handles_[i]);',
         'status=p->vm_.map(&buffers_[i],0,kIovas[i],kPermissions[i],0,2,&p->handles_[i]);', 1),
        ('    for(unsigned i=0;i<GpuBufferCount;++i) {\n',
         '    for(unsigned i=0;i<kKernelBuffers;++i) {\n', 1),
    ),
    'NativeAdrenoMemory.cpp': (
        ('extern "C" uint64_t gPhysBase,gPhysSize;\n',
         '#include "OwnedPage.h"\nextern "C" uint64_t gPhysBase,gPhysSize;\n', 1),
        ('    if(page>=gPhysBase) {\n'
         '        if(page-gPhysBase>=gPhysSize)return false;\n'
         '        *at=(page-gPhysBase)/4096;\n'
         '        return true;\n'
         '    }\n'
         '    if(page>>32)return false;\n'
         '    *at=gPhysSize/4096+page/4096;\n'
         '    return true;\n',
         '    return tb321fu::ownedPage(page,gPhysBase,gPhysSize,kOwnedLowPages,at);\n', 1),
        ("/* The bits of the kernel's own range, then those of the first 4 GiB below it (DRAM a kernel adopts outside "
         'its range). */\nconst uint64_t kOwnedLowPages=UINT64_C(1)<<20;\n',
         'const uint64_t kOwnedLowPages=UINT64_C(1)<<21;\n', 1),
        ("/* The page's bit; false for a page that has none (neither in the kernel's range nor below it "
         'within 4 GiB). */\n', '', 1),
        ('/* Frees of an owned BO whose first pages a user task still maps: [0] count, [1] the last '
         "mapping's page number. */\n"
         'extern "C" {volatile uint32_t native_adreno_free_user_mapped[2];}\n'
         'extern "C" unsigned int native_pmap_user_mappings(ppnum_t,void **,uint64_t *,char *) '
         '__attribute__((weak_import));\n',
         '', 1),
        ('    if(descriptor_ && !system_ && native_pmap_user_mappings && spans_) {\n'
         '        /* A page a user task still maps (a BO view over physical pages holds no reference '
         'to them) is counted before the pages are freed:\n'
         '         * the first page of up to 64 spans, then which process maps it. XNU frees such a '
         'page under the mapping (pmap_assert_free). A view\n'
         '         * of system memory maps its VM object, which keeps the pages until the view goes. '
         '*/\n'
         '        for(size_t i=0;i<span_count_ && i<64;++i) {\n'
         '            char name[17]={};void *pmap=nullptr;uint64_t va=0;\n'
         '            if(native_pmap_user_mappings((ppnum_t)(spans_[i].physical>>12),&pmap,&va,name)) '
         '{\n'
         '                native_adreno_free_user_mapped[0]=native_adreno_free_user_mapped[0]+1;\n'
         '                native_adreno_free_user_mapped[1]=(uint32_t)(va>>12);\n'
         '                break;\n'
         '            }\n'
         '        }\n'
         '    }\n',
         '', 1),
    ),
    'NativeAdrenoSubmit.cpp': (
        ('    /* A fence that stops while the CP sits idle with work in the ring (int-317 hung with '
         'RBBM idle, RPTR short of WPTR, both threads at the same\n'
         '     * cache clean) is nearly always a write pointer the CP never took: giving it again '
         'after a few waits ends it in a couple of milliseconds\n'
         '     * (i343: 206 of 213 stalls ended at the second stage, 60 to 85 ms each, most of it the '
         '100 waits before the write). After 10 waits now:\n'
         '     * i469 stalled 143 times in about 200 s, each a visible hitch. The same value written '
         'again changes nothing when the CP is busy. */\n'
         '    /* After 10 waits the translations are dropped and the write pointer is given again. '
         'i494/i495 measured what ends these: a job lasts about\n'
         '     * 5 ms against 1 ms waits, so most "stalls" are ordinary jobs still running; the write '
         'pointer is never dropped (fenced writes saw no\n'
         '     * drop) and invalidating at map time changed nothing. i553: the handler ran on 6712 of '
         '6911 jobs. It now waits for 50 ms without\n'
         '     * progress, measured in time (a timed-out wait is one poll, 100 us or less), and so '
         'does the snapshot below. */\n'
         '    if(kick_due && !working) {\n'
         '        native_adreno_unstick[0]=native_adreno_unstick[0]+1;'
         'native_adreno_unstick[1]=stall_fence;stall_stage=1;\n'
         '        const uint32_t r0=stalled->readPointer(),w0=stalled->writePointer()&0xffff;\n'
         '        (void)vm_->invalidateTlb();(void)stalled->kick();\n'
         '        stall_kick_us=now;\n'
         '        log(stall_fence,1,pending,r0&0xffff,w0);\n'
         '    }\n'
         '    /* Still stopped well after that: the way a6xx drains the bus before a reset, which '
         'lets a write that was never acknowledged end. */\n'
         '    if(now && stage_due(stall_stage,1,pending,200000)) {\n'
         '        uint32_t ack[2]={};\n'
         '        native_adreno_unstick[4]=native_adreno_unstick[4]+1;'
         'native_adreno_unstick[7]=stall_fence;stall_stage=3;\n'
         '        const uint32_t r0=stalled->readPointer(),w0=stalled->writePointer()&0xffff;\n'
         '        (void)stalled->drainBus(ack);\n'
         '        native_adreno_unstick[5]=ack[0];native_adreno_unstick[6]=ack[1];\n'
         '        log(stall_fence,3,pending,r0&0xffff,w0);\n'
         '    }\n',
         '    if(kick_due && !working)stall_stage=1;\n', 1),
        ('    if(!source)return;\n    const uint32_t n=native_adreno_job_time[0];\n',
         '    if(!source)return;\n'
         '    const unsigned whose=job.owner && job.owner==native_tb321fu_swap_pid?0:2;\n'
         '    native_adreno_owner_time[whose]=native_adreno_owner_time[whose]+1;\n'
         '    native_adreno_owner_time[whose+1]=native_adreno_owner_time[whose+1]+us;\n'
         '    const uint32_t n=native_adreno_job_time[0];\n', 1),
        ('extern "C" {volatile uint32_t native_adreno_stall_hang;}\n',
         'extern "C" {volatile uint32_t native_adreno_stall_hang;}\n'
         'extern "C" {volatile uint64_t native_adreno_owner_time[4];}\n'
         'extern "C" volatile int native_tb321fu_swap_pid;\n'
         'extern "C" {volatile uint64_t native_adreno_hang_watch[4],native_adreno_hung_job[8];'
         'volatile uint32_t native_adreno_stall_br_ib2[17];}\n', 1),
        ('    if(fence!=hang_fence_) {hang_fence_=fence;progress_retries_=0;return kIOReturnSuccess;}\n'
         '    if(fence>=last || madeProgress())return kIOReturnSuccess;\n',
         '    const uint64_t watched=clock_now_?clock_now_(clock_cookie_):0;\n'
         '    if(fence!=hang_fence_) {hang_fence_=fence;progress_retries_=0;native_adreno_hang_watch[0]=watched;'
         'return kIOReturnSuccess;}\n'
         '    if(fence<last && watched) {\n'
         '        const Job *running=find(fence+1);\n'
         '        uint64_t since=native_adreno_hang_watch[0];\n'
         '        if(running && running->submit_us>since)since=running->submit_us;\n'
         '        const uint64_t span=watched>since?(watched-since)/1000:0;\n'
         '        if(span>=500) {\n'
         '            native_adreno_hang_watch[1]=native_adreno_hang_watch[1]+1;native_adreno_hang_watch[2]=span;\n'
         '            if(span>native_adreno_hang_watch[3])native_adreno_hang_watch[3]=span;\n'
         '        }\n'
         '    }\n'
         '    if(fence>=last || madeProgress())return kIOReturnSuccess;\n', 1),
        ('    IOReturn status=restart(cookie,ring(0),hung);\n',
         '    for(unsigned i=0;i<8;++i)native_adreno_hung_job[i]=0;\n'
         '    if(guilty) {\n'
         '        native_adreno_hung_job[0]=guilty->fence;native_adreno_hung_job[1]=(uint32_t)guilty->owner;\n'
         '        native_adreno_hung_job[2]=guilty->submit_us;\n'
         '        native_adreno_hung_job[3]=guilty->ib_bytes|(uint64_t)guilty->word_count<<32;\n'
         '        native_adreno_hung_job[4]=guilty->context|(uint64_t)guilty->replays<<32;\n'
         '        native_adreno_hung_job[5]=clock && clock->now_us?clock->now_us(clock->cookie):0;\n'
         '        native_adreno_hung_job[6]=guilty->submit_us>native_adreno_hang_watch[0]?guilty->submit_us:'
         'native_adreno_hang_watch[0];\n'
         '        native_adreno_hung_job[7]=1;\n'
         '    }\n'
         '    IOReturn status=restart(cookie,ring(0),hung);\n', 1),
        ('    peekFetch(space,(uint64_t)words[21]<<32|words[20],&native_adreno_stall_mem[4+34]);\n',
         '    peekFetch(space,(uint64_t)words[21]<<32|words[20],&native_adreno_stall_mem[4+34]);\n'
         '    peekFetch(space,(uint64_t)words[14]<<32|words[13],native_adreno_stall_br_ib2);\n', 1),
    ),
    'NativeAdrenoPublish.cpp': (
        ('enum : UInt32 {NativeAdrenoExportMethod=0x7100,NativeAdrenoExportMaxPiece=3968};\n'
         'extern "C" int boot_log_export_put(uint32_t generation,uint32_t total,uint32_t offset,const '
         'void *data,uint32_t size) __attribute__((weak_import));\n',
         'enum : UInt32 {NativeAdrenoExportMethod=0x7100};\n', 1),
        ('        struct Piece {uint32_t generation,total,offset,bytes;};\n'
         '        char caller[20]={};proc_selfname(caller,sizeof caller);\n'
         '        Piece piece{};\n'
         '        if(input && input_size>=sizeof(piece))memcpy(&piece,input,sizeof(piece));\n'
         '        const bool valid=!output_size && input && input_size>=sizeof(piece) && piece.bytes '
         '&& piece.bytes<=NativeAdrenoExportMaxPiece &&\n'
         '            input_size==sizeof(piece)+piece.bytes && isRenderServer(caller,sizeof caller);\n'
         '        const int stored=valid && boot_log_export_put?boot_log_export_put(piece.generation,'
         'piece.total,piece.offset,\n'
         '            static_cast<const uint8_t *>(input)+sizeof(piece),piece.bytes):-1;\n'
         '        if(stored) {native_adreno_export_stats[1]=native_adreno_export_stats[1]+1;return '
         'kIOReturnBadArgument;}\n'
         '        native_adreno_export_stats[0]=native_adreno_export_stats[0]+1;\n'
         '        native_adreno_export_stats[2]=piece.generation;'
         'native_adreno_export_stats[3]=piece.total;\n'
         '        return kIOReturnSuccess;\n',
         '        native_adreno_export_stats[1]=native_adreno_export_stats[1]+1;\n'
         '        return kIOReturnBadArgument;\n', 1),
        ('    if(observed && kit==uint32_t(ArmSmmu4KFault)) {\n'
         '        uint32_t far[3]={};\n'
         '        if(!g.context->clearFault(image[7],far)) {\n'
         '            native_adreno_cp_image[18]=far[0];native_adreno_cp_image[19]=far[1];'
         'native_adreno_cp_image[20]=far[2];\n'
         '            const IOReturn again=g.context->observeContext(&kit,image);\n'
         '            native_adreno_cp_image[21]=kit|0x100;\n'
         "            /* The GPU touched an address the probe's table does not map: the switch itself "
         'worked. */\n'
         '            if(!again && !status && !freed)return kIOReturnSuccess;\n'
         '        }\n'
         '    }\n',
         '', 1),
        ("        /* The CP's switch must reach the bank: one NOP submission on a fresh address space,"
         " then the bank's TTBR0 is read back. A\n"
         "         * switch that did not land falls back to the CPU's. */\n"
         '        const IOReturn checked=checkCpSwitch();\n'
         '        native_adreno_cp_aperture[2]=uint32_t(checked);\n'
         '        if(checked && !submit->outstanding())(void)submit->setTableSwitching(1,\n'
         '            [](void *cookie,uint64_t ttbr0)->IOReturn {return '
         'static_cast<NativeAdrenoGpuContext *>(cookie)->writeTtbr0(ttbr0);},g.context);\n',
         '        const IOReturn checked=checkCpSwitch();\n'
         '        native_adreno_cp_aperture[2]=uint32_t(checked);\n'
         '        if(checked) {\n'
         '            service->detach(IOService::getPlatform());\n'
         '            service->release();\n'
         '            return checked;\n'
         '        }\n', 1),
        ('        FenceWaiter self{uint32_t(poll.fence),false,nullptr,nullptr};\n',
         '        FenceWaiter self{uint32_t(poll.fence),false,nullptr,nullptr};\n'
         '        IORWLock *const connected=lockWait && connection->defaultLocking?&connection->lock:nullptr;\n', 1),
        ('                IOLockLock(g.wake_lock);\n'
         '                if(self.armed) {\n'
         '                    slept=true;\n'
         '                    if(IOLockSleepDeadline(g.wake_lock,&self,deadline,THREAD_UNINT)==THREAD_TIMED_OUT)\n'
         '                        native_adreno_fence_wake[5]=native_adreno_fence_wake[5]+1;\n'
         '                }\n'
         '                IOLockUnlock(g.wake_lock);\n',
         '                if(connected)IORWLockUnlock(connected);\n'
         '                IOLockLock(g.wake_lock);\n'
         '                if(self.armed) {\n'
         '                    slept=true;\n'
         '                    if(IOLockSleepDeadline(g.wake_lock,&self,deadline,THREAD_UNINT)==THREAD_TIMED_OUT)\n'
         '                        native_adreno_fence_wake[5]=native_adreno_fence_wake[5]+1;\n'
         '                }\n'
         '                IOLockUnlock(g.wake_lock);\n'
         '                if(connected)IORWLockRead(connected);\n', 1),
        ('            if(!g.clock.idle || g.clock.idle(g.clock.cookie)) {\n',
         '            if(connected)IORWLockUnlock(connected);\n'
         '            const bool ended=!g.clock.idle || g.clock.idle(g.clock.cookie);\n'
         '            if(connected)IORWLockRead(connected);\n'
         '            if(ended) {\n', 1),
        ('IOReturn AGXDeviceUserClient::run(uint32_t method,const void *input,size_t input_size,void *output,'
         'size_t output_size)\n'
         '{\n'
         '    uint64_t lockClock[LockClockWords]={};\n'
         '    const uint64_t entered=mach_absolute_time();\n'
         '    const IOReturn status=runTimed(method,input,input_size,output,output_size,lockClock);\n',
         'extern "C" {volatile uint32_t native_adreno_client_calls[8][9];volatile uint64_t '
         'native_adreno_client_slots[8][4][2];\n'
         'char native_adreno_client_names[8][20];volatile uint32_t native_adreno_client_unrecorded;}\n'
         'static int clientCalls(int32_t pid,unsigned row,const char *name)\n'
         '{\n'
         '    const uint32_t key=uint32_t(pid)+1;\n'
         '    for(int i=0;i<8;++i) {\n'
         '        uint32_t held=__atomic_load_n(&native_adreno_client_calls[i][0],__ATOMIC_ACQUIRE);\n'
         '        if(!held && __atomic_compare_exchange_n(&native_adreno_client_calls[i][0],&held,key,false,'
         '__ATOMIC_ACQ_REL,\n'
         '            __ATOMIC_ACQUIRE)) {\n'
         '            native_adreno_client_calls[i][1]=row;\n'
         '            strlcpy(native_adreno_client_names[i],name,sizeof native_adreno_client_names[i]);\n'
         '            return i;\n'
         '        }\n'
         '        if(held==key)return i;\n'
         '    }\n'
         '    return -1;\n'
         '}\n'
         'IOReturn AGXDeviceUserClient::run(uint32_t method,const void *input,size_t input_size,void *output,'
         'size_t output_size)\n'
         '{\n'
         '    uint64_t lockClock[LockClockWords]={};\n'
         '    const uint64_t entered=mach_absolute_time();\n'
         '    const int calls=clientCalls(pid_,row_,name_);\n'
         '    int slot=-1;\n'
         '    if(calls<0)__atomic_fetch_add(&native_adreno_client_unrecorded,1,__ATOMIC_RELAXED);\n'
         '    else {\n'
         '        __atomic_fetch_add(&native_adreno_client_calls[calls][2],1,__ATOMIC_RELAXED);\n'
         '        for(int i=0;i<4 && slot<0;++i) {\n'
         '            uint64_t idle=0;\n'
         '            if(__atomic_compare_exchange_n(&native_adreno_client_slots[calls][i][0],&idle,entered,false,'
         '__ATOMIC_ACQ_REL,\n'
         '                __ATOMIC_RELAXED))slot=i;\n'
         '        }\n'
         '        if(slot>=0)__atomic_store_n(&native_adreno_client_slots[calls][slot][1],uint64_t(method),'
         '__ATOMIC_RELEASE);\n'
         '    }\n'
         '    const IOReturn status=runTimed(method,input,input_size,output,output_size,lockClock);\n'
         '    if(calls>=0) {\n'
         '        volatile uint32_t *record=native_adreno_client_calls[calls];\n'
         '        if(slot>=0)__atomic_store_n(&native_adreno_client_slots[calls][slot][0],uint64_t(0),'
         '__ATOMIC_RELEASE);\n'
         '        __atomic_fetch_add(&record[3],1,__ATOMIC_RELAXED);\n'
         '        if(!status && method==NativeAdrenoMethodSubmit)__atomic_fetch_add(&record[4],1,__ATOMIC_RELAXED);\n'
         '        if(!status && method==NativeAdrenoMethodBoAlloc)__atomic_fetch_add(&record[5],1,__ATOMIC_RELAXED);\n'
         '        if(!status && method==NativeAdrenoMethodBoImport)__atomic_fetch_add(&record[6],1,__ATOMIC_RELAXED);\n'
         '        __atomic_store_n(&record[7],method,__ATOMIC_RELAXED);\n'
         '        __atomic_store_n(&record[8],uint32_t(status),__ATOMIC_RELAXED);\n'
         '    }\n', 1),
    ),
}


def helper(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def tool(name):
    found = shutil.which(name) or f'/opt/homebrew/opt/llvm/bin/{name}'
    if not Path(found).is_file():
        raise SystemExit(f'{name} not found')
    return found


def run(command, **kwargs):
    return subprocess.run([str(part) for part in command], check=True, text=True, stdout=subprocess.PIPE,
                          timeout=300, **kwargs).stdout


def require(value, why):
    if not value:
        raise SystemExit(why)


def discriminator(name):
    mask = (1 << 64) - 1

    def rotl(value, bits):
        return ((value << bits) | (value >> (64 - bits))) & mask

    key = bytes([0xb5, 0xd4, 0xc9, 0xeb, 0x79, 0x10, 0x4a, 0x79, 0x6f, 0xec, 0x8b, 0x1b, 0x42, 0x87, 0x81, 0xd4])
    k0, k1 = struct.unpack('<2Q', key)
    v = [0x736f6d6570736575 ^ k0, 0x646f72616e646f6d ^ k1, 0x6c7967656e657261 ^ k0, 0x7465646279746573 ^ k1]

    def rounds(count):
        for _ in range(count):
            v[0] = (v[0] + v[1]) & mask
            v[1] = rotl(v[1], 13) ^ v[0]
            v[0] = rotl(v[0], 32)
            v[2] = (v[2] + v[3]) & mask
            v[3] = rotl(v[3], 16) ^ v[2]
            v[0] = (v[0] + v[3]) & mask
            v[3] = rotl(v[3], 21) ^ v[0]
            v[2] = (v[2] + v[1]) & mask
            v[1] = rotl(v[1], 17) ^ v[2]
            v[2] = rotl(v[2], 32)

    data = name.encode()
    full = len(data) & ~7
    for at in range(0, full, 8):
        word = struct.unpack_from('<Q', data, at)[0]
        v[3] ^= word
        rounds(2)
        v[0] ^= word
    tail = len(data) << 56 & mask
    for index, byte in enumerate(data[full:]):
        tail |= byte << (8 * index)
    v[3] ^= tail
    rounds(2)
    v[0] ^= tail
    v[2] ^= 0xff
    rounds(4)
    return (v[0] ^ v[1] ^ v[2] ^ v[3]) % 0xffff + 1


def header_text(abi, slots, pure):
    display, request, notify = abi['display'], abi['request'], abi.get('notify', {})
    base = abi['base_slots']
    by_slot = {slot: name for name, slot in abi['methods'].items()}
    renames = []
    for opaque, (name, suffix) in abi['names'].items():
        mangled = f'_ZN25IOMobileFramebufferLegacy{len(name)}{name}{suffix}'
        slot = abi['methods'].get(opaque) or int(opaque[len('opaque'):])
        require(discriminator(mangled) == slots[slot][1], f'the name {name} has the diversity of slot {slot}')
        renames.append(f'#define {opaque} {name}\n')
    leaves = ' '.join(f'LEAF({index})' for index in abi['leaves'])
    d, r, n = display, request, notify
    text = f'''#pragma once
#include <IOKit/IOService.h>
#include <libkern/libkern.h>
extern "C" OSObject *native_legacy_default_surface_create(OSObject *,uint32_t,uint32_t);
struct OriginalLegacySwapRequest;
struct OriginalLegacyStateRequest {{uint32_t skipRequested,requested,skipPowered,powered;uint8_t changed;\
uint8_t pad[11];}};
static constexpr unsigned kLegacyVsyncClients={d['vsync_clients']};
static constexpr unsigned kRequestRect0={r['rect0']},kRequestRect1={r['rect1']},kRequestMasks={r['masks']},\
kRequestOptions={r['options']},kRequestDims={r['dims']},kRequestSurfaces={r['surfaces']};
#define NATIVE_LEGACY_LEAVES(LEAF) {leaves}
#define NATIVE_LEGACY_DEFAULT_SURFACE 1
#define NATIVE_LEGACY_CANCEL_SWAPS 1
#define NATIVE_LEGACY_MACOS 1
static constexpr unsigned kLegacyCurrentSwap={d['current']};
static constexpr unsigned kRequestDropReasons={r.get('drop_reasons', 0)},kRequestSwapInfoA={r.get('swap_info_a', 0)},\
kRequestSwapInfoB={r.get('swap_info_b', 0)};
static constexpr unsigned kLegacySwapInfoTime={d.get('swap_info_time', 0)},\
kLegacySwapInfoHeld={d.get('swap_info_held', 0)};
static constexpr unsigned kNotifyAsyncReference={n.get('async_reference', 0)},kNotifyMask={n.get('mask', 0)},\
kNotifyLastTime={n.get('last_time', 0)};
static constexpr unsigned kLegacyDefaultSurface={d['default_surface']};
{''.join(renames)}class IOMobileFramebufferLegacy : public IOService {{
 OSDeclareAbstractStructors(IOMobileFramebufferLegacy)
 unsigned char originalPrivate[{abi['instance_size']}-sizeof(IOService)];
public:
 bool installDefaultSurface(uint32_t width,uint32_t height) {{
  auto self=reinterpret_cast<unsigned char *>(this);
  OSObject *root=nullptr,*surface=nullptr;
  memcpy(&surface,self+kLegacyDefaultSurface,sizeof(surface));
  if(surface)return true;
  memcpy(&root,self+{d['surface_root']},sizeof(root));
  if(!root)return false;
  surface=native_legacy_default_surface_create(root,width,height);
  if(!surface)return false;
  memcpy(self+kLegacyDefaultSurface,&surface,sizeof(surface));
  return true;
 }}
 void installBootDimensions(uint32_t width,uint32_t height) {{
  memcpy(reinterpret_cast<unsigned char *>(this)+{d['width']},&width,4);
  memcpy(reinterpret_cast<unsigned char *>(this)+{d['height']},&height,4);
 }}
 const OriginalLegacySwapRequest *pendingSwapRequest() const {{
  const OriginalLegacySwapRequest *request=nullptr;
  memcpy(&request,reinterpret_cast<const unsigned char *>(this)+{d['head']},sizeof(request));return request;
 }}
 bool activateOnlyPendingSwap(const OriginalLegacySwapRequest *request) {{
  auto self=reinterpret_cast<unsigned char *>(this);
  auto bytes=reinterpret_cast<const unsigned char *>(request);
  const void *current=nullptr,*head=nullptr,*tail=nullptr,*next=nullptr,*previous=nullptr;
  memcpy(&current,self+{d['current']},8);memcpy(&head,self+{d['head']},8);memcpy(&tail,self+{d['tail']},8);
  if(!request || current || head!=request)return false;
  memcpy(&next,bytes+{r['next']},8);memcpy(&previous,bytes+{r['prev']},8);
  if(previous!=self+{d['head']})return false;
  if(next) {{
   const void *link=self+{d['head']};
   memcpy(const_cast<unsigned char *>(reinterpret_cast<const unsigned char *>(next))+{r['prev']},&link,8);
  }} else if(tail!=bytes+{r['next']})return false;
  memcpy(self+{d['current']},&request,8);
  if(next) {{memcpy(self+{d['head']},&next,8);}}
  else {{const void *empty=nullptr,*emptyTail=self+{d['head']};memcpy(self+{d['head']},&empty,8);\
memcpy(self+{d['tail']},&emptyTail,8);}}
  return true;
 }}
 void free() override;
 bool init(OSDictionary *properties=nullptr) override;
 IOReturn setProperties(OSObject *) override;
 void systemWillShutdown(IOOptionBits) override;
 IOService *probe(IOService *,SInt32 *) override;
 bool start(IOService *) override;
 void stop(IOService *) override;
 IOWorkLoop *getWorkLoop() const override;
 IOReturn newUserClient(task_t,void *,UInt32,IOUserClient **) override;
 IOReturn setPowerState(unsigned long,IOService *) override;
'''
    for index in range(base, len(slots)):
        if index in by_slot:
            text += f' virtual {abi["prototypes"][by_slot[index]]};\n'
        elif index in pure:
            text += f' virtual __attribute__((noreturn)) void opaque{index}()=0;\n'
        else:
            text += (' virtual __attribute__((deprecated("Unclassified ABI: never call from source"))) '
                     f'void opaque{index}();\n')
    text += (f'}};\nstatic_assert(sizeof(IOMobileFramebufferLegacy)=={abi["instance_size"]},'
             '"Actual original instance extent");\n')
    return text


def macho(data):
    magic, cpu, _, _, count = struct.unpack_from('<5I', data)
    require(magic == 0xfeedfacf and cpu == 0x100000c, 'the object is no arm64 Mach-O object')
    commands, segments, offset = [], [], 32
    for _ in range(count):
        command, size = struct.unpack_from('<2I', data, offset)
        commands.append((command, offset, size))
        if command == 0x19:
            sections = []
            for index in range(struct.unpack_from('<I', data, offset + 64)[0]):
                at = offset + 72 + 80 * index
                address, length, fileoff = struct.unpack_from('<QQI', data, at + 32)
                sections.append({'name': data[at:at + 16].rstrip(b'\0').decode(), 'va': address, 'size': length,
                                 'fileoff': fileoff, 'command_offset': at})
            segments.append(sections)
        offset += size
    return commands, segments


def object_symbols(raw):
    commands, _ = macho(raw)
    table = next(at for command, at, _ in commands if command == 2)
    symbol_at, count, strings, _ = struct.unpack_from('<4I', raw, table + 8)
    found = []
    for index in range(count):
        name_at, kind, _, _, address = struct.unpack_from('<IBBHQ', raw, symbol_at + index * 16)
        found.append((raw[strings + name_at:raw.index(b'\0', strings + name_at)].decode(), address, kind))
    return found


def object_vtable(raw, found, name, count):
    _, segments = macho(raw)
    vtable = next(address for symbol, address, _ in found if symbol == name)
    entries = {}
    for sections in segments:
        for section in sections:
            if section['va'] <= vtable < section['va'] + section['size']:
                relocations, relocation_count = struct.unpack_from('<2I', raw, section['command_offset'] + 56)
                for index in range(relocation_count):
                    offset, bits = struct.unpack_from('<2I', raw, relocations + index * 8)
                    if bits >> 27 & 1 and bits >> 25 & 3 == 3 and bits >> 28 == 11:
                        word = struct.unpack_from('<Q', raw, section['fileoff'] + offset)[0]
                        entries[section['va'] + offset] = (found[bits & 0xffffff][0], word)
    return [entries.get(vtable + 16 + index * 8) for index in range(count)]


def signed_with(word, diversity):
    return word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == diversity


def vtable_plan(raw, abi, slots, pure, slide):
    symbols = object_symbols(raw)
    compiled = object_vtable(raw, symbols, '__ZTV19NativeLegacyDisplay', len(slots) + 1)
    require(all(compiled[:len(slots)]) and not compiled[len(slots)],
            f'the NativeLegacyDisplay vtable is not the {len(slots)} entries of the fixture')
    compiled = compiled[:len(slots)]
    for index, (name, word) in enumerate(compiled):
        require(signed_with(word, slots[index][1]),
                f'slot {index} ({name}) is not signed with IA, address diversity and the diversity '
                f'{slots[index][1]:#x}')
    family = range(*(int(value, 16) for value in abi['family_text']))
    bindings = {name: int(address, 16) + slide for name, address in abi['bindings'].items()}
    owned, native = [], []
    for index, (name, _) in enumerate(compiled):
        if name.startswith(('__ZN19NativeLegacyDisplay', '__ZNK19NativeLegacyDisplay')):
            owned.append(index)
        elif '25IOMobileFramebufferLegacy' in name:
            require(index not in pure, f'slot {index} is an original abstract target')
            require(bindings.get(name, slots[index][0] + slide) == slots[index][0] + slide,
                    f'{name} has two original addresses')
            bindings[name] = slots[index][0] + slide
        else:
            require(index < abi['base_slots'] and slots[index][0] not in family,
                    f'slot {index} ({name}) is no IOService slot the family leaves unchanged')
            native.append(index)
    require(pure <= set(owned), 'an original abstract slot has no owned implementation')
    undefined = {name for name, _, kind in symbols if kind == 1 and 'IOMobileFramebufferLegacy' in name}
    require(undefined <= set(bindings),
            'original class imports not bound: ' + ', '.join(sorted(undefined - set(bindings))))
    return bindings, owned, native


def family_bindings(raw, cls, base, abi, slide, family, kernel):
    found = object_symbols(raw)
    slots = [(int(address, 16), int(diversity, 16)) for address, diversity in abi['slots']]
    pure = int(abi['pure_target'], 16)
    bindings = {name: int(address, 16) + slide for name, address in abi['bindings'].items()}
    classes = tuple(f'{len(name)}{name}' for name in family)
    own = (f'__ZN{len(cls)}{cls}', f'__ZNK{len(cls)}{cls}')
    entries = object_vtable(raw, found, f'__ZTV{len(cls)}{cls}', len(slots) + 1)
    require(all(entries[:len(slots)]) and not entries[len(slots)],
            f'the {cls} vtable is not the {len(slots)} {base} entries of its fixture')
    used, overrides, inherited, service = set(), {}, [], []
    for index, (name, word) in enumerate(entries[:len(slots)]):
        require(signed_with(word, slots[index][1]),
                f'{cls} slot {index} ({name}) is not signed with IA, address diversity and the diversity '
                f'{slots[index][1]:#x}')
        if name.startswith(own):
            overrides[name[len(own[1] if name.startswith(own[1]) else own[0]):]] = index
        elif any(part in name for part in classes):
            require(slots[index][0] != pure, f'{cls} slot {index} is an original abstract target')
            require(bindings.setdefault(name, slots[index][0] + slide) == slots[index][0] + slide,
                    f'{name} has two original addresses')
            used.add(name)
            inherited.append(index)
        else:
            require(index < abi['base_slots'] and slots[index][0] in kernel and slots[index][0] != pure,
                    f'{cls} slot {index} ({name}) is no IOService slot the family leaves to the kernel')
            service.append(index)
    used |= {name for name, _, kind in found if kind == 1 and any(part in name for part in classes)}
    qualified = (f'__ZN{len(base)}{base}', f'__ZNK{len(base)}{base}')
    for name in sorted(used - set(bindings)):
        tail = next((name[len(prefix):] for prefix in qualified if name.startswith(prefix)), None)
        if tail in overrides:
            bindings[name] = slots[overrides[tail]][0] + slide
    require(used <= set(bindings), f'{cls} imports not bound: ' + ', '.join(sorted(used - set(bindings))))
    return {name: bindings[name] for name in used}, inherited, service


def family_plan(raw, cls, base, abi, slide, family, kernel):
    bound, inherited, service = family_bindings(raw, cls, base, abi, slide, family, kernel)
    data = next((name for name in sorted(bound) if name.endswith(DATA)), None)
    require(data and inherited and service, f'{cls} binds no class data, inherited family entry or IOService entry')
    slots = abi['slots']

    def moved(index, address):
        return dict(abi, slots=[[address, diversity] if at == index else [old, diversity]
                                for at, (old, diversity) in enumerate(slots)])

    reds = (("the first slot's diversity changed",
             dict(abi, slots=[[slots[0][0], hex(int(slots[0][1], 16) ^ 1)], *slots[1:]]), 'is not signed with IA'),
            (f'no binding for {data}', dict(abi, bindings={name: address for name, address in abi['bindings'].items()
                                                           if name != data}), 'imports not bound'),
            (f'slot {inherited[0]} at the abstract target', moved(inherited[0], abi['pure_target']),
             'original abstract target'),
            (f'slot {service[0]} at a family method', moved(service[0], slots[inherited[0]][0]),
             'is no IOService slot'),
            ('one slot fewer', dict(abi, slots=slots[:-1]), 'vtable is not the'))
    for why, changed, text in reds:
        require(refused(lambda: family_bindings(raw, cls, base, changed, slide, family, kernel), text),
                f'a {cls} fixture with {why} passes')
    return bound, len(slots), [why for why, _, _ in reds]


def same_collection(abi, other, name):
    for key in ('kernelcache_sha256', 'collection_slide'):
        require(other[key] == abi[key], f'{name} gives another {key} than {FIXTURE}')


def compile_source(build, target, record, source, output, includes, extra=()):
    command = build.compile_command(record, source, output, includes, list(extra))
    result = subprocess.run(command, cwd=record['directory'], text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    output.with_suffix('.log').write_text(result.stdout)
    if result.returncode:
        raise SystemExit(result.stdout[-6000:])
    target.check_object(output.read_bytes(), source.name)


def assemble(target, sdk, out, stem, bindings):
    text, addresses = binding_sources(bindings)
    for name, body in ((f'{stem}-bindings', text), (f'{stem}-addresses', addresses)):
        (out / f'{name}.S').write_text(body)
        run(['xcrun', 'clang', '-target', target.TRIPLE, '-isysroot', sdk, '-c', out / f'{name}.S', '-o',
             out / f'{name}.o'])
    return [out / f'{stem}-bindings.o', out / f'{stem}-addresses.o']


def refused(call, text):
    try:
        call()
    except SystemExit as stop:
        return text in str(stop)
    return False


def binding_sources(bindings):
    text, addresses = '.text\n.p2align 2\n', ''
    for name, address in sorted(bindings.items()):
        if name.startswith('__ZTV') or name.endswith(DATA):
            addresses += f'.globl {name}\n.set {name}, {address:#x}\n'
        else:
            addresses += f'.globl {name}.original\n.set {name}.original, {address:#x}\n'
            text += f'.globl {name}\n{name}:\n bti c\n b {name}.original\n'
    return text, addresses


def symbols(nm, paths):
    defined, wanted = set(), set()
    for path in paths:
        for line in run([nm, '-P', path]).splitlines():
            parts = line.split()
            if len(parts) < 2:
                continue
            if parts[1] in ('U', 'w', 'v'):
                wanted.add(parts[0])
            elif parts[1] in ('T', 't', 'D', 'd', 'S', 's', 'B', 'b', 'C', 'A', 'W', 'V'):
                defined.add(parts[0])
    return defined, wanted


def weak_imports(nm, paths):
    found, signed = set(), set()
    for path in paths:
        imported = symbols(nm, [path])[1]
        for line in run([nm, '-m', path]).splitlines():
            if '(undefined)' in line and ' weak ' in f' {line} ':
                name = line.split()[-1]
                if name.startswith('l_') and name.endswith('.ptrauth'):
                    signed.add(name)
                    target = name[1:-len('.ptrauth')]
                    require(target in imported, f'{name} reads as the signed pointer to {target}, which {path.name} '
                            'does not import')
                    name = target
                found.add(name)
    return found, signed


def view(source, edits, out):
    text = source.read_text()
    for old, new, count in edits:
        found = text.count(old)
        require(found == count, f'{source.name} holds {found} of the text its view replaces {count} times, '
                f'{old.strip().splitlines()[0][:60]!r}: the pin moved it')
        text = text.replace(old, new)
    path = out / source.name
    path.write_text(text)
    return path


def kernel_symbols(tree, nm):
    names = helper('xnu_symbols', tree / 'scripts/xnu_symbols.py').kernel_names(tree)
    resource = Path(run(['xcrun', 'clang', '-print-resource-dir']).strip())
    builtins = [path for path in (*sorted((tree / '.cache/fakeroot/usr/local/lib/kernel').glob('*.a')),
                                  resource / 'lib/darwin/libclang_rt.cc_kext.a') if path.is_file()]
    require(names, 'the kernel objects of link.filelist define no symbol: a kernel pass runs before this recipe')
    require(builtins, 'no archive of the kernel link\'s compiler builtins is in the tree or the toolchain')
    return names | symbols(nm, builtins)[0], builtins


def profile_archives(tree, catalog, arch):
    profile = catalog.resolve().parent / 'profiles/arch' / arch / 'profile.toml'
    require(profile.is_file(), f'{profile} is missing: the kernel link force-loads the archives of its components')
    entries = {entry['id']: entry for entry in tomllib.loads(catalog.read_text())['component']}
    names = tomllib.loads(profile.read_text()).get('components', {}).get('include', [])
    require(names and all(name in entries for name in names),
            f'{profile} includes no component or one that {catalog} does not list: {names}')
    archives = [tree / path for name in names for path in entries[name].get('outputs', []) if path.endswith('.a')]
    require(archives and all(path.is_file() for path in archives),
            f'the archives of {profile}\'s components are missing: ' + ', '.join(str(path) for path in archives) +
            '; the kernel archive plan builds them before this recipe')
    return archives


def imported(name):
    return name[1:-len('.ptrauth')] if name.startswith('l_') and name.endswith('.ptrauth') else name


def hook_failures(nm, objects, storage, kernel, ux, linked):
    defined, wanted = symbols(nm, objects)
    elsewhere = symbols(nm, [storage])[0]
    weak, signed = weak_imports(nm, objects)
    known = defined | elsewhere | kernel
    others = ', '.join([storage.name, *(path.name for path in linked)])
    found = [f'{name} is not defined in the archive' for name in DEFINED if name not in defined]
    found += [f'{name} is imported and defined neither in the archive, nor in {others}, nor in the kernel'
              for name in sorted(wanted - known) if name.startswith(BOARD)]
    found += [f'{name} is a weak import that neither the archive, {others} nor the kernel defines, which a '
              'static kernel link refuses' for name in sorted(weak - known)]
    for path in ux:
        if path in objects:
            found += [f'{name} is an import of {path.name} that neither the archive, {others} nor the kernel '
                      'defines' for name in sorted({imported(name) for name in symbols(nm, [path])[1]} - known)]
    resolved = sorted(name for name in (wanted | weak) - defined if name in elsewhere and
                      (name.startswith(BOARD) or name in weak))
    return found, resolved, signed


def main():
    parser = argparse.ArgumentParser(prog='build-tb321fu-legacy-display.py')
    parser.add_argument('--tree', type=Path, default=ROOT)
    parser.add_argument('--device', type=Path, default=os.environ.get('UNIXNU_DEVICE'))
    args = parser.parse_args()
    if not args.device:
        parser.error('UNIXNU_DEVICE is not set; run through unixnu build kernel')
    tree, device = args.tree.resolve(), Path(args.device).resolve()
    if (os.environ.get('UNIXNU_IPSW_BUILD') != BUILD or os.environ.get('UNIXNU_XNU_ARCH') != 'arm64e' or
            os.environ.get('UNIXNU_XNU_TARGET') != 'macosx'):
        parser.error(f'this archive is for the arm64e kernel of the macOS {BUILD} profile')
    build = helper('display_compile', tree / 'scripts/build-sheng-source-drivers.py')
    target = helper('display_target', tree / 'scripts/kernel_target.py')
    fixture = device / 'scripts' / FIXTURE
    abi = json.loads(fixture.read_text())
    require(abi.get('abi') == 'macos' and abi.get('build') == BUILD, f'{FIXTURE} is not the macOS {BUILD} fixture')
    driver = tree / 'drivers/GopFramebuffer'
    require(all((driver / name).is_file() for name in DRIVER), f'{driver} lacks the NativeLegacyDisplay sources')
    out = tree / 'build/native-legacy-display'
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    checks = []

    def passed(text):
        checks.append(text)
        print(text, flush=True)

    slide = int(abi['collection_slide'], 16)
    require(abi['kernelcache_sha256'] == KERNEL_TEXT[0],
            f'the kernel text range is of kernelcache {KERNEL_TEXT[0][:8]}, not of the {FIXTURE} collection')
    kernel = range(*KERNEL_TEXT[1:])
    slots = [(int(address, 16), int(diversity, 16)) for address, diversity in abi['slots']]
    pure_target = int(abi['pure_target'], 16)
    pure = {index for index, (address, _) in enumerate(slots) if address == pure_target}
    (out / 'OriginalLegacyFramebufferABI.h').write_text(header_text(abi, slots, pure))
    passed(f'header: {len(slots)} slots of the {BUILD} IOMobileFramebufferLegacy, {len(abi["names"])} names with '
           'their slot diversities')
    print(run(['python3', tree / 'scripts/build-arm-driver.py', 'NativeLegacyDisplay'], cwd=tree), end='')
    obj = out / 'NativeLegacyDisplay.o'
    bindings, owned, native = vtable_plan(obj.read_bytes(), abi, slots, pure, slide)
    passed(f'vtable: {len(slots)} entries signed with the original diversities, {len(owned)} owned, {len(native)} '
           f'IOService, {len(bindings)} original bindings at the fixture addresses plus {slide:#x}')
    sdk = run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path']).strip()
    originals = assemble(target, sdk, out, 'original', bindings)
    objcopy, nm = tool('llvm-objcopy'), tool('llvm-nm')
    late = out / 'NativeLegacyDisplay.late.o'
    run([objcopy, '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={INIT}', obj, late])
    recipe = tree / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json'
    record = json.loads(recipe.read_text().strip().rstrip(','))
    includes = ['-I', str(tree / '.cache/xnu-work/osfmk')]
    aes_fixture = device / 'scripts' / AES_FIXTURE
    aes_abi = json.loads(aes_fixture.read_text())
    same_collection(abi, aes_abi, AES_FIXTURE)
    require(refused(lambda: same_collection(abi, dict(aes_abi, collection_slide=hex(slide + 0x4000)), AES_FIXTURE),
                    'collection_slide'), f'{AES_FIXTURE} with another collection slide passes')
    require(int(aes_abi['instance_size'], 16) == AES_INSTANCE,
            f'{AES_FIXTURE} gives IOAESAccelerator {aes_abi["instance_size"]} bytes, not the {AES_INSTANCE:#x} of '
            'OriginalAESABI.h')
    aes_driver = tree / 'drivers/SoftwareAES'
    require(all((aes_driver / name).is_file() for name in AES_SOURCES),
            f'{aes_driver} lacks NativeAES: board.toml includes SoftwareAES so that the build tree links it')
    aes_out = out / 'software-aes'
    aes_out.mkdir()
    aes_object = aes_out / 'NativeAES.o'
    compile_source(build, target, record, aes_driver / 'NativeAES.cpp', aes_object, includes,
                   ['-DNATIVE_AES_DARWIN26=1'])
    aes_raw = aes_object.read_bytes()
    aes_bindings, aes_slots, aes_reds = family_plan(aes_raw, 'NativeAES', 'IOAESAccelerator', aes_abi, slide,
                                                    AES_FAMILY, kernel)
    aes_late = aes_out / 'NativeAES.late.o'
    run([objcopy, '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={AES_INIT}', aes_object, aes_late])
    aes_probe = aes_out / 'SoftwareAes.o'
    aes_source = device / 'package/SoftwareAes.cpp'
    compile_source(build, target, record, aes_source, aes_probe, includes)
    aes_objects = [aes_late, *assemble(target, sdk, aes_out, 'aes', aes_bindings), aes_probe]
    passed(f'aes: NativeAES.cpp against {AES_FIXTURE}, {aes_slots} entries signed with the original diversities and '
           f'each IOService entry on kernel code, {len(aes_bindings)} original bindings, the IOAESAccelerator of '
           f'{aes_abi["instance_size"]} bytes; fixtures with ' + ', '.join(aes_reds) + ' refused, and one with '
           'another collection slide')
    net_fixture = device / 'scripts' / NET_FIXTURE
    net_abi = json.loads(net_fixture.read_text())
    same_collection(abi, net_abi, NET_FIXTURE)
    net_out = out / 'ethernet'
    (net_out / 'include/IOKit').mkdir(parents=True)
    headers = tree / '.cache' / NET_HEADERS
    if not (headers / 'IONetworkController.h').is_file():
        run(['git', 'clone', '-q', '--depth', '1', '--branch', NET_HEADERS, NET_HEADERS_GIT, headers])
    pinned = run(['git', '-C', headers, 'rev-parse', 'HEAD']).strip()
    require(pinned == NET_HEADERS_COMMIT, f'{headers} is at {pinned}, not {NET_HEADERS} {NET_HEADERS_COMMIT}')
    (net_out / 'include/IOKit/network').symlink_to(headers)
    macosx = run(['xcrun', '--sdk', 'macosx', '--show-sdk-path']).strip()
    kernel_headers = f'{macosx}/System/Library/Frameworks/Kernel.framework/Headers'
    net_object = net_out / 'Ethernet.o'
    net_source = device / 'package/network/Ethernet.cpp'
    compile_source(build, target, record, net_source, net_object, ['-I', str(net_out / 'include'), *includes],
                   ['-idirafter', kernel_headers, f'-DTB321FU_ETHERNET_CONTROLLER_SIZE={net_abi["instance_size"]}',
                    f'-DTB321FU_ETHERNET_INTERFACE_SIZE={net_abi["interface_instance_size"]}'])
    net_raw = net_object.read_bytes()
    net_bindings, net_slots, net_reds = family_plan(net_raw, 'Tb321fuEthernet', 'IOEthernetController', net_abi, slide,
                                                    NET_FAMILY, kernel)
    net_late = net_out / 'Ethernet.late.o'
    run([objcopy, '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={NET_INIT}', net_object, net_late])
    net_objects = [net_late, *assemble(target, sdk, net_out, 'eth', net_bindings)]
    passed(f'ethernet: Ethernet.cpp with the {NET_HEADERS} headers at {NET_HEADERS_COMMIT[:8]} against {NET_FIXTURE}, '
           f'{net_slots} IOEthernetController entries signed with the original diversities and each IOService entry '
           f'on kernel code, {len(net_bindings)} original bindings, the controller of {net_abi["instance_size"]} '
           'bytes; fixtures with ' + ', '.join(net_reds) + ' refused')
    kit = tree / 'kits/ArmSmmu4K'
    kit_sources = [kit / f'{name}.c' for name in KIT]
    require(all(path.is_file() for path in kit_sources) and (kit / 'LICENSE').is_file(),
            f'{kit} lacks the ArmSmmu4K sources or their LICENSE: board.toml includes ArmSmmu4K so that the build '
            'tree links it')
    c_recipe = tree / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/osfmk/DEVELOPMENT/startup.o.json'
    c_record = json.loads(c_recipe.read_text().strip().rstrip(','))
    kit_out = out / 'arm-smmu-4k'
    kit_out.mkdir()
    kit_objects = [kit_out / f'{name}.o' for name in KIT]
    for kit_source, kit_object in zip(kit_sources, kit_objects):
        compile_source(build, target, c_record, kit_source, kit_object, ['-I', str(kit)])
    passed(f'arm-smmu-4k: {", ".join(KIT)} of {kit} with the kernel C recipe, for the GMU and GPU context banks')
    adreno, pm4, catalog = tree / 'drivers/Adreno740', tree / 'kits/AdrenoPM4', tree / 'components.toml'
    require(catalog.is_symlink(),
            f'{catalog} is no link: the script finds the UniXNU checkout\'s drivers/Adreno740 through the tree\'s '
            'link to the checkout\'s components.toml')
    checkout = catalog.resolve().parent / 'drivers/Adreno740'
    require(adreno.is_symlink() or not adreno.exists(),
            f'{adreno} is no link: the tree takes drivers/Adreno740 only by this script\'s link to {checkout}')
    if adreno.is_symlink():
        adreno.unlink()
    adreno.symlink_to(checkout)
    adreno_sources = [adreno / f'{name}.cpp' for name in ADRENO]
    require(all(path.is_file() for path in adreno_sources) and (adreno / 'LICENSE').is_file() and
            (pm4 / 'AdrenoPM4.c').is_file() and (pm4 / 'LICENSE').is_file(),
            f'{adreno} or {pm4} lacks the sources of the Metal device or their LICENSE: board.toml includes AdrenoPM4 '
            f'so that the build tree links it, and this script links drivers/Adreno740 to {checkout}')
    adreno_out = out / 'adreno740'
    adreno_out.mkdir()
    pm4_object = adreno_out / 'AdrenoPM4.o'
    compile_source(build, target, c_record, pm4 / 'AdrenoPM4.c', pm4_object, ['-I', str(pm4)])
    gpu_includes = ['-I', str(adreno), '-I', str(kit), '-I', str(pm4), '-I', str(device / 'package/gpu'), *includes]
    adreno_objects, views = [], []
    for adreno_source in adreno_sources:
        if adreno_source.name in VIEWS:
            adreno_source = view(adreno_source, VIEWS[adreno_source.name], adreno_out)
            views.append(adreno_source)
        adreno_object = adreno_out / f'{adreno_source.stem}.o'
        compile_source(build, target, record, adreno_source, adreno_object, gpu_includes)
        adreno_objects.append(adreno_object)
    passed(f'adreno740: {len(ADRENO)} sources of {adreno}, linked to {checkout}, with the kernel IOKit recipe, '
           'the views of ' +
           ', '.join(f'{name} ({len(edits)} counted replacements)' for name, edits in VIEWS.items()) +
           f', and AdrenoPM4.c of {pm4} with the kernel C recipe')
    require(target.ARCH == 'arm64e' and target.IOS_VERSION.split('.')[0] == '27',
            'the accelerator recipe binds the arm64e fileset of the 27 profile')
    accelerator_recipe = tree / 'scripts/build-adreno740-accelerator.py'
    print(run(['python3', accelerator_recipe], cwd=tree), end='')
    accelerator_out = tree / 'build/adreno740-accelerator'
    accelerator_report = json.loads((accelerator_out / 'build-report.json').read_text())
    plan_path = tree / 'build/gpu-analysis' / ACCELERATOR_FIXTURE
    plan = json.loads(plan_path.read_text())
    require(accelerator_report['original_abi_sha256'] == sha(plan_path) and plan['base_class'] == 'IOAccelerator',
            f'the accelerator recipe bound another fixture than its {ACCELERATOR_FIXTURE}')
    require(sha(plan_path) == sha(tree / 'scripts/data' / ACCELERATOR_FIXTURE),
            f'{plan_path} is not scripts/data/{ACCELERATOR_FIXTURE} of the UniXNU tree')
    same_collection(abi, plan, ACCELERATOR_FIXTURE)
    accelerator_objects = [accelerator_out / name for name in ACCELERATOR]
    require(all(path.is_file() for path in accelerator_objects), f'{accelerator_out} lacks ' + ', '.join(ACCELERATOR))
    passed(f'accelerator: AGXAccelerator of {accelerator_recipe.name} over the IOAccelerator of {ACCELERATOR_FIXTURE}, '
           f'kernelcache {plan["kernelcache_sha256"][:8]} at slide {plan["collection_slide"]}')
    print(run(['python3', tree / 'scripts/build-arm-driver.py', 'NativeGOPPresenter'], cwd=tree), end='')
    gop_late = out / 'NativeGOPPresenter.late.o'
    run([objcopy, '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={GOP_INIT}',
         tree / 'build/native-gop-presenter/NativeGOPPresenter.o', gop_late])
    gpu_source, metal_source = device / 'package/gpu/Gpu.cpp', device / 'package/gpu/Metal.cpp'
    heat_source, tour_source = device / 'package/Heat.cpp', device / 'package/Tour.cpp'
    wifi_source, pcie_source = device / 'package/wifi/Wifi.cpp', device / 'package/wifi/Pcie.cpp'
    gpu, metal, heat, tour, wifi = (out / name for name in ('Gpu.o', 'Metal.o', 'Heat.o', 'Tour.o', 'Wifi.o'))
    panel_source, panel = device / 'package/Panel.cpp', out / 'Panel.o'
    reads_source, reads = device / 'package/FrameReads.cpp', out / 'FrameReads.o'
    pcie, window, messages, keys = (out / name for name in ('Pcie.o', 'Window.o', 'Msi.o', 'Keys.o'))
    window_source, messages_source, keys_source = (pcie_source.with_name(name) for name in
                                                   ('Window.cpp', 'Msi.cpp', 'Keys.cpp'))
    compile_source(build, target, record, gpu_source, gpu, gpu_includes)
    compile_source(build, target, record, metal_source, metal, gpu_includes)
    compile_source(build, target, record, heat_source, heat, gpu_includes)
    compile_source(build, target, record, panel_source, panel, gpu_includes)
    compile_source(build, target, record, reads_source, reads, ['-I', str(driver), *gpu_includes])
    compile_source(build, target, record, tour_source, tour, gpu_includes)
    compile_source(build, target, record, wifi_source, wifi, gpu_includes)
    compile_source(build, target, record, pcie_source, pcie, gpu_includes)
    compile_source(build, target, record, window_source, window, gpu_includes)
    compile_source(build, target, record, messages_source, messages, gpu_includes)
    compile_source(build, target, record, keys_source, keys, gpu_includes)
    touch_fixture = device / 'scripts' / TOUCH_FIXTURE
    touch_abi = json.loads(touch_fixture.read_text())
    same_collection(abi, touch_abi, TOUCH_FIXTURE)
    spi = catalog.resolve().parent / 'drivers/QcomGeniSpi'
    require((spi / 'GeniSpi.h').is_file() and (spi / 'LICENSE').is_file(),
            f'{spi} lacks GeniSpi.h or its LICENSE: Touch.cpp takes the register names of the UniXNU checkout\'s '
            'drivers/QcomGeniSpi, found through the tree\'s components.toml link')
    touch_out = out / 'touch'
    (touch_out / 'include/IOKit').mkdir(parents=True)
    hid_headers = tree / '.cache' / HID_HEADERS
    if not (hid_headers / 'IOHIDFamily/IOHIDDevice.h').is_file():
        run(['git', 'clone', '-q', '--depth', '1', '--branch', HID_HEADERS, HID_HEADERS_GIT, hid_headers])
    pinned = run(['git', '-C', hid_headers, 'rev-parse', 'HEAD']).strip()
    require(pinned == HID_HEADERS_COMMIT, f'{hid_headers} is at {pinned}, not {HID_HEADERS} {HID_HEADERS_COMMIT}')
    (touch_out / 'include/IOKit/hid').symlink_to(hid_headers / 'IOHIDFamily')
    touch_source, touch_object = device / 'package/touch/Touch.cpp', touch_out / 'Touch.o'
    compile_source(build, target, record, touch_source, touch_object,
                   ['-I', str(touch_out / 'include'), '-I', str(spi), *gpu_includes],
                   ['-idirafter', kernel_headers, f'-DTB321FU_HID_DEVICE_SIZE={touch_abi["instance_size"]}'])
    touch_raw = touch_object.read_bytes()
    touch_bindings, touch_slots, touch_reds = family_plan(touch_raw, 'Tb321fuTouch', 'IOHIDDevice', touch_abi, slide,
                                                          TOUCH_FAMILY, kernel)
    touch_late = touch_out / 'Touch.late.o'
    run([objcopy, '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={TOUCH_INIT}', touch_object,
         touch_late])
    touch_objects = [touch_late, *assemble(target, sdk, touch_out, 'hid', touch_bindings)]
    passed(f'touch: Touch.cpp with the {HID_HEADERS} headers at {HID_HEADERS_COMMIT[:8]} as IOKit/hid before the '
           f'macOS SDK\'s Kernel.framework headers, and GeniSpi.h of {spi}, against {TOUCH_FIXTURE}, {touch_slots} '
           'IOHIDDevice entries signed with the original diversities and each '
           f'IOService entry on kernel code, {len(touch_bindings)} original bindings, the IOHIDDevice of '
           f'{touch_abi["instance_size"]} bytes; GeniSpi.c not compiled; fixtures with ' + ', '.join(touch_reds) +
           ' refused')
    tasks_source, tasks = device / 'package/Tasks.c', out / 'Tasks.o'
    compile_source(build, target, c_record, tasks_source, tasks, [])
    picture_source, picture = device / 'package/Picture.c', out / 'Picture.o'
    compile_source(build, target, c_record, picture_source, picture, [])
    passed(f'tasks: {tasks_source.name} with the kernel C recipe, for the cpu, swap thread, task, top and threads '
           f'lines, and {picture_source.name}, for the pictures of the panel memory')
    wifi_bsd, openbsd = device / 'package/wifi/bsd', tomllib.loads((device / 'upstream.toml').read_text())['openbsd']
    wifi_script, wifi_cache = device / 'scripts/wifi_bsd.py', tree / '.cache' / f'openbsd-{openbsd["commit"][:8]}'
    wifi_objects, wifi_imports, wifi_text = helper('wifi_bsd', wifi_script).build(
        c_record, target, nm, tool('llvm-objdump'), openbsd, wifi_bsd, device / 'patches/qwz', wifi_cache, out / 'wifi',
        device / 'scripts/wifi-cases')
    passed(wifi_text)
    driver_source, wifi_driver = wifi_bsd / 'Kernel.cpp', out / 'WifiDriver.o'
    compile_source(build, target, record, driver_source, wifi_driver, gpu_includes)
    host_source, wifi_host = wifi_bsd / 'Host.cpp', out / 'WifiHost.o'
    compile_source(build, target, record, host_source, wifi_host, gpu_includes)
    source = device / 'package/Display.cpp'
    display = out / 'Display.o'
    compile_source(build, target, record, source, display, includes)
    objects = [late, *originals, *aes_objects, *net_objects, *touch_objects, *kit_objects, pm4_object,
               *adreno_objects, *accelerator_objects, gop_late, gpu, metal, heat, tour, wifi, pcie,
               window, messages, keys, wifi_driver, wifi_host, *wifi_objects, tasks, picture, panel, reads,
               display]
    ux = [*kit_objects, pm4_object, *adreno_objects, accelerator_objects[0], gop_late, gpu, metal, heat, tour, wifi,
          pcie, window, messages, keys, wifi_driver, wifi_host, tasks, picture, panel, reads]
    storage = tree / 'build/tb321fu-source-storage/libTb321fuSourceStorage.a'
    require(storage.is_file(), f'{storage} is missing: build-tb321fu-source-storage.py builds it before this recipe')
    kernel, builtins = kernel_symbols(tree, nm)
    linked = profile_archives(tree, catalog, target.ARCH)
    kernel |= symbols(nm, linked)[0]
    wifi_missing = sorted(wifi_imports - kernel - symbols(nm, [wifi_driver, wifi_host, keys])[0])
    require(not wifi_missing, f'neither the kernel, {driver_source.name}, {host_source.name} nor {keys_source.name} ' +
            'defines ' + ', '.join(wifi_missing) + ', which the Wi-Fi objects import')
    failures, resolved, signed = hook_failures(nm, objects, storage, kernel, ux, linked)
    red = hook_failures(nm, objects[:-1], storage, kernel, ux, linked)[0]
    publish = adreno_out / 'NativeAdrenoPublish.o'
    unpublished = hook_failures(nm, [path for path in objects if path != publish], storage, kernel, ux, linked)[0]
    if (failures or not any('nor in the kernel' in line for line in red) or
            not any(line.startswith('_native_adreno_fences ') for line in unpublished)):
        raise SystemExit('the display imports:\n' + '\n'.join(
            failures or ['an archive without Display.o or without NativeAdrenoPublish.o passes']))
    passed('imports: every native_ and sheng_ import, every weak import of the archive and every import of the '
           f'{len(ux) - 15} UniXNU objects, Gpu.o, Metal.o, Heat.o, Tour.o, Wifi.o, Pcie.o, Window.o, Msi.o, Keys.o, '
           f'WifiDriver.o, WifiHost.o, Tasks.o, Picture.o, Panel.o and FrameReads.o is defined in it, in '
           f'{storage.name} (' +
           (', '.join(resolved) or 'none') +
           ') or in the kernel\'s objects, ' + ', '.join(path.name for path in builtins) + ' and the arch profile\'s ' +
           ', '.join(path.name for path in linked) + ', with ' +
           (', '.join(sorted(signed)) or 'no signed pointer entry') + ' read as the imports they sign, each an '
           'import of its object; the probes, the guard, the mapping hook and the presenter\'s and the '
           'accelerator\'s initializers are defined; the archive without Display.o refused, and without '
           'NativeAdrenoPublish.o refused')
    archive = out / 'libNativeLegacyDisplay.late.a'
    archive.unlink(missing_ok=True)
    run(['xcrun', 'ar', 'rcs', archive, *objects])
    sources = ([driver / name for name in DRIVER] + [aes_driver / name for name in AES_SOURCES] +
               [source, aes_source, net_source, *kit_sources, pm4 / 'AdrenoPM4.c', *adreno_sources, *views,
                adreno / 'NativeAdrenoAccelerator.cpp', accelerator_recipe, plan_path, gpu_source,
                gpu_source.with_name('Gpu.h'), metal_source, heat_source, heat_source.with_name('Heat.h'), tour_source,
                tour_source.with_name('TourScript.h'), wifi_source, wifi_source.with_name('Wifi.h'), pcie_source,
                pcie_source.with_name('PcieWords.h'), pcie_source.with_name('DmaWords.h'), window_source,
                messages_source, pcie_source.with_name('Driver.h'), keys_source, keys_source.with_name('Keys.h'),
                wifi_script,
                *sorted(path for path in wifi_bsd.rglob('*') if path.is_file()),
                *sorted((device / 'patches/qwz').iterdir()), *sorted((device / 'scripts/wifi-cases').iterdir()),
                *(net_source.with_name(name) for name in ('Address.h', 'FrameCount.h', 'FrameList.h', 'LinkRule.h')),
                *sorted(path for path in wifi_cache.rglob('*') if path.is_file()), tasks_source,
                tasks_source.with_name('FrameReports.h'), tasks_source.with_name('Rows.h'), picture_source,
                picture_source.with_name('PictureRecord.h'), panel_source, panel_source.with_name('PanelWords.h'),
                reads_source, reads_source.with_name('FrameRuns.h'),
                fixture, aes_fixture, net_fixture,
                touch_source, touch_source.with_name('TouchProtocol.h'), spi / 'GeniSpi.h', touch_fixture,
                *sorted(headers.glob('*.h')), *sorted((hid_headers / 'IOHIDFamily').glob('*.h')),
                Path(__file__).resolve()])
    report = dict(source_sha256={str(path): sha(path) for path in sources},
                  generated_abi_sha256=sha(out / 'OriginalLegacyFramebufferABI.h'),
                  kernelcache_sha256=abi['kernelcache_sha256'], compiled_object_sha256=sha(obj),
                  archive_sha256=sha(archive), bindings={name: hex(address) for name, address in bindings.items()},
                  aes_bindings={name: hex(address) for name, address in aes_bindings.items()},
                  ethernet_bindings={name: hex(address) for name, address in net_bindings.items()},
                  touch_bindings={name: hex(address) for name, address in touch_bindings.items()},
                  virtual_entries=len(slots), owned_entries=owned, inherited_native_entries=native,
                  target=target.TRIPLE, checks=checks)
    (out / 'build-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(archive)


if __name__ == '__main__':
    main()
