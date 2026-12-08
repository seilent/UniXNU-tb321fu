#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
import re
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tb321fu_maps import adt_child, adt_node, payload_efi

PREPARED_PROBE = ['--no-reset']
PREPARED_STAGES = ('3', '4', '4-smp', '4b', '5a-hc', '5a-smmu', '5a', '5c')
STAGES = ('2', '3', '4', '4-smp', '4b', '5a-hc', '5a-smmu', '5a', '5c', '6a', '6b', '6c-first', '6c', 'routine')
PROBES = {'5a-hc': '2', '5a-smmu': '7', '5a': '10', '5c': '11'}
ONE_CORE = ('native-ufs-probe', 'native-ufs-root', 'native-source-storage', 'sheng-log', 'sheng-data-persist')
AUTORESET_MAX = 2400
PING_PERIOD = 10
INPUTS = {'kernel': 'kernel.macho', 'trust_cache': 'kernel.macho.trustcache', 'data_ramdisk': 'scratch-data.img'}
ENTRY_KEYS = {'id', 'title', 'type', 'path', 'initrd', 'args', 'enabled'}
RAMDISK_RECORDS = {'packed': ['PackedRAMDisk'], 'dense': ['RAMDisk'], 'none': []}


def expected(stage):
    at = STAGES.index(stage)
    wanted = {} if stage == 'routine' else {'uefi-watchdog': '1'}
    if STAGES.index('4') <= at < STAGES.index('routine'):
        wanted['usb-console'] = '1'
    if stage == '4-smp':
        wanted['smp'] = '1'
    if stage in PROBES:
        wanted['native-ufs-probe'] = PROBES[stage]
    if at >= STAGES.index('6a'):
        wanted.update({'native-ufs-root': '1', 'native-source-storage': '1'})
    if at >= STAGES.index('6b'):
        wanted['sheng-log'] = '1'
    if at >= STAGES.index('6c-first'):
        wanted.update({'sheng-data-persist': '2', 'data-persist': '2'})
    if stage == '6c-first':
        wanted['data-reset'] = '1'
    return wanted


def argument_failures(arguments, stage):
    values = {}
    for argument in arguments:
        name, _, value = argument.partition('=')
        values.setdefault(name, []).append(value)
    wanted = expected(stage)
    allowed = {'-v', 'vc-text', *wanted} | (set() if stage == 'routine' else {'autoreset'}) | (
        {'uefi-watchdog-hang'} if stage == '3' else set())
    failures = [f'{name} given {len(found)} times' for name, found in values.items() if len(found) > 1]
    failures += [f'{name} is not an argument of stage {stage}' for name in values if name not in allowed]
    failures += [f'{name}={values.get(name, [None])[0]} where stage {stage} needs {want}'
                 for name, want in wanted.items() if values.get(name, [None])[0] != want]
    failures += [f'smp={values["smp"][0]} beside {name}, where storage runs on the boot core alone'
                 for name in ONE_CORE if name in values and 'smp' in values]
    if values.get('vc-text', ['1'])[0] != '1':
        failures.append(f'vc-text={values["vc-text"][0]} where only vc-text=1 is known')
    autoreset = values.get('autoreset', [None])[0]
    seconds = decimal(autoreset)
    if stage != 'routine' and (seconds is None or not seconds <= AUTORESET_MAX):
        failures.append(f'autoreset={autoreset} where stage {stage} needs 1 to {AUTORESET_MAX}, no leading zero')
    hang = values.get('uefi-watchdog-hang', [None])[0]
    if hang is not None and (seconds is None or decimal(hang) is None or not decimal(hang) <= seconds - PING_PERIOD):
        failures.append(f'uefi-watchdog-hang={hang} where stage {stage} needs 1 to the autoreset less {PING_PERIOD}, '
                        'no leading zero')
    return failures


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
    parser.add_argument('--prepared', type=Path,
                        help=f'the report of prepare-tb321fu-kernel.py; stages {", ".join(PREPARED_STAGES)} need it')
    args = parser.parse_args()
    if args.stage in PREPARED_STAGES and not args.prepared:
        raise SystemExit(f'stage {args.stage} takes the kernel of prepare-tb321fu-kernel.py: '
                         'pass its report with --prepared')
    prepared = json.loads(args.prepared.read_text()) if args.prepared else None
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
            initrd = 'none'
            if entry.get('initrd'):
                path = unixnu / entry['initrd']
                if path.is_file():
                    with path.open('rb') as stream:
                        initrd = 'packed' if stream.read(8) == b'DBRDISK1' else 'dense'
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
                    chosen = adt_child(adt_node((unixnu / f'{entry["path"]}.adt').read_bytes())[0], 'chosen')
                    chip = chosen[0].get('unique-chip-id')
                    records = sorted({'RAMDisk', 'PackedRAMDisk'} & set(adt_child(chosen, 'memory-map')[0]))
                    read = True
                except (SystemExit, struct.error) as error:
                    failures.append(f'{entry["path"]}.adt does not parse: {error}')
            chip_set = chip is not None and len(chip) == 8 and struct.unpack('<Q', chip)[0] != 0
            chip_equal = chip_set and struct.unpack('<Q', chip)[0] == seed
            if read and not chip_equal:
                failures.append('/chosen unique-chip-id is not the value of --unique-chip-id-file')
            if initrd in RAMDISK_RECORDS and records is not None and records != RAMDISK_RECORDS[initrd]:
                failures.append(f'initrd {initrd} with the memory-map records {records}, '
                                f'where DarwinBoot needs {RAMDISK_RECORDS[initrd]}')
            entries.append({'id': entry.get('id') or f'#{index}', 'args': line, 'initrd': initrd,
                            'ramdisk_records': records, 'unique_chip_id': {'set': chip_set, 'equal_to_file': chip_equal},
                            'failures': failures})
        prepared_kernel = False
        if prepared:
            carried = unixnu / 'Payloads' / INPUTS['kernel']
            prepared_kernel = carried.is_file() and sha256(carried) == prepared['lzma_sha256']
            for entry in entries:
                if entry['args'] != prepared['kernel_args']:
                    entry['failures'].append('args differ from the line the kernel was sealed with: '
                                             f'{prepared["kernel_args"]}')
        inputs = {}
        for key, name in INPUTS.items():
            given = getattr(args, key)
            carried = unixnu / 'Payloads' / name
            inputs[key] = {'carried': carried.is_file(),
                           'equal': bool(given) and carried.is_file() and sha256(carried) == sha256(given)}

    failures = [f'entry {entry["id"]}: {failure}' for entry in entries for failure in entry['failures']]
    if not entries:
        failures.append('no xnu entry in unixnu.toml')
    if len({entry['id'] for entry in entries}) != len(entries):
        failures.append('unixnu.toml repeats an xnu entry id')
    failures += [f'{key} not carried or not equal to its input' for key, state in inputs.items()
                 if getattr(args, key) and not state['equal']]
    if prepared and not prepared_kernel:
        failures.append(f'the carried kernel is not the prepared kernel {prepared["lzma_sha256"]}')
    if args.stage in PREPARED_STAGES and prepared.get('probe') != PREPARED_PROBE:
        failures.append(f'the kernel was prepared with the probe options {prepared.get("probe")}, '
                        f'where stage {args.stage} takes {PREPARED_PROBE}')
    report = {'payload': str(args.payload), 'payload_sha256': sha256(args.payload), 'stage': args.stage,
              'entries': entries, 'inputs': inputs, 'result': 'FAIL' if failures else 'PASS', 'failures': failures}
    text = json.dumps(report, indent=2)
    if any(mark in text.lower() for mark in marks):
        raise SystemExit('FAIL: the report carries the unique-chip-id value and is withheld')
    print(text)
    if failures:
        sys.exit(1)


if __name__ == '__main__':
    main()
