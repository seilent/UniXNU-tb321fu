#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later AND BSD-2-Clause-Patent
import argparse
import hashlib
import ipaddress
import json
import plistlib
import re
import struct
import sys
import tempfile
import tomllib
import zlib
from pathlib import Path
from xml.parsers.expat import ExpatError

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tb321fu_maps import adt_child, adt_node, payload_efi

PREPARED_PROBE, BARLESS = ['--no-reset'], ['--no-bars']
TOUR_STAGES = ('7u-first', '7u', '7v', '7w-first', '7w', '7w-8bit', '7x')
KEPT_STAGES = ('7y-first', '7y-heat', '7y-restart', '7y-off', '7y-load')
HOLD_STAGES = (*KEPT_STAGES, 'routine')
TURN_STAGES = ('7y-restart', 'routine')
DESK_STAGES = (*TOUR_STAGES, *HOLD_STAGES)
TEXT_FIXUP = 'dyld_shared_cache_arm64e.03,5de1134,08060037,1f2003d5'
WINDOW, WIDE_WINDOW, WIDE_STAGES = 0x180000000, 0x200000000, (*TOUR_STAGES[2:], *HOLD_STAGES)
OUTSIDE_RANGES, ARGUMENT_BYTES = 16, 1000
PREPARED_STAGES = ('3', '4', '4-smp', '4b', '5a-hc', '5a-smmu', '5a', '5c', '6a', '6b', '6c-first', '6c', '7c-first',
                   '7c', '7f-first', '7f', '7g-first', '7g', '7i-first', '7i', '7j-first', '7j', '7k-first', '7k',
                   '7l-first', '7l', '7m-first', '7m', '7n-first', '7n', '7o-first', '7o', '7p-first', '7p',
                   '7q-first', '7q', '7r-first', '7r', '7t-first', '7t', *DESK_STAGES)
STAGES = ('2', '3', '4', '4-smp', '4b', '5a-hc', '5a-smmu', '5a', '5c', '6a', '6b', '6c-first', '6c', '7c-first', '7c',
          '7f-first', '7f', '7g-first', '7g', '7i-first', '7i', '7j-first', '7j', '7k-first', '7k', '7l-first', '7l',
          '7m-first', '7m', '7n-first', '7n', '7o-first', '7o', '7p-first', '7p', '7q-first', '7q', '7r-first', '7r',
          '7t-first', '7t', *DESK_STAGES)
PROBES = {'5a-hc': '2', '5a-smmu': '7', '5a': '10', '5c': '11'}
ONE_CORE = ('native-ufs-probe', 'native-ufs-root', 'native-source-storage', 'sheng-log', 'sheng-data-persist')
AUTORESET_MAX = 2400
PING_PERIOD = 10
INPUTS = {'kernel': 'kernel.macho', 'trust_cache': 'kernel.macho.trustcache', 'data_ramdisk': 'scratch-data.img',
          'root_policies': 'kernel.macho.vroot', 'gpu_addon': 'kernel.macho.gpuaddon'}
DEVICE = Path(__file__).resolve().parents[1]
WINDOWS = ('OS', 'SystemOS', 'App')
ENTRY_KEYS = {'id', 'title', 'type', 'path', 'initrd', 'args', 'enabled'}
RAMDISK_RECORDS = {'packed': ['PackedRAMDisk'], 'dense': ['RAMDisk'], 'none': []}
RAM_PATH_MAX, RAM_SEED_MAX, RAM_STAGES = 0x80000000, 0x40000000, ('6a', '6b')
TRACE_STAGES = ('7c-first', '7c', '7f-first', '7f', '7g-first', '7g', '7i-first', '7i', '7j-first', '7j', '7k-first',
                '7k', '7l-first', '7l', '7m-first', '7m', '7n-first', '7n', '7o-first', '7o', '7p-first', '7p',
                '7q-first', '7q', '7r-first', '7r', '7t-first', '7t', *DESK_STAGES[:-1])
HELD_STAGES = ('7n-first', '7n')
SMP_STAGES = ('7o-first', '7o', '7p-first', '7p', '7q-first', '7q', '7r-first', '7r', '7t-first', '7t', *DESK_STAGES)
LEVEL_STAGES = AWAKE_STAGES = ('7p-first', '7p', '7q-first', '7q', '7r-first', '7r', '7t-first', '7t', *DESK_STAGES)
TOUCH_STAGES = ('7q-first', '7q', '7r-first', '7r', '7t-first', '7t', *DESK_STAGES)
ROW_STAGES = ('7m-first', '7m', *HELD_STAGES, *SMP_STAGES)
DRIVER_LEVELS = ('4', '5', '6', '7', '8')
OPTIONAL = {'exec-log': (('1',), ('6a', '6b', '6c-first', '6c', *TRACE_STAGES[:-1])),
            'initproc-trace': (('1',), TRACE_STAGES[:-1]),
            'crash-trace': (('1',), TRACE_STAGES),
            'tb321fu-gpu': (('1', '2', '3'), ('7f-first', '7f', '7g-first', '7g')),
            'fb-half-rows': (('0',), ROW_STAGES),
            'fb-half-rate': (('0',), HELD_STAGES),
            'fb-half-checks': (('1',), DESK_STAGES[:-1]),
            'fb-half-keep': (('0',), HOLD_STAGES),
            'fb-half-grid': (('0',), HOLD_STAGES),
            'fb-turn': (('1', '3'), TURN_STAGES),
            'fb-flip': (('1', '2'), KEPT_STAGES[2:3]),
            'fb-flip-one': (('10',), KEPT_STAGES[2:3]),
            'fb-flip-sign': (('1',), KEPT_STAGES[2:3]),
            'fb-flip-compare': (('64',), KEPT_STAGES[2:3]),
            'tb321fu-buffers': (('2', '3'), KEPT_STAGES[2:3]),
            'tb321fu-touch-reset': (('300',), KEPT_STAGES),
            'tb321fu-measure': (('2',), ('7y-restart',)),
            'tb321fu-scroll-reads': (('1', '2'), ('7y-restart',)),
            'tb321fu-app-protect': (('0',), HOLD_STAGES),
            'memory-outside': (('0',), HOLD_STAGES),
            'materialize-library-apple': (('0',), HOLD_STAGES),
            'tb321fu-root-space': (('0',), HOLD_STAGES),
            'tb321fu-volume-group': (('0',), HOLD_STAGES),
            'tb321fu-memory-test': (('1',), KEPT_STAGES),
            'tb321fu-kick': (('1',), KEPT_STAGES),
            'tb321fu-dock': (('1',), KEPT_STAGES),
            'tb321fu-stress': (('1',), KEPT_STAGES),
            'tb321fu-desk-end': (('1',), KEPT_STAGES[2:3]),
            'tb321fu-tour-early': (('1',), KEPT_STAGES[2:3]),
            'tb321fu-touch-frame': (('1',), KEPT_STAGES[2:3]),
            'tb321fu-wifi': (('1', '2', '3', *DRIVER_LEVELS), KEPT_STAGES[2:3]),
            'tb321fu-wifi-hang': (('1',), KEPT_STAGES[2:3]),
            'tb321fu-xprotect': (('1',), KEPT_STAGES[2:3]),
            'tb321fu-long': (('3600', '4500'), KEPT_STAGES[2:3]),
            'tb321fu-tools': (('1', '2'), KEPT_STAGES[2:3]),
            'tb321fu-repeat-tlbi': (('0',), KEPT_STAGES),
            'tb321fu-kernel-bypass': (('1',), KEPT_STAGES),
            'tb321fu-take': (('1',), KEPT_STAGES),
            'tb321fu-front': (('1',), KEPT_STAGES),
            'tb321fu-swap-core': (('2', '3', '4', '6'), KEPT_STAGES),
            'tb321fu-remote': (('1', '2'), KEPT_STAGES[2:3]),
            'tb321fu-hosts': (('1',), KEPT_STAGES[2:3]),
            'tb321fu-l3': (('0', '1'), HOLD_STAGES),
            'tb321fu-small-cores': (('0', '1'), HOLD_STAGES),
            'vsync-fixed': (('1',), HOLD_STAGES)}
LOG_AT = r'20[0-9]{2}(0[1-9]|1[0-2])(0[1-9]|[12][0-9]|3[01])([01][0-9]|2[0-3])[0-5][0-9]'
LONG_WITHOUT = ('tb321fu-desk-end', 'tb321fu-kick', 'tb321fu-dock', 'tb321fu-stress', 'tb321fu-tools', 'tb321fu-xprotect',
                'tb321fu-log-at')
ROUTINE = {'tb321fu-wifi': DRIVER_LEVELS[-1:], 'tb321fu-l3': ('0',), 'tb321fu-small-cores': ('0',),
           'tb321fu-buffers': ('3',),
           'tb321fu-front': ('1',), 'tb321fu-swap-core': ('2', '3', '4', '6'),
           'tb321fu-remote': ('1',), 'tb321fu-take': ('1',), 'tb321fu-hosts': ('1',), 'fb-flip': ('2',)}
METAL_STAGES = ('7l-first', '7l', *ROW_STAGES)
METAL_NAMED = ', '.join(METAL_STAGES[:-1]) + f' and {METAL_STAGES[-1]}'
REQUIRED = {'tb321fu-gpu': ((('4', '5', '6'), ('7i-first', '7i')), (('7', '8'), ('7j-first', '7j')),
                           (('9',), ('7k-first', '7k')), (('10',), METAL_STAGES)),
            'gpu-addon': ((('1',), METAL_STAGES),),
            'fb-half-rate': ((('10',), ('7o-first', '7o')), (('20',), LEVEL_STAGES[:-len(DESK_STAGES)]),
                             (('60',), DESK_STAGES)),
            'fb-map': ((('1',), DESK_STAGES),),
            'vsync': ((('60', '120'), HOLD_STAGES),),
            'tb321fu-cores': ((('124',), TOUR_STAGES[:4]), (('380',), DESK_STAGES[4:])),
            'tb321fu-tour': ((('1',), TOUR_STAGES), (('2',), KEPT_STAGES[:2]), (('3', '5'), KEPT_STAGES[2:3]),
                             (('4',), KEPT_STAGES[3:4]), (('6',), KEPT_STAGES[4:])),
            'tb321fu-load': ((('1',), KEPT_STAGES[4:]),),
            'tb321fu-hold': ((('1',), HOLD_STAGES),),
            'tb321fu-logstream': ((('1', '0'), KEPT_STAGES[2:3]),),
            'cs-lazy': ((('1',), HOLD_STAGES),),
            'uefi-watchdog-hang': ((('2460',), ('7y-first',)),),
            'tb321fu-heat-test': ((('600', '200'), ('7y-heat',)),),
            'text-fixup0': (((TEXT_FIXUP,), ('7u', '7w-8bit')),),
            'tb321fu-xr10': ((('0',), ('7w-8bit',)),),
            'tb321fu-measure': ((('1',), ('7x',)),),
            'tb321fu-gpu-level': ((('8',), LEVEL_STAGES),),
            'tb321fu-touch': ((('1',), TOUCH_STAGES),)}
DISPLAY_STAGES = ('7f-first', '7f', '7g-first', '7g', '7i-first', '7i', '7j-first', '7j', '7k-first', '7k', '7l-first',
                  '7l', *ROW_STAGES)
DISPLAY_AUTORESET, ROW_AUTORESET, KEPT_AUTORESET, LOAD_AUTORESET = '480', '900', '1200', '2400'
LOG_STAGES = ('7g-first', '7g', *ROW_STAGES[:-1])
GMU_FIRMWARE = ('firmware/gmu_gen70900.bin', 0o644, 78588,
                '9685f62c42543befcaee68d25355e16bf55cdb0d573bddcc9f6633f59eec3f72')
SQE_FIRMWARE = ('firmware/gen70900_sqe.fw', 0o644, 85364,
                'f756bafe5f69a87161c7c53385386374a791861a574c244e845baba677993842')
ZAP_FIRMWARE = ('firmware/gen70900_zap.mbn', 0o644, 12088,
                '50d71a72a54155d5e8bd178151d333320b5b628fd17bc0da69691e2b5aeb227d')
TOUCH_FIRMWARE = ('firmware/novatek_ts_boe_fw.bin', 0o644, 196608,
                  '9397719683cf6acd6cf4c16888f516ed0209e3d6866baeff9e3151deb9caa61d')
AMSS_FIRMWARE = ('firmware/wcn7850_amss.bin', 0o644, 6090816,
                 '43aadfd3df887f27de74020273aee484bac6a31dd53068f91baf2a9b094d6a68')
M3_FIRMWARE = ('firmware/wcn7850_m3.bin', 0o644, 299660,
               '0e72f44df7defc269fe92dcea25d4d409046c04b77d41c510c52879b3dfc1055')
BOARD_FIRMWARE = ('firmware/wcn7850_board-2.bin', 0o644, 2431968,
                  '6a98237c743d864773a547e81e23f0c6dc721dcd7331926bee7381e2152e00fd')
WIFI_FIRMWARE = (AMSS_FIRMWARE, M3_FIRMWARE, BOARD_FIRMWARE)
GNUMAKE_TOOL = ('tools/gnumake', 0o755, 206624, 'e2c38c72e550e06812ea510bbcdeb696546f256fe9616dff23439bbd911f3c65')
CXXFILT_TOOL = ('tools/llvm-cxxfilt', 0o755, 444608, 'b94f5091994ffdbd2df9056848649058abf65399e783e81f7b963e9b063e4c9a')
TOOLS = (GNUMAKE_TOOL, CXXFILT_TOOL)
FIRMWARE_STAGES = {'7i-first': (GMU_FIRMWARE,), '7i': (GMU_FIRMWARE,), '7j-first': (GMU_FIRMWARE, SQE_FIRMWARE),
                   '7j': (GMU_FIRMWARE, SQE_FIRMWARE), '7k-first': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7k': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7l-first': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7l': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7m-first': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7m': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7n-first': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7n': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7o-first': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7o': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7p-first': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7p': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE),
                   '7q-first': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE, TOUCH_FIRMWARE),
                   '7q': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE, TOUCH_FIRMWARE),
                   '7r-first': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE, TOUCH_FIRMWARE),
                   '7r': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE, TOUCH_FIRMWARE),
                   '7t-first': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE, TOUCH_FIRMWARE),
                   '7t': (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE, TOUCH_FIRMWARE),
                   **{stage: (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE, TOUCH_FIRMWARE) for stage in DESK_STAGES}}
PIN_STAGES = {pin[0]: tuple(stage for stage, pins in FIRMWARE_STAGES.items() if pin in pins)
              for pin in (GMU_FIRMWARE, SQE_FIRMWARE, ZAP_FIRMWARE, TOUCH_FIRMWARE)}
DISPLAY = {'offline-mobile-graphics-load': '1', 'offline-legacy-register': '1', 'offline-legacy-gop': '1',
           'offline-legacy-unit-scale': '2', 'offline-legacy-pm': '1', 'offline-legacy-validate': '1',
           'offline-legacy-transfer': '1', 'offline-legacy-phase': '4', 'offline-legacy-cpu-present': '1',
           'fb-half': '2', 'vsync': '60'}
ROOT_RECORDS = ('RootPolicies', 'GpuAddon')
MAXVNODES, CONFIG_VNODES = 132096, 1024
CORES = 8
SUBTYPE, TRAITS = 'artwork-device-subtype', ('has-round-cornered-mac-display', 'partially-occluded-display',
                                             'oled-display', 'supports-burnin-mitigation')
SHIM, STRESS, LOAD, SHIM_MODE = 'bootshim/apfs_boot_util', 'stress/stress', 'load/load', 0o755
BUILT = ('load/built', 'load/built-arm64e')
BUNDLES, BUNDLE = 'GPUBundles/', 'GPUBundles/NativeAdrenoMetal.bundle/'
BUNDLE_PLIST, BUNDLE_EXECUTABLE = f'{BUNDLE}Contents/Info.plist', f'{BUNDLE}Contents/MacOS/NativeAdrenoMetal'
BUNDLE_CLASS, MARKER, MARKER_MODE = 'NativeAdrenoMetalDevice', 'GPUBundles/NativeAdrenoMetal.publish', 0o644
LOGS, LOGS_MODE = {'Library/LaunchDaemons/org.unixnu.tb321fu.logstream.plist':
                   'package/LaunchDaemons/org.unixnu.tb321fu.logstream.plist',
                   'logstream/logstream.sh': 'package/logstream/logstream.sh'}, 0o644
AWAKE = {'Library/LaunchDaemons/org.unixnu.tb321fu.awake.plist': 'package/LaunchDaemons/org.unixnu.tb321fu.awake.plist'}
REMOTE = 'remote/keys'
REMOTE_LINE = r'from="([0-9.]{7,15})",restrict,pty ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI[A-Za-z0-9+/]{43}\n'
PRIVATE = [ipaddress.IPv4Network(net) for net in ('10.0.0.0/8', '172.16.0.0/12', '192.168.0.0/16')]
TOUR = {'tour/tour.txt': 'package/tour/tour.txt'}
TOURS = {f'tour/{name}.txt': f'package/tour/{name}.txt' for name in ('kept', 'restart', 'shutdown', 'wide', 'safari')}
KEPT = {'Library/LaunchDaemons/org.unixnu.tb321fu.kept.plist': 'package/LaunchDaemons/org.unixnu.tb321fu.kept.plist',
        'kept/kept.sh': 'package/kept/kept.sh'}
LOADED = {'load/sums.txt': 'package/load/sums.txt', 'tour/load.txt': 'package/tour/load.txt'}
AGENTS = {f'Library/LaunchAgents/org.unixnu.tb321fu.{name}': f'package/LaunchAgents/org.unixnu.tb321fu.{name}'
          for name in ('scale.plist', 'scale.js', 'tour.plist', 'tour.js')}
TOUR_JOB = 'package/LaunchAgents/org.unixnu.tb321fu.tour.js'
HOLD_FILES = {stage: {**AGENTS, **({**KEPT, **TOURS} if stage in KEPT_STAGES else {}),
                      **(LOADED if stage in KEPT_STAGES[4:] else {})} for stage in HOLD_STAGES}
LC_CODE_SIGNATURE, SUPERBLOB, CODEDIRECTORY, SHA256, SHA384 = 0x1d, 0xfade0cc0, 0xfade0c02, 2, 4


def expected(stage):
    at = STAGES.index(stage)
    wanted = {'uefi-watchdog': '1'}
    if STAGES.index('4') <= at < STAGES.index('routine'):
        wanted['usb-console'] = '1'
    if stage == '4-smp' or stage in SMP_STAGES:
        wanted['smp'] = '1'
    if stage in SMP_STAGES:
        wanted.update({'armcpu-spi-ipi': '1', 'armcpu-self-ipi': '1'})
    if stage in PROBES:
        wanted['native-ufs-probe'] = PROBES[stage]
    if at >= STAGES.index('6a'):
        wanted.update({'native-ufs-root': '1', 'native-source-storage': '1',
                       'sched_preemption_disable_debug_mode': '0', 'interrupt-masked-debug-mode': '0',
                       'apfs-boot-shim': '1'})
    if at >= STAGES.index('6b'):
        wanted['sheng-log'] = '1'
    if at >= STAGES.index('6c-first'):
        wanted['sheng-data-persist'] = '2'
    if stage in ('6c-first', '7c-first', '7f-first', '7g-first', '7i-first', '7j-first', '7k-first', '7l-first',
                 '7m-first', '7n-first', '7o-first', '7p-first', '7q-first', '7r-first', '7t-first', *TOUR_STAGES,
                 '7y-first'):
        wanted['data-reset'] = '1'
    if at >= STAGES.index('7c-first'):
        wanted.update({'aks': '1', 'offline-key-events': '1'})
    if stage in DISPLAY_STAGES:
        wanted.update(DISPLAY, autoreset=ROW_AUTORESET if stage in ROW_STAGES else DISPLAY_AUTORESET)
    if stage in HOLD_STAGES:
        del wanted['vsync']
        wanted['autoreset'] = ('0' if stage in ('7y-first', 'routine') else LOAD_AUTORESET if stage in KEPT_STAGES[4:]
                               else KEPT_AUTORESET)
    if stage in LOG_STAGES and stage not in ('7y-restart', '7y-load'):
        wanted['tb321fu-logstream'] = '1'
    return wanted


def argument_failures(arguments, stage):
    values = {}
    for argument in arguments:
        name, _, value = argument.partition('=')
        values.setdefault(name, []).append(value)
    wanted = expected(stage)
    optional = {name: wants for name, (wants, stages) in OPTIONAL.items() if stage in stages}
    if stage == 'routine':
        optional.update(ROUTINE)
    at = values.get('tb321fu-log-at', [''])[0]
    if stage in KEPT_STAGES[2:3] and values.get('tb321fu-wifi') == ['8'] and re.fullmatch(LOG_AT, at):
        optional['tb321fu-log-at'] = (at,)
    required = {name: wants for name, pairs in REQUIRED.items() for wants, stages in pairs if stage in stages}
    if 'tb321fu-long' in values and 'tb321fu-long' in optional:
        wanted['autoreset'] = '0'
        del required['tb321fu-tour']
    allowed = {'-v', 'vc-text', *wanted, *optional, *required, 'autoreset'} | (
        {'uefi-watchdog-hang'} if stage == '3' else {'-noprogress'} if stage in HOLD_STAGES else set())
    failures = [f'{name} given {len(found)} times' for name, found in values.items() if len(found) > 1]
    failures += [f'{name} is not an argument of stage {stage}' for name in values if name not in allowed]
    failures += [f'{name}={values.get(name, [None])[0]} where stage {stage} needs {want}'
                 for name, want in wanted.items() if values.get(name, [None])[0] != want]
    failures += [f'{name}={values[name][0]} where stage {stage} takes only ' +
                 ' or '.join(f'{name}={want}' for want in wants)
                 for name, wants in optional.items() if name in values and values[name][0] not in wants]
    failures += [f'{name}={values.get(name, [None])[0]} where stage {stage} needs ' +
                 ' or '.join(f'{name}={want}' for want in wants)
                 for name, wants in required.items() if values.get(name, [None])[0] not in wants]
    failures += [f'smp={values["smp"][0]} beside {name}, where storage runs on the boot core alone'
                 for name in ONE_CORE if name in values and 'smp' in values and stage not in SMP_STAGES]
    if 'vsync-fixed' in values and values.get('vsync') != ['120']:
        failures.append('vsync-fixed without vsync=120')
    if stage in HOLD_STAGES and ('vc-text' in values) == ('-noprogress' in values):
        failures.append(f'stage {stage} takes one of vc-text=1 and -noprogress, since the kernel draws a progress bar '
                        'over macOS with neither')
    if '-noprogress' in values and ('-v' in values or values['-noprogress'][0]):
        failures.append('-noprogress takes no value and stands in place of -v')
    if 'tb321fu-wifi-hang' in values and values.get('tb321fu-wifi') != ['1']:
        failures.append('tb321fu-wifi-hang without tb321fu-wifi=1')
    if 'tb321fu-remote' in values and values.get('tb321fu-wifi') != ['8']:
        failures.append('tb321fu-remote without tb321fu-wifi=8')
    failures += [f'{name} without fb-flip=2'
                 for name in ('fb-flip-one', 'fb-flip-sign', 'fb-flip-compare', 'tb321fu-buffers')
                 if name in values and values.get('fb-flip') != ['2']]
    failures += [f'{name} beside tb321fu-remote, which goes into everyday images'
                 for name in ('fb-flip-one', 'fb-flip-sign', 'fb-flip-compare', 'tb321fu-scroll-reads')
                 if name in values and 'tb321fu-remote' in values]
    if 'tb321fu-scroll-reads' in values and (values.get('tb321fu-tour') != ['3'] or 'fb-half-keep' in values):
        failures.append('tb321fu-scroll-reads needs tb321fu-tour=3 and the kept mappings, so no fb-half-keep=0')
    if 'tb321fu-tour-early' in values and (values.get('tb321fu-tour') != ['3'] or 'fb-turn' not in values):
        failures.append('tb321fu-tour-early needs tb321fu-tour=3 and fb-turn, whose script has the early marks')
    if values.get('fb-flip') == ['2'] and 'vc-text' in values:
        failures.append('fb-flip=2 beside vc-text, whose lines go into the first buffer behind the driver')
    if 'tb321fu-xprotect' in values and values.get('tb321fu-wifi') != ['8']:
        failures.append('tb321fu-xprotect without tb321fu-wifi=8')
    failures += [f'{name} beside tb321fu-long, whose start leaves it out' for name in LONG_WITHOUT
                 if name in values and 'tb321fu-long' in values]
    if values.get('tb321fu-tour') == ['5'] and 'fb-turn' not in values:
        failures.append('tb321fu-tour=5 needs fb-turn, since its places are those of the turned display')
    if stage == 'routine' and values.get('vsync') == ['120'] and 'vsync-fixed' not in values:
        failures.append('vsync=120 without vsync-fixed=1 at routine')
    if len(' '.join(arguments).encode()) > ARGUMENT_BYTES:
        failures.append(f'the arguments take {len(" ".join(arguments).encode())} bytes, more than {ARGUMENT_BYTES} of '
                        'the 1024 the kernel keeps')
    if values.get('vc-text', ['1'])[0] != '1':
        failures.append(f'vc-text={values["vc-text"][0]} where only vc-text=1 is known')
    autoreset = values.get('autoreset', [None])[0]
    seconds = decimal(autoreset)
    if stage not in HOLD_STAGES and (seconds is None or not seconds <= AUTORESET_MAX):
        failures.append(f'autoreset={autoreset} where stage {stage} needs 1 to {AUTORESET_MAX}, no leading zero')
    hang = values.get('uefi-watchdog-hang', [None])[0]
    if hang is not None and stage not in HOLD_STAGES and (
            seconds is None or decimal(hang) is None or not decimal(hang) <= seconds - PING_PERIOD):
        failures.append(f'uefi-watchdog-hang={hang} where stage {stage} needs 1 to the autoreset less {PING_PERIOD}, '
                        'no leading zero')
    return failures


def policy_failures(bundle, report):
    build = tomllib.loads((DEVICE / 'board.toml').read_text())['board']['os_profile'].rsplit('-', 1)[1]
    committed = [(DEVICE / 'scripts/policies' / build / name / 'manifest.header.bin').read_bytes() for name in WINDOWS]
    keys = {hashlib.sha256((DEVICE / 'scripts/policies' / build / name / 'trusted-key.bin').read_bytes()).digest()
            for name in WINDOWS}
    failures = []
    if hashlib.sha256(bundle).hexdigest() != report.get('policy_bundle_sha256'):
        failures.append('the carried root policies are not the bundle of the source storage report')
    if len(bundle) < 32 or bundle[:8] != b'VROOTB01':
        return failures + ['the carried root policies are no VROOTB01 bundle']
    version, count, total = struct.unpack_from('<QQQ', bundle, 8)
    if version != 1 or count != len(WINDOWS) or total != len(bundle) or len(bundle) < 32 + 16 * count:
        return failures + [f'the root policy bundle holds version {version}, {count} headers, {total} bytes']
    try:
        anchor = bytes.fromhex(report.get('trusted_key_sha256', ''))
    except (TypeError, ValueError):
        anchor = b''
    if len(keys) != 1 or anchor not in keys:
        failures.append('the report\'s trusted_key_sha256 is not the committed anchor')
    for index, name in enumerate(WINDOWS):
        at, size = struct.unpack_from('<QQ', bundle, 32 + 16 * index)
        header = bundle[at:at + size]
        if header != committed[index]:
            failures.append(f'{name}: the bundle header is not the committed manifest.header.bin')
        if header[120:152] != anchor:
            failures.append(f'{name}: the header signs anchor {header[120:152].hex()[:16]}, not the report\'s')
    return failures


def adt_facts(blob):
    root = adt_node(blob)[0]
    chosen = adt_child(root, 'chosen')
    return (chosen[0].get('unique-chip-id'), set(adt_child(chosen, 'memory-map')[0]),
            adt_child(root, 'defaults')[0].get('vmm-present'))


def root_record_failures(memory, vmm):
    failures = [f'/chosen/memory-map has no {record} record' for record in ROOT_RECORDS if record not in memory]
    if vmm != struct.pack('<I', 1):
        failures.append('/defaults vmm-present is not 1, so AMFI waits for a PMGR')
    return failures


def vnode_failures(blob):
    value = adt_child(adt_node(blob)[0], 'defaults')[0].get('kern.maxvnodes')
    if value == struct.pack('<I', MAXVNODES):
        return []
    return [f'/defaults kern.maxvnodes is not {MAXVNODES}, so desiredvnodes takes the kernel\'s CONFIG_VNODES of '
            f'{CONFIG_VNODES}']


def sleep_failures(blob, stage):
    value = adt_child(adt_node(blob)[0], 'defaults')[0].get('sleep-disabled')
    return [] if stage not in HOLD_STAGES or value == struct.pack('<I', 1) else [
        f'/defaults sleep-disabled is not 1, so stage {stage} could start a sleep it does not wake from']


def kept_failures(blob, stage):
    value = adt_child(adt_node(blob)[0], 'chosen')[0].get('ephemeral-storage')
    return [] if stage not in HOLD_STAGES or value is None else [
        f'/chosen has ephemeral-storage, so at stage {stage} usermanagerd skips its session setup and aborts at the login']


def probe_failures(prepared, stage):
    wanted = BARLESS if stage in HOLD_STAGES else PREPARED_PROBE
    if prepared is None or prepared.get('probe') == wanted:
        return []
    return [f'the kernel was prepared with the probe options {prepared.get("probe")}, where stage {stage} takes {wanted}']


def panel_failures(blob, stage):
    if stage not in HOLD_STAGES:
        return []
    values = adt_child(adt_node(blob)[0], 'product')[0]
    wrong = [f'{SUBTYPE} is not 0'] if values.get(SUBTYPE) != struct.pack('<I', 0) else []
    return [f'/product {text}, which does not fit the tablet\'s panel'
            for text in (*wrong, *(f'has {name}' for name in TRAITS if name in values))]


def menu_failures(config, stage):
    title, seconds = ('MicroOS', 5) if stage in HOLD_STAGES else ('Restart', 3)
    waits = config.get('boot', {}).get('timeout')
    resets = [entry.get('title') for entry in config.get('entry', []) if entry.get('action') == 'reset']
    failures = [] if resets == [title] else [f'the menu names its reset {resets}, where stage {stage} takes {title}']
    return failures + ([] if waits == seconds else [f'the menu waits {waits} s, where stage {stage} takes {seconds}'])


def window_failures(blob, stage):
    value = adt_child(adt_node(blob)[0], 'chosen')[0].get('darwinboot-memory-size')
    window = struct.unpack('<Q', value)[0] if value is not None and len(value) == 8 else None
    wanted = WIDE_WINDOW if stage in WIDE_STAGES else WINDOW
    return [] if window == wanted else [f'the device tree gives DarwinBoot a window of '
                                        f'{"no size" if window is None else hex(window)}, where stage {stage} takes '
                                        f'{wanted:#x}']


def outside_failures(blob, stage):
    table = adt_child(adt_node(blob)[0], 'chosen')[0].get('darwinboot-memory-outside')
    wanted = bytes(16 * OUTSIDE_RANGES) if stage in WIDE_STAGES else None
    return [] if table == wanted else [
        f'the table for free memory outside the window is {"missing" if table is None else table.hex()}, where stage '
        f'{stage} takes {"none" if wanted is None else f"{len(wanted)} bytes of 0"}']


def script_marks(script, job):
    marks = {words[2]: (int(words[0]), int(words[3])) for words in map(str.split, script.splitlines())
             if len(words) == 4 and words[1] == 'mark' and words[2].split('-')[0] in ('full', 'small')}
    plan = {name: (int(at), int(length)) for name, at, length in
            re.findall(r"^    \['([a-z0-9-]+)', ([0-9]+), ([0-9]+)\],$", job, re.M)}
    return marks, plan


def tour_failures():
    marks, plan = script_marks((DEVICE / TOUR['tour/tour.txt']).read_text(), (DEVICE / TOUR_JOB).read_text())
    return [] if marks and marks == plan else [f'{TOUR_JOB} moves at {plan}, the marks of tour.txt are {marks}']


def cpu_failures(blob, stage):
    smp = stage == '4-smp' or stage in SMP_STAGES
    count, wanted = len(adt_child(adt_node(blob)[0], 'cpus')[1]), CORES if smp else 1
    return [] if count == wanted else [f'the device tree gives the kernel {count} of {CORES} cores, where stage {stage} '
                                       f'takes {wanted}']


def addon_files(blob):
    if len(blob) < 24 or blob[:8] != b'NGPUADD2' or struct.unpack_from('<Q', blob, 16)[0] != len(blob):
        return None
    files, at = {}, 24
    try:
        for _ in range(struct.unpack_from('<I', blob, 8)[0]):
            length, mode, size, packed = struct.unpack_from('<IIQQ', blob, at)
            at += 24
            if not 2 <= length <= 160 or blob[at + length - 1] or not packed:
                return None
            name = blob[at:at + length - 1].decode()
            at += (length + 7) & ~7
            body = zlib.decompress(blob[at:at + packed])
            at += (packed + 7) & ~7
            if len(body) != size or name in files or at > len(blob):
                return None
            files[name] = (mode, body)
    except (struct.error, IndexError, UnicodeDecodeError, zlib.error):
        return None
    return files if at == len(blob) else None


def cdhash(binary):
    try:
        if struct.unpack_from('<I', binary)[0] != 0xfeedfacf:
            return None
        at, signatures = 32, []
        for _ in range(struct.unpack_from('<I', binary, 16)[0]):
            command, size = struct.unpack_from('<II', binary, at)
            if size < 8:
                return None
            if command == LC_CODE_SIGNATURE:
                signatures.append(struct.unpack_from('<II', binary, at + 8))
            at += size
        if len(signatures) != 1:
            return None
        start, size = signatures[0]
        blob = binary[start:start + size]
        magic, length, count = struct.unpack_from('>III', blob)
        if magic != SUPERBLOB or length > len(blob):
            return None
        found, kinds = [], set()
        for index in range(count):
            kind, at = struct.unpack_from('>II', blob, 12 + 8 * index)
            if kind == 0 or 0x1000 <= kind < 0x1005:
                magic, length = struct.unpack_from('>II', blob, at)
                if magic == CODEDIRECTORY:
                    kinds.add(blob[at + 37])
                    if blob[at + 37] == SHA256 and at + length <= len(blob):
                        found.append(hashlib.sha256(blob[at:at + length]).digest()[:20])
    except (struct.error, IndexError):
        return None
    return found[0] if len(found) == 1 and SHA384 not in kinds else None


def trust_entries(bundle):
    try:
        count = struct.unpack_from('<I', bundle)[0]
        if not 1 <= count <= 128:
            return None
        starts = list(struct.unpack_from(f'<{count}I', bundle, 4)) + [len(bundle)]
        entries = {}
        for index in range(count):
            start, end = starts[index], starts[index + 1]
            if start < 4 + 4 * count or start % 4 or not start <= end <= len(bundle):
                return None
            module = bundle[start:end]
            version, size = struct.unpack_from('<I', module)[0], struct.unpack_from('<I', module, 20)[0]
            if version != 2 or len(module) != 24 + 24 * size:
                return None
            rows = [module[24 + 24 * i:48 + 24 * i] for i in range(size)]
            if any(not 1 <= row[20] <= 4 for row in rows) or any(a[:20] >= b[:20] for a, b in zip(rows, rows[1:])):
                return None
            entries.update((row[:20], row[20]) for row in rows)
    except struct.error:
        return None
    return entries


def bundle_failures(files, entries):
    bundled = sorted(name for name in files if name.startswith(BUNDLES))
    stray = [name for name in bundled if name != MARKER and not name.startswith(BUNDLE)]
    if stray:
        return [f'the GPU addon holds {stray}, outside {BUNDLE} and {MARKER}']
    if BUNDLE_PLIST not in files or BUNDLE_EXECUTABLE not in files:
        return [f'the GPU addon holds no {BUNDLE} with {BUNDLE_PLIST[len(BUNDLE):]} and '
                f'{BUNDLE_EXECUTABLE[len(BUNDLE):]}, which stages {METAL_NAMED} require']
    failures = []
    if MARKER not in files:
        failures.append(f'the GPU addon holds no {MARKER}, which stages {METAL_NAMED} require')
    else:
        mode, marker = files[MARKER]
        if mode != MARKER_MODE:
            failures.append(f'{MARKER} has mode {mode:o}, not {MARKER_MODE:o}')
        if marker:
            failures.append(f'{MARKER} holds {len(marker)} bytes, not 0')
    try:
        info = plistlib.loads(files[BUNDLE_PLIST][1])
    except (ValueError, ExpatError):
        info = None
    principal = info.get('NSPrincipalClass') if isinstance(info, dict) else None
    if principal != BUNDLE_CLASS:
        failures.append(f'{BUNDLE_PLIST} names NSPrincipalClass {principal}, not {BUNDLE_CLASS}')
    digest = cdhash(files[BUNDLE_EXECUTABLE][1])
    if digest is None:
        failures.append(f'{BUNDLE_EXECUTABLE} has no one SHA-256 CodeDirectory')
    elif entries is not None and entries.get(digest) != SHA256:
        failures.append(f'the trust cache holds no SHA-256 entry for CDHash {digest.hex()} of {BUNDLE_EXECUTABLE}')
    return failures


def firmware_wanted(stage, lines):
    levels = {f'tb321fu-wifi={level}' for level in DRIVER_LEVELS}
    driven = any(levels & set(line.split()) for line in lines)
    asked = any('tb321fu-tools=1' in line.split() for line in lines)
    return (*FIRMWARE_STAGES.get(stage, ()), *(WIFI_FIRMWARE if driven else ()), *(TOOLS if asked else ()))


def remote_wanted(lines):
    return any({'tb321fu-remote=1', 'tb321fu-remote=2'} & set(line.split()) for line in lines)


def remote_failures(files):
    mode, held = files[REMOTE]
    failures = [] if mode == LOGS_MODE else [f'{REMOTE} has mode {mode:o}, not {LOGS_MODE:o}']
    line = re.fullmatch(REMOTE_LINE, held.decode('latin-1'))
    try:
        near = bool(line) and any(ipaddress.IPv4Address(line[1]) in net for net in PRIVATE)
    except ValueError:
        near = False
    if not near:
        failures.append(f'{REMOTE} is not one ed25519 key for one private address with restrict and pty alone')
    return failures


def shim_failures(addon, trust, logs=False, firmware=(), metal=False, awake=False, tour=False, hold=None,
                  remote=False):
    files = addon_files(addon)
    if files is None:
        return ['the GPU addon is no NGPUADD2 file whose header, entries and size agree'], None
    pinned = [*(pin[0] for pin in firmware), *([REMOTE] if remote else [])]
    if REMOTE in files and not remote:
        return [f'the GPU addon holds {REMOTE}, which only tb321fu-remote takes'], None
    if files.keys() & {pin[0] for pin in WIFI_FIRMWARE} - set(pinned):
        return [f'the GPU addon holds the Wi-Fi firmware, which only levels {", ".join(DRIVER_LEVELS)} of tb321fu-wifi '
                'take'], None
    if files.keys() & {pin[0] for pin in TOOLS} - set(pinned):
        return ['the GPU addon holds programs of Apple\'s Command Line Tools, which only tb321fu-tools=1 takes'], None
    foreign = sorted(name for name in files if name in PIN_STAGES and name not in pinned)
    if foreign:
        stages = sorted({stage for name in foreign for stage in PIN_STAGES[name]}, key=STAGES.index)
        named = ', '.join(stages[:-1]) + f' and {stages[-1]}'
        return [f'the GPU addon holds {foreign}, which only stages {named} take'], None
    bundled = sorted(name for name in files if name.startswith(BUNDLES))
    if bundled and not metal:
        return [f'the GPU addon holds {bundled}, which only stages {METAL_NAMED} take'], None
    scripted = sorted(name for name in files if name.startswith('tour/'))
    hold = hold or {}
    programs = (SHIM, *([STRESS] if KEPT.items() <= hold.items() else []),
                *([LOAD] if LOADED.items() <= hold.items() else []))
    built = BUILT if LOAD in programs else ()
    if hold:
        wanted = {*hold, *programs[1:], *built}
        missing, extra = sorted(wanted - set(files)), sorted(
            {*scripted, *({STRESS, LOAD, *BUILT, *LOADED} & set(files))} - wanted)
        if missing or extra:
            return [f'the GPU addon lacks {missing} and holds {extra} beside them'], None
    elif scripted != (sorted(TOUR) if tour else []):
        return [f'the GPU addon holds {scripted or "no test script"}, where stages {", ".join(TOUR_STAGES)} take '
                f'{sorted(TOUR)} and no other stage any'], None
    entries = trust_entries(trust)
    failures = bundle_failures(files, entries) if metal else []
    others = sorted(name for name in files if not name.startswith(BUNDLES) and name not in TOUR and name not in hold and
                    name not in programs[1:] and name not in built)
    taken = [sorted([SHIM, *pinned, *held, *woken]) for held in ([*LOGS], *([] if logs else [[]]))
             for woken in ([*AWAKE], *([] if awake else [[]]))]
    if others not in taken:
        shim = ' and '.join([SHIM, *pinned])
        wanted = f'{shim} with the log stream job' if logs else f'{shim} alone or with the log stream job'
        wanted += ' and the awake job' if awake else ', with or without the awake job'
        return failures + [f'the GPU addon holds {others}, not {wanted}'], None
    for name in (*programs, *built):
        mode = files[name][0]
        failures += [] if mode == SHIM_MODE else [f'{name} has mode {mode:o}, not {SHIM_MODE:o}']
    failures += remote_failures(files) if remote else []
    for name, want_mode, size, digest in firmware:
        mode, blob = files[name]
        if mode != want_mode:
            failures.append(f'{name} has mode {mode:o}, not {want_mode:o}')
        if len(blob) != size:
            failures.append(f'{name} holds {len(blob)} bytes, not the pinned {size}')
        elif hashlib.sha256(blob).hexdigest() != digest:
            failures.append(f'{name} has another sha256 than the pin {digest[:16]}')
    for name, path in {**LOGS, **AWAKE, **TOUR, **hold}.items():
        if name in files:
            mode, carried = files[name]
            if mode != LOGS_MODE:
                failures.append(f'{name} has mode {mode:o}, not {LOGS_MODE:o}')
            if carried != (DEVICE / path).read_bytes():
                failures.append(f'{name} is not the port\'s {path}')
    failures += [] if entries is not None else ['the trust cache is no bundle of version 2 modules']
    digests = {name: cdhash(files[name][1]) for name in programs}
    for name, digest in digests.items():
        if digest is None:
            failures.append(f'{name} has no one SHA-256 CodeDirectory')
        elif entries is not None and entries.get(digest) != SHA256:
            failures.append(f'the trust cache holds no SHA-256 entry for CDHash {digest.hex()} of {name}')
    for name in built:
        digest = cdhash(files[name][1])
        if digest is None:
            failures.append(f'{name} has no one SHA-256 CodeDirectory')
        elif entries is not None and digest in entries:
            failures.append(f'the trust cache holds CDHash {digest.hex()} of {name}, which stands for a program '
                            'built on the tablet')
    for name in sorted({pin[0] for pin in TOOLS} & set(pinned)):
        digest = cdhash(files[name][1])
        if digest is None:
            failures.append(f'{name} has no one SHA-256 CodeDirectory')
        elif entries is not None and digest in entries:
            failures.append(f'the trust cache holds CDHash {digest.hex()} of {name}, which has to start by its '
                            'signature alone')
    return failures, digests[SHIM].hex() if digests[SHIM] else None


def seed_bytes(path):
    with path.open('rb') as stream:
        head = stream.read(32)
    if len(head) == 32 and head[:8] == b'DBRDISK1':
        return struct.unpack_from('<Q', head, 16)[0]
    return path.stat().st_size


def store_stage(stage):
    return STAGES.index(stage) >= STAGES.index('6c-first')


def seed_failures(logical, stage):
    if stage not in RAM_STAGES and not store_stage(stage):
        return []
    if logical is None:
        return [f'the entry carries no Data seed, which stage {stage} mounts']
    if stage in RAM_STAGES and logical > RAM_SEED_MAX:
        return [f'the Data seed holds {logical} bytes, above {RAM_SEED_MAX:#x}, the 1 GiB of data-ram.dbr, a sixth of '
                f'the 6 GiB the kernel runs in: stage {stage} keeps Data in RAM']
    if store_stage(stage) and logical <= RAM_PATH_MAX:
        return [f'the Data seed holds {logical} bytes, not above {RAM_PATH_MAX:#x}, which NativeRamBlock keeps in RAM: '
                f'stage {stage} takes the store\'s seed']
    return []


def decimal(value):
    return int(value) if value is not None and re.fullmatch(r'[1-9][0-9]{0,8}', value) else None


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-payload.py')
    parser.add_argument('payload', type=Path)
    parser.add_argument('--stage', required=True, choices=STAGES, help='the bring-up stage, README.md Stages')
    parser.add_argument('--unique-chip-id-file', required=True, type=Path)
    for key in INPUTS:
        parser.add_argument(f'--{key.replace("_", "-")}', type=Path)
    parser.add_argument('--storage-report', type=Path,
                        help='the report.json of build-tb321fu-source-storage.py; stages 6a and later need it')
    parser.add_argument('--prepared', type=Path,
                        help=f'the report of prepare-tb321fu-kernel.py; stages {", ".join(PREPARED_STAGES)} need it')
    args = parser.parse_args()
    if args.stage in PREPARED_STAGES and not args.prepared:
        raise SystemExit(f'stage {args.stage} takes the kernel of prepare-tb321fu-kernel.py: '
                         'pass its report with --prepared')
    prepared = json.loads(args.prepared.read_text()) if args.prepared else None
    root = STAGES.index(args.stage) >= STAGES.index('6a')
    if root and not (args.storage_report and args.root_policies):
        raise SystemExit(f'stage {args.stage} carries the root policies: pass --root-policies and --storage-report')
    if root and not (args.gpu_addon and args.trust_cache):
        raise SystemExit(f'stage {args.stage} carries the apfs_boot_util shim: pass --gpu-addon and --trust-cache')
    try:
        seed = int(args.unique_chip_id_file.read_text().strip(), 16)
    except ValueError:
        raise SystemExit('--unique-chip-id-file holds no hex value') from None
    marks = {f'{seed:x}', f'{seed:016x}', str(seed), seed.to_bytes(8, 'little').hex()}

    with tempfile.TemporaryDirectory(prefix='tb321fu-payload-', dir=args.payload.parent) as scratch:
        unixnu, config = payload_efi(args.payload, scratch)
        entries = []
        for index, entry in enumerate(config.get('entry', [])):
            if entry.get('type') != 'xnu':
                continue
            line = entry.get('args', '')
            if any(mark in line.lower() for mark in marks):
                failures = ['an argument carries the unique-chip-id value']
                line = 'withheld'
            else:
                failures = argument_failures(line.split(), args.stage)
            failures += [f'{key} is not allowed on an xnu entry' for key in sorted(set(entry) - ENTRY_KEYS)]
            if not entry.get('id'):
                failures.append(f'xnu entry {index} ({entry.get("title", "no title")}) has no id')
            initrd, data_seed = 'none', None
            if entry.get('initrd'):
                path = unixnu / entry['initrd']
                if path.is_file():
                    with path.open('rb') as stream:
                        initrd = 'packed' if stream.read(8) == b'DBRDISK1' else 'dense'
                    data_seed = seed_bytes(path)
                else:
                    failures.append(f'initrd {entry["initrd"]} is not in the payload')
                    initrd = 'missing'
            records, chip, read = None, None, False
            if not entry.get('path'):
                failures.append('the xnu entry has no path')
            elif not (unixnu / f'{entry["path"]}.adt').is_file():
                failures.append(f'{entry["path"]}.adt is not in the payload')
            else:
                try:
                    blob = (unixnu / f'{entry["path"]}.adt').read_bytes()
                    chip, memory, vmm = adt_facts(blob)
                    records = sorted({'RAMDisk', 'PackedRAMDisk'} & memory)
                    if root:
                        failures += root_record_failures(memory, vmm) + vnode_failures(blob)
                    read = True
                    failures += cpu_failures(blob, args.stage) + window_failures(blob, args.stage)
                    failures += sleep_failures(blob, args.stage) + panel_failures(blob, args.stage)
                    failures += kept_failures(blob, args.stage) + outside_failures(blob, args.stage)
                except (SystemExit, struct.error) as error:
                    failures.append(f'{entry["path"]}.adt does not parse: {error}')
            chip_set = chip is not None and len(chip) == 8 and struct.unpack('<Q', chip)[0] != 0
            chip_equal = chip_set and struct.unpack('<Q', chip)[0] == seed
            if read and not chip_equal:
                failures.append('/chosen unique-chip-id is not the value of --unique-chip-id-file')
            if initrd in RAMDISK_RECORDS and records is not None and records != RAMDISK_RECORDS[initrd]:
                failures.append(f'initrd {initrd} with the memory-map records {records}, '
                                f'where DarwinBoot needs {RAMDISK_RECORDS[initrd]}')
            failures += seed_failures(data_seed, args.stage)
            entries.append({'id': entry.get('id') or f'#{index}', 'args': line, 'initrd': initrd,
                            'data_seed_bytes': data_seed, 'ramdisk_records': records,
                            'unique_chip_id': {'set': chip_set, 'equal_to_file': chip_equal}, 'failures': failures})
        prepared_kernel = False
        if prepared:
            carried = unixnu / 'Payloads' / INPUTS['kernel']
            prepared_kernel = carried.is_file() and sha256(carried) == prepared['lzma_sha256']
            for entry in entries:
                if entry['args'] != prepared['kernel_args']:
                    entry['failures'].append('args differ from the line the kernel was sealed with: '
                                             f'{prepared["kernel_args"]}')
        policies, shim = [], None
        if root:
            carried = unixnu / 'Payloads' / INPUTS['root_policies']
            policies = (policy_failures(carried.read_bytes(), json.loads(args.storage_report.read_text()))
                        if carried.is_file() else ['the payload carries no root policies'])
            addon, trust = (unixnu / 'Payloads' / INPUTS[key] for key in ('gpu_addon', 'trust_cache'))
            if not addon.is_file():
                policies.append('the payload carries no GPU addon, which holds the apfs_boot_util shim')
            elif not trust.is_file():
                policies.append('the payload carries no trust cache for the apfs_boot_util shim')
            else:
                found, shim = shim_failures(addon.read_bytes(), trust.read_bytes(), args.stage in LOG_STAGES,
                                            firmware=firmware_wanted(args.stage, [entry['args'] for entry in entries]),
                                            metal=args.stage in METAL_STAGES, awake=args.stage in AWAKE_STAGES,
                                            tour=args.stage in TOUR_STAGES, hold=HOLD_FILES.get(args.stage),
                                            remote=remote_wanted([entry['args'] for entry in entries]))
                policies += found + (tour_failures() if args.stage in TOUR_STAGES else [])
        inputs = {}
        for key, name in INPUTS.items():
            given = getattr(args, key)
            carried = unixnu / 'Payloads' / name
            inputs[key] = {'carried': carried.is_file(),
                           'equal': bool(given) and carried.is_file() and sha256(carried) == sha256(given)}

    failures = [f'entry {entry["id"]}: {failure}' for entry in entries for failure in entry['failures']]
    failures += policies + menu_failures(config, args.stage)
    if not entries:
        failures.append('no xnu entry in unixnu.toml')
    if len({entry['id'] for entry in entries}) != len(entries):
        failures.append('unixnu.toml repeats an xnu entry id')
    failures += [f'{key} not carried or not equal to its input' for key, state in inputs.items()
                 if getattr(args, key) and not state['equal']]
    if prepared and not prepared_kernel:
        failures.append(f'the carried kernel is not the prepared kernel {prepared["lzma_sha256"]}')
    failures += probe_failures(prepared, args.stage)
    report = {'payload': str(args.payload), 'payload_sha256': sha256(args.payload), 'stage': args.stage,
              'entries': entries, 'inputs': inputs, 'shim_cdhash': shim, 'result': 'FAIL' if failures else 'PASS',
              'failures': failures}
    text = json.dumps(report, indent=2)
    if any(mark in text.lower() for mark in marks):
        raise SystemExit('FAIL: the report carries the unique-chip-id value and is withheld')
    print(text)
    if failures:
        sys.exit(1)


if __name__ == '__main__':
    main()
