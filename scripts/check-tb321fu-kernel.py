#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import importlib.util
import re
import shutil
import struct
import subprocess
from pathlib import Path

DEFINED = ('_native_source_storage_start', '_native_ufs_source_create', '_verified_root_key',
           '_native_ufs_store_open', '_native_source_root_policies_load', '_native_ram_block_volume_seed',
           '_native_owner_root_authenticated_opens', '_sheng_boot_watchdog_policy', '_boot_log_start',
           '_pmap_apply_user_tcr', '_native_ram_block_gpu_addon', '_native_key_store_start', '_native_aks_device_id',
           '_native_keyevents_allocate', '_native_initproc_trace', '_native_legacy_display_probe',
           '_native_legacy_display_late_probe', '_native_legacy_display_allocate', '_native_legacy_backend_guard',
           '_native_software_aes_load', '_native_software_aes_start', '_native_ethernet_load', '_native_ethernet_start',
           '_native_crash_exit_trace', '_native_tb321fu_gpu_start', '_native_adreno_publish', '_native_gpu_dcvs',
           '_native_gop_handoff_call', '_native_touch_load', '_native_touch_start', '_native_gpu_ladder',
           '_native_ufs_touch_stream', '_native_ufs_touch_faults', '_native_ufs_touch_stream_a3',
           '_native_ufs_touch_iova', '_native_ufs_touch_va', '_native_ufs_touch_pa', '_native_ufs_touch_bytes',
           '_native_ufs_touch_error', '_native_ufs_wifi_stream', '_native_ufs_wifi_tables', '_native_ufs_wifi_error',
           '_native_ufs_wifi_faults', '_ArmSmmu4KBuild', '_ArmSmmu4KEncodeContext',
           '_ArmSmmu4KValidateContextReadback', '_native_tb321fu_heat', '_sysctl__kern_tb321fu_heat',
           '_native_tb321fu_tour_size', '_sysctl__kern_tb321fu_tour_size', '_native_tb321fu_tour_window',
           '_sysctl__kern_tb321fu_tour_window', '_native_tb321fu_note',
           '_sysctl__kern_tb321fu_note', '_native_tb321fu_tasks_held', '_native_macos_gpu_bundle_vnode_allowed',
           '_native_tb321fu_bind',
           '_sysctl__kern_tb321fu_bind', '_sysctl__kern_tb321fu_repeat_tlbi',
           '_native_tb321fu_picture', '_boot_log_picture', '_boot_log_panic', '_native_tb321fu_tour_start',
           '_native_tb321fu_tour_touch', '_native_touch_swap', '_native_tb321fu_key_start', '_tb321fu_power_restart',
           '_qwzk_qwz_attach', '_qwzk_qwz_init', '_qwzk_ieee80211_ifattach', '_qwzk_ieee80211_input',
           '_wifiStart', '_wifiStop', '_wifiInterrupt', '_wifiLock', '_wifiEnd', '_wifiFirmwareRead', '_wifiHostSay',
           '_native_tb321fu_wifi_start', '_native_touch_settled', '_tb321fu_access_open', '_tb321fu_access_close',
           '_tb321fu_watchdog_ping', '_tb321fu_sched_rule', '_tb321fu_sched_counts', '_tb321fu_sched_longest',
           '_tb321fu_wake_watched', '_tb321fu_take_age', '_tb321fu_take_counts',
           '_tb321fu_front_rule', '_tb321fu_front_counts',
           '_tb321fu_crowd_open', '_tb321fu_crowd_tasks', '_tb321fu_crowd_counts', '_tb321fu_smc',
           '_tb321fu_power_returned', '_tb321fu_power_reset_now', '_tb321fu_wdt_beats', '_native_tb321fu_heat_map',
           '_native_tb321fu_clock_set', '_native_tb321fu_clock_write', '_native_tb321fu_beat_start',
           '_sysctl__kern_tb321fu_beat')
TRANSLATE = ('SMMU AArch64 stage 1 unsupported', 'DMA exceeds SMMU address width', 'unsupported SMMU geometry',
             'no free context bank', 'conflicting UFS stream mapping', 'reserved context bank already used',
             'reserved context bank not bypass', 'no free stream-match group', 'SMMU bypass disable readback',
             'SMMU VA64 bypass readback', 'SMMU stream context readback', 'SMMU stream mapping readback',
             'touch tables', 'touch table build', 'touch context encode', 'touch asid in use', 'SMMU ACTLR readback',
             'SMMU TLB sync', 'SMMU context readback', 'touch table walk', 'wifi tables', 'wifi context encode',
             'wifi table walk')
NATIVE, DATA_LEAST = 'com.apple.kernel', 32768
ROOMS = (('__DATA', '__DATA'), ('__TEXT', '__PRELINK_TEXT'), ('__LASTDATA_CONST', '__DATA_CONST'), ('__KLD', None))
ABSENT = ('_native_ufs_rpmb_scsi', '_native_ufs_store_write_cached', '_memorystatus_kill_on_vnode_exhaustion',
          '_vm_thrashing_jetsam_done')
STRINGS = (b'owner Data: apfs_boot_util shim stage %d, status %d', b'/private/var/ngpu/bootshim\0',
           b'apfs-boot-shim\0', b'NativeUfs: touch stream 0x%02x group %u bank %u, iova %08x, tables %llx, %.32s\n',
           b'NativeUfs: touch bank %u, actlr %08x %08x, fsr %08x %08x, idr7 %08x sacr %08x, tcr2 %08x sctlr %08x, walk '
           b'%u %u %u, smr %u, %.32s\n',
           b'NativeUfs: wifi stream 0x%04x group %u bank %u, iova %08x, tables %llx, %.32s\n',
           b'NativeUfs: wifi bank %u, actlr %08x %08x, fsr %08x %08x, tcr2 %08x sctlr %08x, empty %u, smr %u, %.32s\n',
           *(b'\0' + text.encode() + b'\0' for text in TRANSLATE))
HOLD = (b'tb321fu clock: %llu at the start, kept file error %d, set to %llu\n',
        b'tb321fu rtc: counter %u offset %u, %s\n', b'not taken\0', b'tb321fu clock: kept file error %d\n',
        b'tb321fu beat: not started (%d)\n', b'/private/var/db/tb321fu-time\0', b'tb321fu-hold\0',
        b'tb321fu-heat-test\0', b'tb321fu power: %s asked, PSCI %x\n',
        b'tb321fu power: returned %lld, the watchdog bites within 30 s\n',
        b'tb321fu power: PSCI off %d reset %d, handler %s\n', b'tb321fu %s: cpu %d gpu %d',
        b'tb321fu key: place %u subtype %x, %s\n', b'a hold of 2 s restarts\0',
        b'tb321fu key: pressed for %llu ms\n', b'tb321fu key: held for %llu ms, restart\n',
        b'tb321fu key: no restart after %llu ms, reset\n', b'tb321fu power: the restart by the %s returned %d\n',
        b'tb321fu watchdog: cpu %d gpu %d at %u s, restart\n', b'tb321fu watchdog: no restart after %u s, reset\n',
        b'tb321fu watchdog: no watchdog, PSCI reset\n',
        b'tb321fu watchdog: ping %u at %u s, result %d, beats %u, longest gap %u s\n',
        b'tb321fu watchdog: beats %u, longest gap %u s\n',
        b'an access stays open\0',
        b'tb321fu watchdog: no pings: %s, at %u s after %u pings, last beat %u s ago of %u, cpu %d gpu %d, the '
        b'watchdog bites within %u s\n')
MEMORY = (b'memory outside: memory %llx %llx, window %llx %llx\n', b'memory outside: run %llx %llx, %s\n',
          b'memory outside: page %llx refused, %d\n', b'memory test: %u pages, wrong %u, first %llx, %llu ms\n',
          b'memory outside the span: %u pages adopted, %u refused\n', b'tb321fu-memory-test\0')
KEY_STORE = (b'AppleKeyStore: service started on IOResources, user client %s\n', b'offline-key-events\0',
             b'AppleKeyStore: selector %u returned %#x for %s pid %d\n',
             b'AppleKeyStore: 64 refused calls printed, later new ones are not\n')
PICTURE = (b'tb321fu picture: %u %.31s at %u ms, raw %u packed %u, read %u ms pack %u ms, crc %08x, torn %u, block %u, '
           b'%.32s\n', b'tb321fu picture: %u %.31s not taken, no panel mapping of even size\n',
           b'tb321fu picture: %u %.31s not taken, no memory\n', b'no room in the log window\0')
TOUR = (b'tb321fu-tour\0', b'tb321fu-tour-early\0', b'tour/tour.txt\0', b'tour/kept.txt\0', b'tour/restart.txt\0',
        b'tour/shutdown.txt\0', b'tour/wide.txt\0', b'tour/safari.txt\0', b'tour/load.txt\0',
        b'script 5 needs fb-turn\0',
        b'tb321fu tour: %u steps of %u bytes, the first at %u ms\n',
        b'tb321fu tour: not started (%.32s)\n', b'tb321fu tour: not started (line %u, %.40s)\n',
        b'tb321fu tour: skipped %.24s, cpu %d gpu %d\n', b'tb321fu tour: skipped %.24s, no heat\n',
        b'tb321fu tour: skipped %.24s, display size not set\n',
        b'tb321fu tour: %.24s in the top left corner, display size not set\n',
        b'tb321fu tour: display size set %d at %u ms\n',
        b'tb321fu tour: %u early steps left out\n', b'tb321fu tour: window not known after a cut drag\n',
        b'tb321fu tour: skipped %.24s, late\n', b'tb321fu tour: %.24s at %u ms\n',
        b'tb321fu tour: skipped %.24s, not in the window at %d %d, %d by %d\n',
        b'tb321fu tour: window at %d %d, %d by %d, at %u ms\n',
        b'tb321fu tour: done at %u ms\n', b'tb321fu tour: cut %.24s at %u ms, cpu %d gpu %d\n',
        b'tb321fu mark: %.24s, over %u ms, frames %u rows %llu copier %u convert %u flush %u waited %u ms, '
        b'longest copy %u, swap thread %u windowserver %u ms, gpu %llu ms, rejected %u\n',
        b'tb321fu mark: %.24s, gaps under 17 %u 25 %u 34 %u 50 %u 67 %u 100 %u 200 %u over %u, '
        b'swap cores %u %u %u %u %u %u %u %u, priority %d\n',
        b'tb321fu mark: %.24s, on chosen %u, wake %u us longest %u us, signals over 1 ms %u 10 ms %u longest %u us\n',
        b'tb321fu mark: %.24s, heat cpu %d gpu %d ddr %d, valid %u of %u, most cpu %d gpu %d at %u.%u, reads %u over '
        b'%d %u, lowest running %u %u %u %u MHz\n',
        b'tb321fu mark: %.24s, frames 0 %u 1 %u 2 %u more %u periods of 60 Hz after the last, swap thread %u %u %u %u '
        b'us, submits %u %u %u %u tenths, unread %u, touch reports %u\n', b'tb321fu mark: %.24s, top%s ms\n',
        b'tb321fu mark: %.24s, crowd%s coming %u rest %u\n',
        b'%.24s, waits late %u frames %u off %u slept %u ms, by%s\0',
        b'%.24s, late frames from %u of %u, at+gap/slept/waker/work/core:%s\0',
        b'%.24s, maps new %u used %u freed %u other drops %u\0',
        b'%.24s, copies %u rows %u converted %u, whole %u flush %u hash %u convert %u checks %u map %u us\0',
        b'%.24s, copies begun %u, 17 ms or more apart %u 18 %u 25 %u, late wakes %u mean %u worst %u us\0',
        b'%.24s, cores asked %u came %u elsewhere %u slice %u, swaps on cores 0 and 1 %u\0',
        b'%.24s, panel buffers %u, copies %u before the latch %u, rows a copy %u, waits for the latch %u of %u us, '
        b'for the turn %u of %u us, refreshes to 2 %u 3 %u more %u\0',
        b'%.24s, hottest start %s %u.%u %d end %s %u.%u %d, most cpu %d gpu %d, reads %u over %d %u\0',
        b'tb321fu-scroll-reads\0', b'%.24s, clocks running %u %u %u %u MHz, l3 %u MHz row %u\0',
        b'%.24s, memory clock %u MHz, period %u ps\0', b'%.24s, frames kept %u\0',
        b', %s pages %u runs %u in 16 KiB %u 64 KiB %u absent %u gib %llx\0',
        b'%.24s, core/mhz/flush/read us of the frame, of one run, of a plain buffer:\0',
        b'%.24s, swap thread at work over 22 ms, looked %u times, %u stacks, %u images%s\0',
        b'%.24s, slow %u, at %u ms, %u after a frame:\0', b'%.24s, slow %u, kernel:\0',
        b'%.24s, clocks not read\0', b'%.24s, frames not read, no copy since\0',
        b'%.24s, frames not read, those of %.24s are still asked for\0',
        b'tb321fu mark: %s\n', b'[mark] %s\0', b'tb321fu note: %s\n', b'[note] %s\0',
        b'waits%s, %.16s %d: %u threads, %u idle\0', b'waits%s, %.16s %d: no stackshot, %d\0',
        b'tb321fu waits: round%s of %u processes, %u more not looked at\n')
FIXUP = (b'text-fixup0\0', b'text-fixup: %s+0x%llx (%u bytes) applied\n',
         b'text-fixup: %s+0x%llx skipped, found %02x%02x%02x%02x\n')
TRACE = (b'initproc-trace\0', b'crash-trace\0', b'%s: pid %d pc %#llx lr %#llx fp %#llx sp %#llx\n',
         b'call-trace: pid %d call %u error %d, %#llx %#llx %#llx\n', b'call-trace: pid %d lookup error %d %s\n',
         b'tb321fu corpse: %s[%d] exception %d code %#llx %#llx, %.160s\n',
         b'ended at %llu s: %s %d, status %#x, reason %u code %llu, band %d\0')
DISPLAY = (b'tb321fu display: NativeLegacyDisplay start %u\n', b'offline-legacy-unit-scale\0',
           b'tb321fu display: cpu %u idle %u user %u system %u, idle thread %u ms visits %llu, now %u ms, '
           b'last swap %u ms, copy %u ms longest %u ms\n',
           b'tb321fu display: swap thread pid %d tid %llu, state %d hint %u, user %u system %u ms, conversions %u '
           b'other %u, cpu %d\n',
           b'tb321fu display: half rows converted %llu skipped %llu, frames %llu full %llu, hash %u ms map %u ms, '
           b'last %u to %u\n',
           b'tb321fu display: task %.16s, count %u pid %d, user %u system %u ms\n',
           b'tb321fu display: top %u %.16s pid %d, %u ms since the last report\n',
           b'tb321fu display: threads %.16s pid %d, running %u waiting %u uninterruptible %u stopped %u halted %u, '
           b'main %d hint %u cpu %d\n', b'fb-half-rows\0',
           b'tb321fu display: held copies %llu of %llu, failed %llu dropped %llu noloop %llu cancelled %llu '
           b'timeouts %llu, rate %u\n',
           b'tb321fu display: held waited %u ms longest %u ms, back %u ms longest %u ms, refused %llu '
           b'ungated %llu\n',
           b'tb321fu display: copy parts, flush %u ms release %u ms, convert %u ms checks %u ms, copier '
           b'tid %llu user %u system %u ms, at the slots running %u set %u port %u other %u, at hand overs %u\n',
           b'tb321fu display: wait %.16s pid %d tid %llu, type %u flags %x owner %llu, turnstile %x hops %u to %llu '
           b'pid %d, shot %u us rc %d\n',
           b'tb321fu display: copier start %d, rate %u\n',
           b'tb321fu display: copier hand back with no work loop, copy %llu\n',
           b'tb321fu display: first shot pid %d, %u us %u bytes rc %d, inner %u us outer %u us\n', b'fb-half-rate\0',
           b'tb321fu display: core %u mpidr %x, idle %u user %u system %u, idle thread %u ms visits %llu, timer %u '
           b'ipi %u sigp disabled %u, copier %u swap %u\n',
           b'tb321fu display: armcpu %s\n',
           b'tb321fu display: shots %u, inner %u us outer %u us, longest outer %u us, skipped %u, unsignalled %u, '
           b'owned %u, gate running %u disabled %u\n',
           b'tb321fu display: gaps, under 17 %u 25 %u 34 %u 50 %u 67 %u 100 %u 200 %u over %u\n',
           b'tb321fu display: waits, frames %llu handed %llu started %llu retired %llu next %llu us\n',
           b'[show] frames=%llu late=%llu slow=%llu wait=%llu copy=%llu us swap=%u ms\0',
           b'[start] late=%u frames=%llu copier=%llu,%u kernel=%llu,%u server=%llu,%u other=%llu,%u '
           b'interrupt=%llu,%u ms tick=%llu shown=%llu grid=%llu queued=%llu,%llu,%llu,%llu off=%u after=%u ms '
           b'ticks=%u\0',
           b'tb321fu display: swap cores %u %u %u %u %u %u %u %u, priority %d\n',
           b'tb321fu display: swap core %d, binds %u\n', b'tb321fu-swap-core\0',
           b'tb321fu display: faults, pageins %llu decompressions %llu, %.16s faults %llu pageins %llu\n',
           b'tb321fu heat: cpu %d gpu %d ddr %d, valid %u of %u, hottest %u.%u of core %u\n',
           b'[heat] cpu=%d gpu=%d most=%d of=%s%u at=%u over=%u\0', b'tb321fu-load\0',
           b'[clock] running=%u %u %u %u asked=%u %u %u %u l3=%u\0', b'tb321fu-l3\0', b'tb321fu-small-cores\0',
           b'kernel store bypass %s, set on cores %02x\0', b'tb321fu-kernel-bypass\0',
           b'tb321fu heat: not mapped\n',
           b'tb321fu tables: no memory for the rows of the log, %u bytes\n', b'tb321fu clocks: not mapped\n',
           b'tb321fu clocks: l3 not read\n', b'tb321fu clocks: cores 0 and 1 asked for %u MHz, now for %u\n',
           b'tb321fu clocks: l3 vote %u of %u, now %u, running %u to %u MHz, table %u to %u MHz\n',
           b'tb321fu clocks: domain %u cores %02x, enabled %u control %08x, table %u rows %u boost, %u to %u MHz\n',
           b'tb321fu clocks: domain %u from row %u, %u %u %u %u %u %u %u %u MHz\n',
           b'clocks domain %u, mV\0',
           b'tb321fu clocks: running %u %u %u %u voted %u %u %u %u MHz, busy %u %u %u %u, '
           b'ceiling %u %u %u %u\n',
           b'tb321fu display: core mhz %u %u %u %u %u %u %u %u\n',
           b'tb321fu display: core mhz thread refused, %d\n',
           b'tb321fu display: refused swap %u, reason %u, rects %u %u %u %u and %u %u %u %u, size %u by %u, '
           b'surface %u by %u format %08x planes %u, options %x %x %x\n',
           b'tb321fu display: cores preferred %llx avoided %llx, last %d, rule %u, declined %llu sent %llu took %llu '
           b'pressed %llu\n',
           b'tb321fu display: core signals %llu, over 1 ms %llu 10 ms %llu, longest since the last report %u us\n',
           b'tb321fu display: cores asked %llu came %llu elsewhere %llu slice %llu\n', b'tb321fu-take\0',
           b'tb321fu display: cores front %llu past idle %llu left %llu\n', b'tb321fu-front\0',
           b'tb321fu display: cores not all running, %llx of %d\n',
           b'tb321fu display: cores refused, mask %x rule %x, one set %llx of %llx\n', b'tb321fu-cores\0',
           b'tb321fu display: scheduler %.16s\n', b'tb321fu display: gic typer %08x, %u lines\n',
           b'tb321fu display: ipi spi %u, set %u group %u edge %u enabled %u, route %llx\n',
           b'tb321fu display: copier cpu %d, bound %d\n',
           b'tb321fu display: copier cpu %d not running, cpu_running %d',
           b'tb321fu display: kept maps, new %llu used %llu, dropped freed %llu unused %llu idle %llu short %llu '
           b'oldest %llu backing %llu uncached %llu stopped %llu, most %u freed %u MB\n', b'fb-half-keep\0',
           b'fb-half-grid\0', b'fb-turn\0',
           b'tb321fu-app-protect\0', b'tb321fu app cryptex: %s\n\0',
           b'materialize-library-apple\0', b'materialize-library-apple: err=%d dirs=%u\n\0',
           b'tb321fu-root-space\0', b'tb321fu-volume-group\0',
           b'owner Data: APFS volume group, %s System %s, %s Data %s, linked %d\n\0',
           b'tb321fu display: ipi route %u, words %08x %08x\n',
           b'tb321fu display: copy fences, checked %llu behind %llu unknown %llu, most behind %llu\n',
           b'tb321fu display: copy gpu waits, %llu copies %u ms, longest %u us\n',
           b'tb321fu display: the copy waits %u s for the gpu, state %u fence %u submitted %u retired %u\n',
           b'tb321fu display: copy rows, moved %llu of %llu in %llu copies, skipped moved %llu of %llu\n',
           b'tb321fu display: copy rows, off\n', b'tb321fu display: copy band, off\n', b'fb-half-checks\0',
           b'tb321fu display: panel map, par %llx, attribute %02x\n', b'fb-map\0', b'fb-flip\0', b'fb-flip-one\0',
           b'fb-flip-sign\0', b'fb-flip-compare\0', b'tb321fu-buffers\0', b'darwinboot-memory-outside\0',
           b'tb321fu panel: %u buffers, %u asked, third at %08x: %s, hash %016llx then %016llx\n',
           b'darwinboot-memory-outside-kept\0',
           b'tb321fu panel: signature control of link %u back to %08x, reads %08x\n',
           b'tb321fu panel: buffer %u rehearsed, %s\n', b'no usable signature for three buffers\0',
           b'the signature does not go back\0',
           b'tb321fu panel: third buffer at %08x, %s, owner %llx %llx, hash %016llx then %016llx',
           b'tb321fu panel: fb-flip=%u, %s, pipes %03x flush %05x mask %08x sources %u, reading words %u\n',
           b'tb321fu panel: writes into the shown buffer, %s buffers %llu of %llu looks, one buffer %llu of %llu, '
           b'address %s\n',
           b'tb321fu panel: signature, refreshes %llu missed %llu pairs %llu changes %llu, without a switch %llu '
           b'with %s buffers, %llu with one\n',
           b'tb321fu panel: stale copies %llu of %llu compared, not compared %llu, %llu us each\n',
           b'tb321fu display: copy band, moved copies behind %llu not %llu unknown %llu, last rows %u to %u at %llu '
           b'ms, %.7s\n',
           b'tb321fu display: first half swap, stride %llu allocation %llu, length %llu, %u by %u\n')
USB = (b'tb321fu usb: %s%s at %llu s, %u events, %u setups, %llu bytes sent, %u pending, %llu dropped, '
       b'dsts 0x%08x, event count 0x%x, smmu not read beside storage\n',)
AES = (b'tb321fu aes: IOAESAccelerator registered',)
NET = (b'tb321fu net: Ethernet controller started, hardware address',)


def firmware_pin():
    spec = importlib.util.spec_from_file_location('tb321fu_payload',
                                                  Path(__file__).resolve().with_name('check-tb321fu-payload.py'))
    payload = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(payload)
    return (((payload.GMU_FIRMWARE, 'kFirmware'), (payload.SQE_FIRMWARE, 'kSqe'), (payload.ZAP_FIRMWARE, 'kZap')),
            ((payload.TOUCH_FIRMWARE, 'kTouchFirmware'),),
            ((payload.AMSS_FIRMWARE, 'kAmss'), (payload.M3_FIRMWARE, 'kM3'), (payload.BOARD_FIRMWARE, 'kBoards')))


PINS, TOUCH_PIN, WIFI_PINS = firmware_pin()
GPU_SOURCE = Path(__file__).resolve().parents[1] / 'package/gpu/Gpu.cpp'
TOUCH_SOURCE = Path(__file__).resolve().parents[1] / 'package/touch/Touch.cpp'
WIFI_SOURCE = Path(__file__).resolve().parents[1] / 'package/wifi/bsd/Host.cpp'
TOUCH_STEPS = ('hid family', 'gpu ladder', 'gpi stream', 'window map', 'dfs off', 'reset held', 'se4 irq enabled',
               'gpi irq enabled', 'smmu irq enabled', 'qup1 absent', 'qup1 vote', 'paths', 'se4 clocks off', 'pins set',
               'se4 protocol', 'fifo enabled', 'gpii busy', 'gpi ev alloc', 'gpi ch alloc', 'gpi ch start', 'gpi mode',
               'spi clock', 'identify', 'firmware absent', 'firmware not pinned', 'upload',
               'running', 'armed', 'no swap', 'hid resource', 'hid device', 'no thread')
GPU = (b'tb321fu-gpu\0', b'tb321fu gpu: level %u start\n', b'tb321fu gpu: level %u %s, %s\n',
       b'tb321fu gpu: level %u step %u %s, %s\n',
       b'tb321fu gpu: metal open %u %s, type %x, macf %d, resolver %x, attach %u\n',
       b'tb321fu gpu: metal clients, opens %u closes %u foreign %u busy %u grants %u, log %u\n',
       b'tb321fu gpu: metal gpu, fences %u %u, wake %u %u %u, hangs %u %u, faults %u, fsr %08x far %016llx, '
       b'irq %08x spi %u, gx %08x\n',
       b'tb321fu gpu: metal memory, free %u, refused %u %u %u %u %u, status %08x %08x %08x %08x %08x, '
       b'mib %u %u %u %u %u\n',
       b'tb321fu gpu: metal client %.16s pid %d row %u, entered %u returned %u, submits %u allocs %u imports %u, '
       b'last %u %08x, oldest %u %u ms\n',
       b'tb321fu gpu: metal row %u, live %u peak %u\n', b'tb321fu gpu: metal calls, mailbox %u, unrecorded %u\n',
       b'tb321fu gpu: metal imports, calls %llu refused %llu last %08llx stage %llu, alive %u kib %u peak %u made %u\n',
       b'tb321fu gpu: metal import owner %d, kib %u imports %u peak %u\n',
       b'tb321fu gpu: metal vm, free %u target %u, wired %u, external %u, internal %u, speculative %u, '
       b'compressed %u\n',
       b'tb321fu gpu: metal fault, fence %u, fsr %08x far %08x%08x fsynr %08x, irq %08x cp %08x protect %08x '
       b'hw %08x rbbm %08x, rptr %s wptr %s\n',
       b'tb321fu-gpu-level\0', b'refused (gpu level)\0', b'refused (gpu bandwidth)\0',
       b'level %u bw %08x, vote %08x\0',
       b'tb321fu gpu: metal ring, fence %u, rptr %08x wptr %08x shadow %08x, cycles %llu busy %llu always %llu, '
       b'sel %08x\n', b'tb321fu gpu: metal ring, fence %u, shadow %08x, busy %llu, gx off\n',
       b'tb321fu gpu: metal jobs, timed %u stamped %u, over 8 ms %u 16 ms %u 33 ms %u 100 ms %u, longest %u us, '
       b'slow %u\n', b'tb321fu gpu: metal windowserver, jobs %u ms %llu, others %u ms %llu\n',
       b'tb321fu gpu: metal long jobs, %u %u %u %u %u %u %u %u\n',
       b'tb321fu gpu: metal long job %u, number %u fence %u ibs %u ring %u src %u replays %u, %u us, ib %u bytes, '
       b'pid %d level %u, queued to retire %llu us\n',
       b'tb321fu gpu: metal checks, near %u, last %u ms longest %u ms\n',
       b'tb321fu gpu: metal hung job, fence %u, pid %d %.16s, age %llu ms run %llu ms, ib %u bytes, ibs %u, '
       b'context %u, replays %u\n',
       b'tb321fu gpu: metal live, rbbm %08x %08x %08x %08x, ib1 %08x%08x %08x, ib2 %08x%08x %08x, bv %08x, '
       b'roq %08x %08x, avail %08x %08x\n',
       b'tb321fu gpu: metal stall %u,\0', b'tb321fu gpu: metal stall ring,\0', b'tb321fu gpu: metal stall mem %u,\0',
       b'tb321fu gpu: metal stall br ib2,\0', b'tb321fu gpu: metal stall find,\0',
       b'tb321fu gpu: metal ring words at %08x,\0',
       b'tb321fu gpu: metal rbbm, samples %u pending %u unknown %u, blocks %u cp %u idle %u other %u, bit0 clear %u, '
       b'any %08x last %08x\n', b'tb321fu gpu: metal rbbm, gx off\n',
       *(text.encode() + b'\0' for pin, _ in PINS for text in (pin[0], pin[3])))
TOUCH = (b'tb321fu-touch\0', b'tb321fu touch: not started (%.48s)\n',
         b'tb321fu touch: start, IOHIDFamily load %#x %.8s, metaclass %d, panel %u by %u mm\n',
         b'tb321fu touch: gpu ladder level %u done %u, waited %u ms\n',
         b'tb321fu touch: gpi stream %08x %08x, buffer %llx bytes %u, iova %08x, %.32s\n',
         b'tb321fu touch: faults, rc %08x, gfsr %08x, b6 fsr %08x, a3 fsr %08x\n',
         b'tb321fu touch: clocks, vote %08x, s4 %08x m-ahb %08x s-ahb %08x, dfs %08x\n',
         b'tb321fu touch: dfs words %08x %08x %08x %08x %08x %08x %08x %08x, mn %02x\n',
         b'tb321fu touch: dfs khz %u %u %u %u %u %u %u %u, table %u\n',
         b'tb321fu touch: pins, 48 %08x 49 %08x 50 %08x 51 %08x, 161 %08x %08x, 162 %08x %08x %08x '
         b'%08x\n',
         b'tb321fu touch: irqs, se4 %u gpi %u pdc %u global %u, banks %u %u\n',
         b'tb321fu touch: qup1 vote, bcm %05x unit %u, word %08x, status %08x, %.32s\n',
         b'tb321fu touch: paths linux, sn2 %u %u %u %u, sn0 %u %u %u %u, sh0 %u %u %u %u, mc0 %u %u %u %u\n',
         b'tb321fu touch: paths, sh1 %08x %08x %c, cn0 %08x %08x %c, sn2 %08x %08x %c, sn0 %08x %08x %c, sh0 %08x '
         b'%08x %c, mc0 %08x %08x %c, acv %08x %08x %c, %.32s\n',
         b'tb321fu touch: votes, vote %08x, s4 %08x m-ahb %08x s-ahb %08x, %u us, %.32s\n',
         b'tb321fu touch: pins set, 48 %08x 49 %08x 50 %08x 51 %08x, 162 %08x\n',
         b'tb321fu touch: se4, fw %08x if %08x param %08x, qup %08x, protocol %u mode %.8s gpii %u, depth %u '
         b'width %u, oversampling %u\n',
         b'tb321fu touch: gpi, before %u %u %u type %08x src %08x %08x, allocated %u %u %u, readback %u, started %u '
         b'%u, %u us, %.32s\n',
         b'tb321fu touch: gpi mode, dma %08x events %08x irq %08x trans %08x, %.32s\n',
         b'tb321fu touch: spi, level %u at %u khz, divider %u, %u hz\n',
         b'tb321fu touch: on core %d, %d wanted\n',
         b'tb321fu touch: %u ms between two looks at a transfer, %.8s, at %u ms\n',
         b'tb321fu touch: identify %02x %02x %02x %02x %02x %02x, state %02x, version %02x %02x pid %04x, rc %d %d '
         b'%d\n',
         b'tb321fu touch: branch %.16s, %.32s\n',
         b'tb321fu touch: firmware %.32s, %u bytes mode %o, sha256 %.16s, %.32s\n',
         b'tb321fu touch: upload, halt %d, detect try %u id %02x %02x %02x %02x, segments %u dual %u dma %u, step %u '
         b'rc %d, segment %u, mirror %02x after %u, state %02x after %u, %u ms\n',
         b'tb321fu touch: running, version %02x %02x pid %04x, try %u, rc %d\n',
         b'tb321fu touch: armed, irq cfg %08x status %08x, poll %u ms\n',
         b'tb321fu touch: up at %u ms, %u ms after the start, looks %u us apart at most, the console took %u us for '
         b'one line\n',
         b'tb321fu touch: hid %.32s, uuid %.8s length %u, resource %u attach %u start %u registered %u\n',
         b'tb321fu touch: published %u at %u ms on %.32s\n',
         b'tb321fu touch: below the device, %.32s %.32s %.32s %.32s\n',
         b'tb321fu touch: tap at %u %u, held %u ms, moved %u, fingers %u, skipped %u\n',
         b'tb321fu touch: gpi fault at %.16s, rc %08x, gfsr %08x, b6 fsr %08x far %016llx fsynr0 %08x, a3 fsr %08x '
         b'far %016llx fsynr0 %08x, glob %08x gpii %08x error %08x, type %08x rp %08x read %u\n',
         b'tb321fu touch: frames %u latches %u rises %u good %u, gap %u ms, last %u ms\n',
         b'tb321fu touch: reports %u contacts %u releases %u, faults %u sum %u status %u idle %u, spi errors %u, '
         b'reloads %u failed %u\n',
         b'tb321fu-touch-reset\0', b'tb321fu-touch-frame\0',
         b'tb321fu touch: moves follow the accepted frames, %u ms held at most\n',
         b'%.24s, began without a touch report: %u of %u frames up to 25 ms, %u of %u later\0',
         b'tb321fu touch: reset test, way %u rc %d at %u ms, command rc %d before\n',
         b'tb321fu touch: reset test done, way %u, loads %u, faults %u, command rc %d\n',
         b'tb321fu touch: controller reset %02x, reload %u %.8s, step %u rc %d, %u ms, at %u ms\n',
         b'[touch] frames=%u good=%u faults=%u contacts=%u reloads=%u failed=%u test=%u '
         b'command=%d\0',
         b'tb321fu touch: contact %u %.4s at %u %u, frame %u, %u ms\n',
         *(b'\0' + step.encode() + b'\0' for step in TOUCH_STEPS),
         *(text.encode() + b'\0' for pin, _ in TOUCH_PIN for text in (pin[0], pin[3])))
WIFI = (b'tb321fu-wifi\0', b'tb321fu-wifi-hang\0', b'tb321fu wifi: not started (%.48s)\n',
        b'tb321fu wifi: tb321fu-wifi=%u is not a level of 1 to %u\n', b'tb321fu wifi: next %.16s\n',
        b'tb321fu wifi: level %u, gpu ladder level %u done %u, touch %u, waited %u ms\n', b'tb321fu wifi: pins%s\n',
        b'tb321fu wifi: switches, vote %08x, pcie %08x %08x on %u, phy %08x %08x on %u\n',
        b'tb321fu wifi: votes, %08x %08x, aux %08x ahb %08x axi %08x q2a %08x sf %08x rchng %08x, resets %08x %08x\n',
        b'tb321fu wifi: sources, aux %08x %08x, rchng %08x %08x, pipe %08x, reference %08x\n',
        b'tb321fu wifi: rail %.8s %.8s\n',
        b'tb321fu wifi: rail %.8s %u mV on %u mode %u, at %05x words %08x %08x %08x\n',
        b'tb321fu wifi: rails, %u of %u read, %u at their voltage or more, status %08x %08x, %.40s\n',
        b'wifi rails %.8s, %.40s, mV on mode%s\0', b'tb321fu wifi: level 1 ended, nothing changed\n',
        b'tb321fu wifi: level %u ended\n')
WIFI += (
    b'tb321fu wifi: vote %.8s word %u, %u to %u\n', b'tb321fu wifi: votes, no rail reads low\n',
    b'tb321fu wifi: votes %u of %u sent, status %08x %08x, %.40s\n',
    b'tb321fu wifi: bus %.4s at %05x word %08x status %08x, %.40s\n',
    b'tb321fu wifi: source %.8s %08x %08x, %.8s\n', b'tb321fu wifi: clock %05x reads %08x\n',
    b'tb321fu wifi: parf type %08x control %08x\n', b'tb321fu wifi: parf %03x reads %08x\n',
    b'tb321fu wifi: phy status %08x, %.8s\n',
    b'tb321fu wifi: port %04x:%04x, express at %02x, viewport %08x\n',
    b'tb321fu wifi: no link after %u ms, state %02x, word %08x\n', b'tb321fu wifi: chip reads %08x, link %08x\n',
    b'tb321fu wifi: bar size word %08x, address %08x\n',
    b'link gen %u x%u, chip %04x:%04x rev %02x subsystem %04x:%04x, bar %u MiB, version %08x\0',
    b'tb321fu wifi: %s\n', b'wifi link %.8s, gen %u x%u, version %08x\0',
    b'tb321fu wifi: off again, switches %08x %08x %08x\n', b'tb321fu wifi: stream %08x, %.32s\n',
    b'tb321fu wifi: window %u MiB at %08x, pages %u in %u runs, group %u bank %u\n',
    b'tb321fu wifi: sid table, %u slots wrong, bypass word %08x\n', b'tb321fu wifi: message word %03x reads %08x\n',
    b'tb321fu wifi: line %u attach %08x, reads %08x\n',
    b'tb321fu wifi: sid table ok, msi armed, test interrupts %u after %u, again %u, status %08x\n',
    b'tb321fu wifi: bus rate %u kB/s, word %08x status %08x, %.40s\n',
    b'wifi mission mode %.20s, error %d, %u ms\0',
    b'wifi firmware %08x, chip %u board %02x soc %08x, %.20s, error %d, %u channels, %u ms\0',
    b'tb321fu wifi: smmu %08x, %08x %08x %08x %08x %08x, irqs %u status %08x, window %u KiB peak %u full %u\n',
    b'wifi irqs %u, empty %u, kept %u, control %u, data %u, sleeps %u\0',
    b'tb321fu wifi: no interrupt came, message word %08x\n',
    b'tb321fu wifi: driver off, %.60s, stop %.8s, threads %u\n',
    b'wifi scan %u: %u access points, %u on 2.4 GHz, %u on 5 GHz, strongest %d dBm\0', b'scan time\0',
    b'wifi joined, keys set, %s, %d dBm\0',
    b'wifi %s, %u s, frames in %u out %u dropped %u, %u of them with the link down\0',
    b'wifi not joined, %s, %u times, next look in 60 s\0', b'station up\0',
    b'tb321fu wifi: known networks %u, generation %llu, block %u\n', b'key range\0', b'no known network\0',
    b'tb321fu net: link %.4s\n', b'once, updates read: \0', b'once, assistants read: \0',
    b'tb321fu wifi: joined, link waits for the settings notes\n',
    b'tb321fu wifi: %u min, irqs %u, window %u KiB peak %u full %u\n',
    b'tb321fu wifi: firmware %.32s, %u bytes, %.24s\n',
    *(text.encode() + b'\0' for pin, _ in WIFI_PINS for text in (pin[0], pin[3])),
    b'%s: ring %d: position %u of %u, entry size %u\n', b'%s: mhi ring: position %lld of %llu\n',
    b'%s: rx ce pipe %d: more buffers than posted\n', b'%s: mhi channel %u: more transfers than sent\n')
LEVEL_WORDS, AB_SHARE, MAX_AB_VOTE, GPU_ROWS = {1: 0x097f0101, 8: 0x37550105, 11: 0x3fff0106}, 25, 0xfffe, 11
FILESET = ('com.apple.iokit.IOMobileGraphicsFamily', 'com.apple.iokit.IOSurface',
           'com.apple.iokit.IOCryptoAcceleratorFamily', 'com.apple.iokit.IONetworkingFamily',
           'com.apple.iokit.IOTimeSyncFamily', 'com.apple.iokit.IOHIDFamily', 'com.apple.driver.AppleMultitouchDriver')
CLASSES = ('IOHIDDevice', 'IOHIDEventService', 'IOHIDEventDriver', 'AppleMultitouchDevice')
FILESET_READ = 'com.apple.iokit.IOGraphicsFamily'
WINDOWS = ('OS', 'SystemOS', 'App')
CALLS = (('_load_init_program', '_sheng_boot_watchdog_policy'),
         ('_sheng_boot_watchdog_policy', '_native_tb321fu_clock_set'),
         ('_sheng_boot_watchdog_policy', '_native_tb321fu_beat_start'), ('_beat_main', '_native_tb321fu_clock_write'),
         ('_bsd_init', '_native_key_store_start'),
         (('_debugger_collect_diagnostics', '_handle_debugger_trap'), '_boot_log_panic'),
         (('_do_print_all_panic_info', '_print_all_panic_info', '_SavePanicInfo'), '_boot_log_panic'),
         ('_boot_log_panic', '_native_ufs_log_panic'), ('_key_main', '_tb321fu_power_restart'),
         ('_key_restart', '_reboot_kernel'), ('_key_restart', '_sync_internal'),
         ('_proc_prepareexit', '_native_initproc_trace'), ('_proc_prepareexit', '_native_crash_exit_trace'),
         ('_proc_prepareexit', '_native_failed_calls_print'), ('_unix_syscall', '_native_failed_call'),
         ('_proc_prepareexit', '_native_exit_note'), ('_native_exit_note', '_native_tb321fu_note'),
         ('_namei', '_native_failed_lookup'),
         (('_native_mobile_graphics_load_probe', '_bsd_init'), '_native_legacy_display_probe'),
         ('_bsd_autoconf', '_native_legacy_display_late_probe'),
         ('_native_legacy_display_probe', '_native_software_aes_load'),
         ('_native_legacy_display_probe', '__GLOBAL__sub_I_NativeAES.cpp'),
         ('_native_legacy_display_probe', '_native_ethernet_load'),
         ('_native_legacy_display_probe', '__GLOBAL__sub_I_Ethernet.cpp'),
         ('_native_legacy_display_probe', '__GLOBAL__sub_I_NativeGOPPresenter.cpp'),
         ('_native_legacy_display_late_probe', '_native_software_aes_start'),
         ('_native_legacy_display_late_probe', '_native_ethernet_start'),
         ('_native_legacy_display_late_probe', '_native_tb321fu_gpu_start'),
         ('_native_legacy_display_late_probe', '_native_tb321fu_wifi_start'),
         ('_native_legacy_display_late_probe', '_native_tb321fu_tour_start'),
         ('_native_legacy_display_probe', '_native_touch_load'),
         ('_native_legacy_display_probe', '__GLOBAL__sub_I_Touch.cpp'),
         ('_native_legacy_display_late_probe', '_native_touch_start'))
WINDOW = ('_native_legacy_display_probe', '__ZN11OSMetaClass10preModLoadEPKc', '__ZN11OSMetaClass11postModLoadEPv',
          ('_native_software_aes_load', '_native_ethernet_load', '_native_touch_load'),
          ('__GLOBAL__sub_I_NativeAES.cpp', '__GLOBAL__sub_I_Ethernet.cpp',
           '__GLOBAL__sub_I_NativeGOPPresenter.cpp', '__GLOBAL__sub_I_Touch.cpp'))
BL, BL_MASK = 0x94000000, 0x3ffffff
BRANCH, BRANCH_MASK, NOP = 0x14000000, 0x7c000000, 0xd503201f
COND, COND_MASK, COMPARE, TEST, TEST_MASK = 0x54000000, 0xff000010, 0x34000000, 0x36000000, 0x7e000000
DC_MASK, DC = 0xffffffe0, {0xd50b7e20: 'civac', 0xd50b7a20: 'cvac', 0xd5087620: 'ivac', 0xd50b7b20: 'cvau',
                           0xd50b7c20: 'cvap'}
FLUSH, FLUSH_DEPTH, FLUSH_WORDS = '_flush_dcache64', 3, 256
USER_VA, USER_VA_BITS, BOOT_VA_BITS = '_pmap_user_va_bits', 47, 38
DSB_ISH, FLUSH_ALL, REPEAT_TLBI, REPEAT_FLAG = 0xd5033b9f, 0xd508831f, 0xd50883bf, '_tb321fu_repeat_tlbi'
WORKLOOP, AND_MASK, WORKLOOP_BITS, WORKLOOP_BITS_XNU = '_filt_wlupdate', 0xfffffc00, 0x12166400, 0x12176800
SYSCTL_VA, T0SZ_GLOBAL, T0SZ_USER, T0SZ_BOOT = '_virtual_address_size', '_gT0Sz', 17, 26
MOVZ_W, MOVZ_MASK, RETURNS = 0x52800000, 0xffe00000, (0xd65f03c0, 0xd65f0fff)
LOCKDOWN, LOCKDOWN_BASE = ('_sysctl__security_mac_lockdown_mode_state_public',
                          '_sysctl__security_mac_lockdown_mode_state')
OID_AUTO, CTLFLAG_RD, CTLTYPE, CTLTYPE_INT = -1, 0x80000000, 0xf, 2
POOL, POOL_CODE, POOL_PAGES, PAGE, POOL_USES = '_bootstrap_pagetables', '_start_first_cpu', 20, 4096, 3
POOL_LIMIT, POOL_LIMIT_MASK, POOL_CLEAR, POOL_CLEAR_MASK = 0x91400320, 0xffc003e0, 0xd2800002, 0xffe0001f
POOL_SHIFT = 0xd377d842
BYPASS, REGISTER_MASK = ('_arm_init', '_arm_init_cpu', '_arm_init_idle_cpu'), 0xffffffe0
BYPASS_WRITES = (('SCTLR_EL1', 0xd5181000), ('SSBS', 0xd51b42c0))


def tool(name):
    found = shutil.which(name) or f'/opt/homebrew/opt/llvm/bin/{name}'
    if not Path(found).is_file():
        raise SystemExit(f'{name} not found')
    return found


def symbols(kernel):
    table = {}
    for line in subprocess.run([tool('llvm-nm'), '-m', '--defined-only', str(kernel)], check=True, text=True,
                               stdout=subprocess.PIPE).stdout.splitlines():
        parts = line.split()
        if len(parts) >= 4 and parts[1].startswith('('):
            table.setdefault(parts[-1], []).append((int(parts[0], 16), 'weak' in parts[2:-1]))
    return table


def segments(data, base=0):
    if struct.unpack_from('<I', data, base)[0] != 0xfeedfacf:
        raise SystemExit(f'no 64 bit Mach-O at {base:#x}')
    at = base + 32
    for _ in range(struct.unpack_from('<I', data, base + 16)[0]):
        command, size = struct.unpack_from('<II', data, at)
        if command == 0x19:
            yield struct.unpack_from('<QQQQ', data, at + 24)
        elif command == 0x80000035:
            yield from segments(data, struct.unpack_from('<Q', data, at + 16)[0])
        at += size


def offset(data, address, length):
    for start, size, fileoff, filesize in segments(data):
        if start <= address and address + length <= start + filesize:
            return fileoff + address - start
    raise SystemExit(f'{address:#x}+{length} lies in no file backed segment')


def caller(table, names):
    if isinstance(names, str):
        return names
    return next((name for name in names if len(table.get(name, [])) == 1), names[-1])


def fileset_entries(data):
    found, at = {}, 32
    for _ in range(struct.unpack_from('<I', data, 16)[0]):
        command, size = struct.unpack_from('<II', data, at)
        if command == 0x80000035:
            start = at + struct.unpack_from('<I', data, at + 24)[0]
            name = bytes(data[start:data.index(b'\0', start)]).decode(errors='replace')
            found[name] = (start, struct.unpack_from('<Q', data, at + 16)[0])
        at += size
    return found


def call_sites(data, table, function, callee):
    if len(table.get(function, [])) != 1 or len(table.get(callee, [])) != 1:
        return None
    start, target = table[function][0][0], table[callee][0][0]
    end = min((address for rows in table.values() for address, _ in rows if address > start), default=start)
    at = offset(data, start, end - start)
    sites = []
    for index in range(0, end - start, 4):
        word = struct.unpack_from('<I', data, at + index)[0]
        if word & 0xfc000000 == 0x94000000:
            imm = word & 0x3ffffff
            if start + index + (imm - (imm & 0x2000000) * 2) * 4 == target:
                sites.append(at + index)
    return sites


def movz(data, table, name, limit):
    rows = table.get(name, [])
    if len(rows) != 1:
        return []
    at = offset(data, rows[0][0], limit)
    found = []
    for index in range(0, limit, 4):
        word = struct.unpack_from('<I', data, at + index)[0]
        if word & MOVZ_MASK == MOVZ_W:
            found.append(((word >> 5) & 0xffff, word & 0x1f, at + index))
        if word in RETURNS:
            break
    return found


def next_symbol(table, address):
    return min((other for rows in table.values() for other, _ in rows if other > address), default=address)


def pool_uses(data, table):
    rows = table.get(POOL_CODE, [])
    if len(rows) != 1:
        return []
    length = next_symbol(table, rows[0][0]) - rows[0][0]
    at = offset(data, rows[0][0], length)
    words = struct.unpack_from(f'<{length // 4}I', data, at)
    found = []
    for index, word in enumerate(words):
        if word & POOL_LIMIT_MASK == POOL_LIMIT:
            found.append((word >> 10 & 0xfff, at + 4 * index, 10))
        elif word & POOL_CLEAR_MASK == POOL_CLEAR and words[index + 1:index + 2] == (POOL_SHIFT,):
            found.append((word >> 5 & 0xffff, at + 4 * index, 5))
    return found


def pool_failures(data, table):
    rows = table.get(POOL, [])
    if len(rows) != 1:
        return [f'{POOL}: {len(rows)} definitions, not one']
    room = next_symbol(table, rows[0][0]) - rows[0][0]
    found = [] if room >= POOL_PAGES * PAGE else [f'{POOL} has {room:#x} bytes before the next symbol, below the '
                                                  f'{POOL_PAGES} pages of tb321fu-bootstrap-8g.patch']
    pages = [count for count, _, _ in pool_uses(data, table)]
    if pages != [POOL_PAGES] * POOL_USES:
        found.append(f'{POOL_CODE} clears and limits {POOL} by {pages} pages, not {POOL_USES} times {POOL_PAGES}')
    return found


def tlb_flushes(data):
    full, wait, again = (re.escape(struct.pack('<I', word)) for word in (FLUSH_ALL, DSB_ISH, REPEAT_TLBI))
    repeat = wait + rb'[\x60-\x7e]\x00\x00\x34' + again + wait
    full += b'(?:(?!' + wait + b').{4}){0,3}'
    found = [sum(1 for _ in re.finditer(pattern, data, re.S)) for pattern in (repeat, full + repeat, full + wait)]
    return found[0], found[1], found[2] - found[1]


def repeat_flag(data, table):
    rows = table.get(REPEAT_FLAG, [])
    return struct.unpack_from('<I', data, offset(data, rows[0][0], 4))[0] if len(rows) == 1 else None


def workloop_bits(data, table):
    rows = table.get(WORKLOOP, [])
    if len(rows) != 1:
        return [], []
    start, end = rows[0][0], next_symbol(table, rows[0][0])
    at = offset(data, start, end - start)
    words = [(place, struct.unpack_from('<I', data, place)[0]) for place in range(at, at + end - start, 4)]
    return tuple([place for place, word in words if word & AND_MASK == bits]
                 for bits in (WORKLOOP_BITS, WORKLOOP_BITS_XNU))


def bypass_writes(data, table, name, register):
    rows = table.get(name, [])
    if len(rows) != 1:
        return []
    start, end = rows[0][0], next_symbol(table, rows[0][0])
    at = offset(data, start, end - start)
    return [place for place in range(at, at + end - start, 4)
            if struct.unpack_from('<I', data, place)[0] & REGISTER_MASK == register]


def user_va_bits(data, table):
    return next(((imm, at) for imm, rd, at in movz(data, table, USER_VA, 16) if rd == 0), (None, None))


def sysctl_va_bits(data, table):
    hits = [(imm, at) for imm, _, at in movz(data, table, SYSCTL_VA, 64) if imm in (USER_VA_BITS, BOOT_VA_BITS)]
    return hits[0] if len(hits) == 1 else (None, None)


def t0sz_global(data, table):
    rows = table.get(T0SZ_GLOBAL, [])
    if len(rows) != 1:
        return None, None
    at = offset(data, rows[0][0], 8)
    return struct.unpack_from('<Q', data, at)[0], at


def lockdown_oid(data, table, name=LOCKDOWN):
    rows = table.get(name, [])
    if len(rows) != 1:
        return None, None, None, None
    at = offset(data, rows[0][0] + 16, 16)
    return (*struct.unpack_from('<iIQ', data, at), at)


def policies(directory):
    keys = {(directory / name / 'trusted-key.bin').read_bytes() for name in WINDOWS}
    if len(keys) != 1:
        raise SystemExit(f'{directory}: the windows carry {len(keys)} anchors, not one')
    return keys.pop(), {name: (directory / name / 'manifest.header.bin').read_bytes() for name in WINDOWS}


def window_failures(data, table):
    probe, pre, post, loads, inits = WINDOW
    sites = {name: call_sites(data, table, probe, name) or [] for name in (pre, post, *loads, *inits)}
    if len(sites[pre]) != 1 or len(sites[post]) != 1:
        return [f'{probe} makes {len(sites[pre])} calls to {pre} and {len(sites[post])} to {post}, not one each']
    found = [f'{probe} calls {name} after {pre}' for name in loads if any(at > sites[pre][0] for at in sites[name])]
    found += [f'{probe} calls {name} outside its {pre} and {post}' for name in inits
              if any(not sites[pre][0] < at < sites[post][0] for at in sites[name])]
    return found


def pin_failures(source, pins=PINS, name=GPU_SOURCE.name):
    return [f'{name} does not pin {pin[0]} at mode 0{pin[1]:o} and {pin[2]} bytes, the pin of '
            'check-tb321fu-payload.py' for pin, prefix in pins
            if f'{prefix}Mode = 0{pin[1]:o}, {prefix}Bytes = {pin[2]};' not in source]


def branch_target(pc, word):
    if word & BRANCH_MASK == BRANCH:
        imm = word & BL_MASK
        return pc + (imm - (imm & 0x2000000) * 2) * 4
    if word & COND_MASK == COND or word & TEST_MASK == COMPARE:
        imm = (word >> 5) & 0x7ffff
        return pc + (imm - (imm & 0x40000) * 2) * 4
    if word & TEST_MASK == TEST:
        imm = (word >> 5) & 0x3fff
        return pc + (imm - (imm & 0x2000) * 2) * 4
    return None


def dc_loop(read, start, end):
    seen, pending = set(), [(start, FLUSH_DEPTH)]
    while pending:
        at, left = pending.pop(0)
        if at in seen:
            continue
        seen.add(at)
        stop, calls, dcs, backs = end(at), [], [], []
        for pc in range(at, stop, 4):
            word = read(pc)
            if word is None:
                break
            if word & DC_MASK in DC:
                dcs.append((pc, DC[word & DC_MASK]))
            target = branch_target(pc, word)
            if target is None:
                continue
            call = word & BRANCH_MASK == BRANCH and word >> 31
            if at <= target <= pc and not call:
                backs.append((target, pc))
            if word & BRANCH_MASK == BRANCH and (call or not at <= target < stop):
                calls.append(target)
        for pc, operation in dcs:
            if any(target <= pc < back for target, back in backs):
                return operation, pc
        if left:
            pending += [(target, left - 1) for target in calls]
    return 'none', None


def flush_operation(data, table):
    rows = table.get(FLUSH, [])
    if len(rows) != 1:
        return 'none', None
    starts = sorted(address for entries in table.values() for address, _ in entries)

    def read(address):
        try:
            return struct.unpack_from('<I', data, offset(data, address, 4))[0]
        except SystemExit:
            return None

    def end(address):
        later = next((start for start in starts if start > address), address + 4 * FLUSH_WORDS)
        return min(later, address + 4 * FLUSH_WORDS)

    return dc_loop(read, rows[0][0], end)


def fixture_operation(words, starts):
    last = max(words) + 4
    return dc_loop(lambda address: words.get(address), starts[0],
                   lambda address: next((start for start in starts if start > address), last))[0]


def symbol_table(data, base):
    if base + 32 > len(data) or struct.unpack_from('<I', data, base)[0] != 0xfeedfacf:
        return None
    at = base + 32
    for _ in range(struct.unpack_from('<I', data, base + 16)[0]):
        command, size = struct.unpack_from('<II', data, at)
        if command == 2:
            symoff, count, stroff, strsize = struct.unpack_from('<4I', data, at + 8)
            good = count and symoff + 16 * count <= len(data) and stroff + strsize <= len(data)
            return (symoff, count, stroff, strsize) if good else None
        at += size
    return None


def class_entries(data):
    wanted = {f'__ZN{len(name)}{name}10gMetaClassE'.encode(): name for name in CLASSES}
    longest = max(len(name) for name in wanted) + 1
    found, bare = dict.fromkeys(CLASSES), []
    for entry, (_, base) in fileset_entries(data).items():
        symtab = symbol_table(data, base)
        if not symtab:
            bare.append(entry)
            continue
        symoff, count, stroff, strsize = symtab
        for index in range(count):
            strx, kind = struct.unpack_from('<IB', data, symoff + 16 * index)
            if strx >= strsize or (kind & 0x0e) != 0x0e:
                continue
            name = bytes(data[stroff + strx:stroff + strx + longest]).split(b'\0', 1)[0]
            if name in wanted and not found[wanted[name]]:
                found[wanted[name]] = (entry, stroff + strx)
    return found, bare


def class_fixture(kind):
    name, symbol = b'com.apple.iokit.IOHIDFamily\0', b'\0__ZN11IOHIDDevice10gMetaClassE\0'
    command = struct.pack('<IIQQII', 0x80000035, 64, 0, 0x100, 32, 0) + name.ljust(32, b'\0')
    head = struct.pack('<IiiIIIII', 0xfeedfacf, 0x0100000c, 0, 12, 1, len(command), 0, 0) + command
    entry = (struct.pack('<IiiIIIII', 0xfeedfacf, 0x0100000c, 0, 11, 1, 24, 0, 0) +
             struct.pack('<6I', 2, 24, 0x200, 1, 0x210, len(symbol)))
    table = struct.pack('<IBBHQ', 1, kind, 1 if (kind & 0x0e) == 0x0e else 0, 0, 0)
    return bytearray(head.ljust(0x100, b'\0') + entry.ljust(0x100, b'\0') + table + symbol)


def class_failures(data, classes):
    name, hit = b'__ZN11IOHIDDevice10gMetaClassE', classes.get('IOHIDDevice')
    if not hit or bytes(data[hit[1]:hit[1] + len(name) + 1]) != name + b'\0':
        return ['the kernel collection holds no IOHIDDevice class']
    return []


def level_words(source):
    opp = re.search(r'kGpuOpp\[kGpuLevels\]\[3\] = \{(.*?)\};', source, re.S)
    peaks = re.search(r'kBandwidths\[kBwLevels\] = \{([^}]*)\};', source)
    if not opp or not peaks:
        return [f'{GPU_SOURCE.name} holds no three column kGpuOpp or no kBandwidths'], [], {}
    rows = [[int(value) for value in row.split(',')] for row in re.findall(r'\{([^{}]*)\}', opp[1])]
    bandwidths = [int(value) for value in peaks[1].split(',')]
    found = [] if len(rows) == GPU_ROWS + 1 else [f'{GPU_SOURCE.name} holds {len(rows)} kGpuOpp rows, not '
                                                  f'{GPU_ROWS + 1}']
    words = {}
    for row, (_, _, peak) in enumerate(rows[1:], 1):
        if peak not in bandwidths[1:]:
            found.append(f'{GPU_SOURCE.name} row {row} has the peak {peak}, which kBandwidths lacks')
            continue
        vote = min(max(peak * AB_SHARE // 100 * MAX_AB_VOTE // bandwidths[-1], 1), MAX_AB_VOTE)
        words[row] = vote << 16 | 1 << 8 | bandwidths.index(peak, 1)
    found += [f'{GPU_SOURCE.name} gives row {row} the bandwidth word {words.get(row, 0):08x}, not {word:08x}'
              for row, word in LEVEL_WORDS.items() if words.get(row) != word]
    return found, rows, words


def named_segments(data, base):
    at = base + 32
    for _ in range(struct.unpack_from('<I', data, base + 16)[0]):
        command, size = struct.unpack_from('<II', data, at)
        if command == 0x19:
            name = bytes(data[at + 8:at + 24]).rstrip(b'\0').decode()
            sections = [at + 72 + 80 * index for index in range(struct.unpack_from('<I', data, at + 64)[0])]
            yield (name, *struct.unpack_from('<QQ', data, at + 24), sections)
        at += size


def native_rooms(data):
    entries = fileset_entries(data)
    roots = {name: (start, start + size) for name, start, size, _ in named_segments(data, 0)}
    kept = sorted(start for name, (_, base) in entries.items() if name != NATIVE
                  for segment, start, size, _ in named_segments(data, base) if size and segment != '__LINKEDIT')
    native = {name: (start, start + size, sections)
              for name, start, size, sections in named_segments(data, entries[NATIVE][1])}
    rooms = {}
    for name, root in ROOMS:
        start, end, sections = native[name]
        spans = [(sum(struct.unpack_from('<QQ', data, at + 32)), at) for at in sections
                 if struct.unpack_from('<Q', data, at + 40)[0]]
        last, section = max(spans) if spans else (end, None)
        limit = min([at for at in kept if at >= start] + [roots[root][1]]) if root else roots['__DATA'][0]
        rooms[name] = limit - last, section
    return rooms


def room_failures(data):
    free = native_rooms(data)['__DATA'][0]
    return [] if free >= DATA_LEAST else [
        f'the native __DATA has {free} bytes left before the first kext\'s, fewer than {DATA_LEAST}: allocate large '
        'tables at start']


def failures(data, table, key, headers):
    found = [f'{name} is not defined in the kernel' for name in DEFINED if name not in table]
    found += [f'{name} is in the kernel' for name in ABSENT if name in table]
    found += [f'{name} is in the kernel' for name in sorted(table) if name.startswith('_boot_reset_')]
    found += [f'the string {text!r} is not in the kernel'
              for text in (STRINGS + KEY_STORE + TRACE + FIXUP + DISPLAY + PICTURE + TOUR + HOLD + MEMORY + USB + AES +
                           NET + GPU + TOUCH + WIFI)
              if text not in data]
    entries = fileset_entries(data)
    found += [f'the kernel collection holds no {name}' for name in FILESET if name not in entries]
    builtin = table.get('_PE_builtin_boot_args', [])
    if len(builtin) != 1 or not builtin[0][1]:
        found.append(f'_PE_builtin_boot_args: {len(builtin)} definitions, not the one weak default of the profile')
    elif data[offset(data, builtin[0][0], 1)]:
        found.append('_PE_builtin_boot_args is not empty: the kernel carries built in arguments')
    anchor = table.get('_verified_root_key', [])
    if len(anchor) == 1:
        at = offset(data, anchor[0][0], len(key))
        linked = bytes(data[at:at + len(key)])
        if linked != key:
            found.append('the kernel links another _verified_root_key than trusted-key.bin')
        found += [f'{name}: manifest.header.bin signs anchor {header[120:152].hex()[:16]}, the kernel links '
                  f'{hashlib.sha256(linked).hexdigest()[:16]}' for name, header in headers.items()
                  if header[120:152] != hashlib.sha256(linked).digest()]
    elif '_verified_root_key' in table:
        found.append(f'_verified_root_key: {len(anchor)} definitions')
    for names, callee in CALLS:
        function = caller(table, names)
        sites = call_sites(data, table, function, callee)
        if sites is None:
            found.append(f'{function} and {callee} are not one definition each')
        elif not sites:
            found.append(f'{function} makes no call to {callee}')
    found += window_failures(data, table)
    found += pool_failures(data, table) + room_failures(data)
    repeated, whole, single = tlb_flushes(data)
    if not repeated or not whole or single:
        found.append(f'{repeated} TLB flushes end with the second TLBI of tb321fu-repeat-tlbi.patch, {whole} full ones '
                     f'with it and {single} without it')
    if repeat_flag(data, table) != 1:
        found.append(f'{REPEAT_FLAG} holds {repeat_flag(data, table)}, not 1, so the flushes leave the second TLBI out')
    cleared, unpatched = workloop_bits(data, table)
    if not cleared or unpatched:
        found.append(f'{WORKLOOP} clears the update bits with bit 9 in {len(cleared)} places and without it in '
                     f'{len(unpatched)}, not only with it as kqueue-wl-discover-only.patch does')
    found += [f'{name} writes {register} in {len(places)} places, not one, so tb321fu-kernel-bypass=1 leaves a core out'
              for name in BYPASS for register, word in BYPASS_WRITES
              if len(places := bypass_writes(data, table, name, word)) != 1]
    bits, _ = user_va_bits(data, table)
    if bits != USER_VA_BITS:
        found.append(f'{USER_VA} returns {bits}, not the {USER_VA_BITS} bit user range of sheng-user-va-47bit.patch')
    bits, _ = sysctl_va_bits(data, table)
    if bits != USER_VA_BITS:
        found.append(f'{SYSCTL_VA} reports {bits}, not the {USER_VA_BITS} bit user range of '
                     'tb321fu-user-va-width.patch')
    value, _ = t0sz_global(data, table)
    if value != T0SZ_USER:
        found.append(f'{T0SZ_GLOBAL} holds {value}, not the T0SZ {T0SZ_USER} of tb321fu-user-va-width.patch')
    (number, kind, arg1, _), base = lockdown_oid(data, table), lockdown_oid(data, table, LOCKDOWN_BASE)
    for name, oid in ((LOCKDOWN, number), (LOCKDOWN_BASE, base[0])):
        if oid is None:
            found.append(f'{name}: {len(table.get(name, []))} definitions, not one')
    if number is not None and (number != OID_AUTO or not kind & CTLFLAG_RD or kind & CTLTYPE != CTLTYPE_INT):
        found.append(f'{LOCKDOWN} is OID {number} kind {kind:#x}, not an OID_AUTO read only int')
    if number is not None and base[0] is not None and arg1 != base[2]:
        found.append(f'{LOCKDOWN} has arg1 {arg1:#x}, not the {base[2]:#x} of {LOCKDOWN_BASE}')
    return found


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-kernel.py')
    parser.add_argument('kernel', type=Path)
    parser.add_argument('--policies', type=Path, required=True)
    args = parser.parse_args()
    data = bytearray(args.kernel.read_bytes())
    table = symbols(args.kernel)
    key, headers = policies(args.policies)
    source, touch, wifi = (path.read_text() for path in (GPU_SOURCE, TOUCH_SOURCE, WIFI_SOURCE))
    levels, rows, bandwidth_words = level_words(source)
    classes, bare = class_entries(data)
    found = (failures(data, table, key, headers) + pin_failures(source) + levels +
             pin_failures(touch, TOUCH_PIN, TOUCH_SOURCE.name) + pin_failures(wifi, WIFI_PINS, WIFI_SOURCE.name) +
             class_failures(data, classes))
    if found:
        raise SystemExit(f'{args.kernel}:\n' + '\n'.join(found))
    for pin, prefix in PINS:
        if not pin_failures(source.replace(f'{prefix}Bytes = {pin[2]};', f'{prefix}Bytes = {pin[2] + 1};')):
            raise SystemExit(f'the check takes a {GPU_SOURCE.name} with another size of {pin[0]} than the pin')
    for pins, text, path in ((TOUCH_PIN, touch, TOUCH_SOURCE), (WIFI_PINS, wifi, WIFI_SOURCE)):
        for pin, prefix in pins:
            changed = text.replace(f'{prefix}Bytes = {pin[2]};', f'{prefix}Bytes = {pin[2] + 1};')
            if not pin_failures(changed, pins, path.name):
                raise SystemExit(f'the check takes a {path.name} with another size of {pin[0]} than the pin')
    rooms = native_rooms(data)
    free, section = rooms['__DATA']
    size = struct.unpack_from('<Q', data, section + 40)[0]
    struct.pack_into('<Q', data, section + 40, size + free - DATA_LEAST + 1)
    red = room_failures(data)
    struct.pack_into('<Q', data, section + 40, size)
    if not red:
        raise SystemExit(f'the check takes a kernel with {DATA_LEAST - 1} bytes left behind the native __DATA')
    once = data.replace(struct.pack('<I', REPEAT_TLBI), struct.pack('<I', DSB_ISH))
    if not any('second TLBI' in line for line in failures(once, table, key, headers)):
        raise SystemExit('the check takes a kernel whose TLB flushes have one TLBI')
    del once
    at = offset(data, table[REPEAT_FLAG][0][0], 4)
    data[at] = 0
    red = failures(data, table, key, headers)
    data[at] = 1
    if not any(REPEAT_FLAG in line for line in red):
        raise SystemExit(f'the check takes a kernel whose {REPEAT_FLAG} is 0')
    at = workloop_bits(data, table)[0][0]
    word = struct.unpack_from('<I', data, at)[0]
    struct.pack_into('<I', data, at, word & ~AND_MASK | WORKLOOP_BITS_XNU)
    red = failures(data, table, key, headers)
    struct.pack_into('<I', data, at, word)
    if not any(line.startswith(WORKLOOP) for line in red):
        raise SystemExit(f'the check takes a kernel whose {WORKLOOP} does not know bit 9')
    for name in BYPASS:
        for register, write in BYPASS_WRITES:
            at = bypass_writes(data, table, name, write)[0]
            word = struct.unpack_from('<I', data, at)[0]
            struct.pack_into('<I', data, at, NOP)
            red = failures(data, table, key, headers)
            struct.pack_into('<I', data, at, word)
            if not any(line.startswith(f'{name} writes {register} in 0') for line in red):
                raise SystemExit(f'the check takes a kernel whose {name} does not write {register}')
    at = classes['IOHIDDevice'][1]
    data[at] ^= 0x20
    red = class_failures(data, classes)
    data[at] ^= 0x20
    if not red:
        raise SystemExit('the check takes a kernel collection whose IOHIDDevice metaclass symbol has a changed byte')
    defined, undefined = class_fixture(0x0f), class_fixture(0x01)
    if (class_failures(defined, class_entries(defined)[0]) or
            not class_failures(undefined, class_entries(undefined)[0])):
        raise SystemExit('the class read misses a defined IOHIDDevice metaclass or takes an undefined import of it')
    behind = {0x1000: BL | 4, 0x1004: RETURNS[0], 0x1010: 0xd50b7e20, 0x1014: 0x91010000, 0x1018: 0xf1000421,
              0x101c: 0x54ffffa5, 0x1020: RETURNS[0]}
    lone = {0x1000: 0xd50b7a20, 0x1004: 0xd50b7e20, 0x1008: 0x91010000, 0x100c: 0xf1000421, 0x1010: 0x54ffffa1,
            0x1014: RETURNS[0]}
    if (fixture_operation(behind, (0x1000, 0x1010)) != 'civac' or
            fixture_operation({**behind, 0x1000: BRANCH | 4}, (0x1000, 0x1010)) != 'civac' or
            fixture_operation(lone, (0x1000,)) != 'civac' or
            fixture_operation({0x1000: 0xd50b7a20, 0x1004: RETURNS[0]}, (0x1000,)) != 'none' or
            fixture_operation({0x1000: NOP, 0x1004: RETURNS[0]}, (0x1000,)) != 'none'):
        raise SystemExit('the flush_dcache64 read misses a dc civac loop a call or a tail branch down, takes a dc '
                         'outside a loop, or names one where none is')
    flush, flush_at = flush_operation(data, table)
    for row, (frequency, level, peak) in enumerate(rows[1:], 1):
        changed = source.replace(f'{{{frequency}, {level}, {peak}}}', f'{{{frequency}, {level}, {peak + 1}}}')
        if changed == source or not level_words(changed)[0]:
            raise SystemExit(f'the check takes a {GPU_SOURCE.name} whose row {row} has another peak')
    for name, flip in (('_verified_root_key', 1), ('_PE_builtin_boot_args', 0x20)):
        at = offset(data, table[name][0][0], 1)
        data[at] ^= flip
        red = failures(data, table, key, headers)
        data[at] ^= flip
        if not red:
            raise SystemExit(f'the check takes a kernel with a changed {name}')
    for name, (_, at), prefix in ((USER_VA, user_va_bits(data, table), f'{USER_VA} returns {BOOT_VA_BITS}'),
                                  (SYSCTL_VA, sysctl_va_bits(data, table), f'{SYSCTL_VA} reports {BOOT_VA_BITS}')):
        word = struct.unpack_from('<I', data, at)[0]
        struct.pack_into('<I', data, at, word & ~(0xffff << 5) | BOOT_VA_BITS << 5)
        red = failures(data, table, key, headers)
        struct.pack_into('<I', data, at, word)
        if not any(line.startswith(prefix) for line in red):
            raise SystemExit(f'the check takes a kernel whose {name} gives {BOOT_VA_BITS}')
    _, at = t0sz_global(data, table)
    struct.pack_into('<Q', data, at, T0SZ_BOOT)
    red = failures(data, table, key, headers)
    struct.pack_into('<Q', data, at, T0SZ_USER)
    if not any(line.startswith(f'{T0SZ_GLOBAL} holds {T0SZ_BOOT}') for line in red):
        raise SystemExit(f'the check takes a kernel whose {T0SZ_GLOBAL} holds {T0SZ_BOOT}')
    for count, at, shift in pool_uses(data, table):
        word = struct.unpack_from('<I', data, at)[0]
        struct.pack_into('<I', data, at, word - (4 << shift))
        red = pool_failures(data, table)
        struct.pack_into('<I', data, at, word)
        if not any(line.startswith(f'{POOL_CODE} clears and limits') for line in red):
            raise SystemExit(f'the check takes a kernel whose {POOL_CODE} takes {count - 4} pages of {POOL}')
    shorter = {**table, '_shorter': [(table[POOL][0][0] + 16 * PAGE, False)]}
    if not any(line.startswith(f'{POOL} has') for line in pool_failures(data, shorter)):
        raise SystemExit(f'the check takes a kernel whose {POOL} has 16 pages')
    *_, at = lockdown_oid(data, table)
    for byte, flip, prefix, what in ((7, 0x80, f'{LOCKDOWN} is OID', 'is not read only'),
                                     (8, 0x01, f'{LOCKDOWN} has arg1', 'points elsewhere')):
        data[at + byte] ^= flip
        red = failures(data, table, key, headers)
        data[at + byte] ^= flip
        if not any(line.startswith(prefix) for line in red):
            raise SystemExit(f'the check takes a kernel whose {LOCKDOWN} {what}')
    for name in FILESET:
        at = fileset_entries(data)[name][0]
        data[at] ^= 0x20
        red = failures(data, table, key, headers)
        data[at] ^= 0x20
        if f'the kernel collection holds no {name}' not in red:
            raise SystemExit(f'the check takes a kernel collection without {name}')
    for text in (STRINGS + KEY_STORE + TRACE + FIXUP + DISPLAY + PICTURE + TOUR + HOLD + MEMORY + USB + AES + NET +
                 GPU + TOUCH + WIFI):
        places, at = [], data.find(text)
        while at >= 0:
            places.append(at)
            at = data.find(text, at + 1)
        for at in places:
            data[at] ^= 0x20
        red = failures(data, table, key, headers)
        for at in places:
            data[at] ^= 0x20
        if f'the string {text!r} is not in the kernel' not in red:
            raise SystemExit(f'the check takes a kernel without the string {text!r}')
    for names, callee in CALLS:
        function = caller(table, names)
        sites = call_sites(data, table, function, callee)
        for at in sites:
            struct.pack_into('<I', data, at, struct.unpack_from('<I', data, at)[0] + 1)
        red = failures(data, table, key, headers)
        for at in sites:
            struct.pack_into('<I', data, at, struct.unpack_from('<I', data, at)[0] - 1)
        if f'{function} makes no call to {callee}' not in red:
            raise SystemExit(f'the check takes a kernel whose {function} calls past {callee}')
    probe, pre, _, loads, _ = WINDOW
    start = table[probe][0][0]
    base = offset(data, start, 4)
    first, second = call_sites(data, table, probe, loads[0])[0], call_sites(data, table, probe, pre)[0]
    words = [struct.unpack_from('<I', data, at)[0] for at in (first, second)]
    for at, target in ((first, table[pre][0][0]), (second, table[loads[0]][0][0])):
        struct.pack_into('<I', data, at, BL | (((target - (start + at - base)) >> 2) & BL_MASK))
    red = failures(data, table, key, headers)
    for at, word in zip((first, second), words):
        struct.pack_into('<I', data, at, word)
    if f'{probe} calls {loads[0]} after {pre}' not in red:
        raise SystemExit(f'the check takes a kernel whose {probe} calls {loads[0]} inside its registration window')
    print('native segments, bytes left: ' + ', '.join(f'{name} {free}' for name, (free, _) in rooms.items()) +
          f'; __DATA under {DATA_LEAST} refused')
    print('symbols: ' + ', '.join(DEFINED) + ' defined; ' + ', '.join(ABSENT) + ' and _boot_reset_* absent')
    print('_PE_builtin_boot_args: the one weak default, an empty string, so the kernel carries no built in arguments; '
          'a changed first byte refused')
    print(f'anchor: the kernel links trusted-key.bin, sha256 {hashlib.sha256(key).hexdigest()[:16]}, which all '
          f'{len(headers)} headers sign; a changed byte refused')
    for names, callee in CALLS:
        print(f'{caller(table, names)}: calls {callee}; a call moved by one instruction refused')
    probe, pre, post, loads, inits = WINDOW
    print(f'{probe}: calls ' + ', '.join(loads) + f' before {pre} and ' + ', '.join(inits) + f' between it and {post}; '
          f'a load moved past {pre} refused')
    repeated, whole, _ = tlb_flushes(data)
    print(f'TLB flushes: {repeated} end with a second TLBI and DSB, {whole} full ones among them, while {REPEAT_FLAG} '
          'is not 0, and the kernel holds 1 there; a kernel without them, or with 0 there, refused')
    print(f'{WORKLOOP}: clears the update bits 4 to 9; bits 4 to 8 alone refused')
    print('kernel store bypass: ' + ', '.join(BYPASS) + ' write ' + ' and '.join(name for name, _ in BYPASS_WRITES) +
          ' once each; one of them without a write refused')
    print(f'{USER_VA}: returns {USER_VA_BITS}, the user TTBR0 range; a return of {BOOT_VA_BITS} refused')
    print(f'{SYSCTL_VA}: machdep.virtual_address_size reports {USER_VA_BITS}; {BOOT_VA_BITS} refused')
    print(f'{T0SZ_GLOBAL}: {T0SZ_USER}; {T0SZ_BOOT} refused')
    print(f'{POOL}: {POOL_PAGES} pages before the next symbol, and {POOL_CODE} clears {POOL_PAGES} and stops at '
          f'{POOL_PAGES} in both maps; 16 pages in any of the three, or before the next symbol, refused')
    number, kind, arg1, _ = lockdown_oid(data, table)
    print(f'{LOCKDOWN}: OID {number} kind {kind:#x}, a read only int, arg1 {arg1:#x} as {LOCKDOWN_BASE}; the kind '
          'without CTLFLAG_RD and a changed arg1 refused')
    print('apfs_boot_util shim: ' + ', '.join(repr(text) for text in STRINGS) +
          ' in the kernel; each with a changed byte refused')
    print('AppleKeyStore: ' + ', '.join(repr(text) for text in KEY_STORE) +
          ' in the kernel; each with a changed byte refused')
    print('initproc, crash and call traces: ' + ', '.join(repr(text) for text in TRACE) +
          ' in the kernel; each with a changed byte refused')
    print('text fixup: ' + ', '.join(repr(text) for text in FIXUP) + ' in the kernel; each with a changed byte refused')
    print('pictures and tour: ' + ', '.join(repr(text) for text in PICTURE + TOUR) +
          ' in the kernel; each with a changed byte refused')
    print('hold: ' + ', '.join(repr(text) for text in HOLD) + ' in the kernel; each with a changed byte refused')
    print('memory: ' + ', '.join(repr(text) for text in MEMORY) + ' in the kernel; each with a changed byte refused')
    print('display: ' + ', '.join(repr(text) for text in DISPLAY) + ' in the kernel; each with a changed byte refused')
    print('usb console: ' + ', '.join(repr(text) for text in USB) + ' in the kernel; each with a changed byte refused')
    print('software AES: ' + ', '.join(repr(text) for text in AES) + ' in the kernel; each with a changed byte refused')
    print('en0: ' + ', '.join(repr(text) for text in NET) + ' in the kernel; each with a changed byte refused')
    print('gpu: ' + ', '.join(repr(text) for text in GPU) + ' in the kernel; each with a changed byte refused')
    print('touch: ' + ', '.join(repr(text) for text in TOUCH) + ' in the kernel; each with a changed byte refused')
    print('wifi: ' + ', '.join(repr(text) for text in WIFI) + ' in the kernel; each with a changed byte refused')
    for pin, _ in PINS:
        print(f'gpu pin: {pin[0]} mode 0{pin[1]:o}, {pin[2]} bytes, sha256 {pin[3][:16]} in check-tb321fu-payload.py, '
              f'{GPU_SOURCE.name} and the kernel; another size in {GPU_SOURCE.name} refused')
    for part, pins, path in (('touch', TOUCH_PIN, TOUCH_SOURCE), ('wifi', WIFI_PINS, WIFI_SOURCE)):
        for pin, _ in pins:
            print(f'{part} pin: {pin[0]} mode 0{pin[1]:o}, {pin[2]} bytes, sha256 {pin[3][:16]} in '
                  f'check-tb321fu-payload.py, {path.name} and the kernel; another size in {path.name} refused')
    print(f'gpu levels: {GPU_SOURCE.name} rows 1 to {GPU_ROWS} give the bandwidth words ' +
          ' '.join(f'{bandwidth_words[row]:08x}' for row in sorted(bandwidth_words)) + '; rows ' +
          ', '.join(str(row) for row in LEVEL_WORDS) + ' as pinned; each row with another peak refused')
    entries = fileset_entries(data)
    print(f'kernel collection: {len(entries)} fileset entries, ' + ', '.join(FILESET) + ' among them, each with a '
          f'changed byte refused; {FILESET_READ} {"present" if FILESET_READ in entries else "absent"}')
    print('kernel collection classes: ' + ', '.join(f'{name} {classes[name][0] if classes[name] else "absent"}'
                                                     for name in CLASSES) +
          f'; no symbols {", ".join(bare) if bare else "none"}; a collection without IOHIDDevice and one with only '
          'an undefined import of it refused')
    print(f'flush_dcache64: {flush}' + (f' at {flush_at:#x}' if flush_at is not None else '') +
          ', the first dc under a backward branch through its calls and tail branches; fixtures: a civac loop a call '
          'or a tail branch down civac, a lone cvac before a civac loop civac, a dc in no loop none, no dc none')
    print('PASS')


if __name__ == '__main__':
    main()
