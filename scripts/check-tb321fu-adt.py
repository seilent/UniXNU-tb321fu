#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
import re
import struct
import sys
import tempfile
import tomllib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tb321fu_maps import (WRITABLE, Region, adt_child, adt_node, board_regions, cells, contiguous_runs, memory_ranges,
                          node_body, payload_efi, reserved_regions)

DEVICE = Path(__file__).resolve().parents[1]
MEMORY_MAP = DEVICE / 'firmware/overlay/Platforms/Lenovo/tb321fuPkg/Library/MemoryMapLib/MemoryMapLib.c'
DEFAULT_WINDOW = 0x10000000
WINDOW_MAX = 0x200000000
WINDOW_STEP = 0x200000
GIB = 1 << 30


def payload_adts(payload, scratch):
    unixnu, config = payload_efi(payload, scratch)
    entries = [entry for entry in config.get('entry', []) if entry.get('type') == 'xnu']
    if not entries:
        raise SystemExit(f'{payload} has no xnu entry')
    ids = [entry.get('id') for entry in entries]
    if len(set(ids)) != len(ids):
        raise SystemExit(f'{payload} repeats an xnu entry id: {ids}')
    return [(entry['id'], (unixnu / f'{entry["path"]}.adt').read_bytes()) for entry in entries]


def string(value):
    return value.rstrip(b'\0').decode(errors='replace')


def live_cpus(text):
    body = node_body(text, 'cpus')
    if body is None:
        raise SystemExit('the live device tree has no /cpus node')
    cpus = []
    for block in re.findall(r'\n\t\t(?:\w+: )?cpu@[0-9a-fA-F]+ \{(.*?)\n\t\t\};', body, re.S):
        reg = re.search(r'\n\t\t\treg = <([^>]*)>;', block)
        capacity = re.search(r'\n\t\t\tcapacity-dmips-mhz = <([^>]*)>;', block)
        if not reg or not capacity:
            raise SystemExit('a live /cpus node has no reg or capacity-dmips-mhz')
        values = cells(reg.group(1))
        cpus.append({'reg': (values[0] << 32) | values[1], 'capacity': cells(capacity.group(1))[0],
                     'status': (re.search(r'\n\t\t\tstatus = "([^"]*)";', block) or [None, 'okay'])[1]})
    if not cpus:
        raise SystemExit('the live device tree lists no cpu@ node')
    return sorted(cpus, key=lambda cpu: cpu['reg'])


def depth(line):
    return len(line) - len(line.lstrip('\t'))


def live_timer(text):
    lines, found = text.split('\n'), []
    for at, line in enumerate(lines):
        if line.strip() != 'compatible = "arm,armv8-timer";':
            continue
        level = depth(line)
        start = next((n for n in range(at - 1, -1, -1) if depth(lines[n]) < level), -1)
        end = next((n for n in range(at + 1, len(lines)) if depth(lines[n]) < level), len(lines))
        found += [match.group(1) for match in (re.fullmatch(r'\t{%d}clock-frequency = <([^>]*)>;' % level, entry)
                                               for entry in lines[start + 1:end]) if match]
    if len(found) != 1:
        raise SystemExit('the live device tree has no arm,armv8-timer clock-frequency')
    return cells(found[0])[0]


def live_psci(text):
    match = re.search(r'\n(\t+)psci \{(.*?)\n\1\};', text, re.S)
    method = re.search(r'\n\t+method = "(\w+)";', match.group(2)) if match else None
    if not method:
        raise SystemExit('the live device tree has no psci method')
    return method.group(1)


def cpu_check(root, live):
    failures = []
    adt = [{'name': string(node[0]['name']), 'reg': struct.unpack('<I', node[0]['reg'])[0],
            'state': string(node[0]['state']), 'compatible': string(node[0]['compatible']),
            'cluster': chr(struct.unpack('<I', node[0]['cluster-type'])[0]) if 'cluster-type' in node[0] else None,
            'timebase': struct.unpack('<I', node[0]['timebase-frequency'])[0]} for node in adt_child(root, 'cpus')[1]]
    tablet = live_cpus(live)
    smallest = min(cpu['capacity'] for cpu in tablet)
    expected = {cpu['reg']: 'E' if cpu['capacity'] == smallest else 'P' for cpu in tablet if cpu['status'] == 'okay'}
    if sorted(cpu['reg'] for cpu in adt) not in ([0], sorted(expected)):
        failures.append(f'ADT cpus {[hex(c["reg"]) for c in adt]}, neither the boot core 0x0 alone nor the live cpus '
                        f'{[hex(r) for r in sorted(expected)]}')
    for cpu in adt:
        if expected.get(cpu['reg']) != cpu['cluster']:
            failures.append(f'{cpu["name"]} reg {cpu["reg"]:#x} cluster-type {cpu["cluster"]}, '
                            f'the live capacity gives {expected.get(cpu["reg"])}')
    running = [cpu['reg'] for cpu in adt if cpu['state'] == 'running']
    if running != [0] or any(cpu['state'] not in ('running', 'waiting') for cpu in adt):
        failures.append(f'cpu states {[(hex(cpu["reg"]), cpu["state"]) for cpu in adt]}, where only reg 0x0 runs')
    timer = live_timer(live)
    if any(cpu['timebase'] != timer for cpu in adt):
        failures.append(f'ADT timebase {sorted({cpu["timebase"] for cpu in adt})}, live arch timer {timer}')
    psci = [node for node in root[1] if string(node[0].get('name', b'')) == 'psci']
    method = string(psci[0][0]['method']) if len(psci) == 1 and 'method' in psci[0][0] else None
    tablet_psci = live_psci(live)
    if len(adt) > 1 and (method not in ('smc', 'hvc') or method != tablet_psci):
        failures.append(f'ADT psci method {method}, live {tablet_psci}')
    return failures, {'adt': [{**cpu, 'reg': hex(cpu['reg'])} for cpu in adt],
                      'live': [{'reg': hex(cpu['reg']), 'capacity_dmips_mhz': cpu['capacity'], 'status': cpu['status']}
                               for cpu in tablet],
                      'live_timer_hz': timer, 'adt_psci': method, 'live_psci': tablet_psci}


def outside_failures(chosen, board):
    ranges = board.get('payload', {}).get('adt', {}).get('owned_memory_outside_ranges', 0)
    table, wanted = chosen.get('darwinboot-memory-outside'), bytes(16 * ranges) if ranges else None
    failures = []
    if table != wanted:
        failures.append(f'the ADT table for free memory outside the window is '
                        f'{"missing" if table is None else f"{len(table)} bytes, not all 0" if any(table) else len(table)}'
                        f', board.toml owned_memory_outside_ranges {ranges} takes '
                        f'{"none" if wanted is None else f"{len(wanted)} bytes of 0"}')
    if 'darwinboot-memory-outside-kept' in chosen:
        failures.append('the ADT keeps memory outside the window back, which board.toml does not ask for')
    return failures


def check(root, live, board, regions):
    chosen = adt_child(root, 'chosen')[0]
    failures = []

    dram_base = struct.unpack('<Q', chosen['dram-base'])[0]
    dram_size = struct.unpack('<Q', chosen['dram-size'])[0]
    wanted = board.get('payload', {}).get('adt', {}).get('owned_memory_size')
    if 'darwinboot-memory-size' in chosen:
        window = struct.unpack('<Q', chosen['darwinboot-memory-size'])[0]
    else:
        window = DEFAULT_WINDOW
    board_window = int(str(wanted), 0) if wanted else None
    adt_window = window if 'darwinboot-memory-size' in chosen else None
    if board_window != adt_window:
        failures.append(f'the ADT window {window:#x} is not board.toml owned_memory_size {wanted}')
    if not DEFAULT_WINDOW <= window <= min(WINDOW_MAX, dram_size) or window % WINDOW_STEP:
        failures.append(f'the DarwinBoot window {window:#x} is outside 256 MiB to 8 GiB in 2 MiB steps or the DRAM')
    failures += outside_failures(chosen, board)
    ctrr = chosen.get('kernel-ctrr-to-be-enabled')
    if ctrr != struct.pack('<I', 0):
        failures.append(f'/chosen kernel-ctrr-to-be-enabled is {ctrr.hex() if ctrr is not None else "missing"}, '
                        'where this SoC without CTRR needs a u32 0')
    high = next((r for r in regions if r.name == 'RAM_High'), None)
    ranges = memory_ranges(live)
    runs = contiguous_runs(ranges)
    if high is None or (high.base, high.size, high.kind) != (dram_base, dram_size, 'Conv'):
        failures.append(f'ADT DRAM {dram_base:#x}+{dram_size:#x} is not the conventional RAM_High of MemoryMapLib')
    if (dram_base, dram_size) not in runs:
        failures.append(f'ADT DRAM {dram_base:#x}+{dram_size:#x} is not one contiguous run of the live /memory ranges')
    elif (dram_base, dram_size) != max(runs, key=lambda run: run[1]):
        failures.append('ADT DRAM is not the largest contiguous run of the live /memory ranges')
    reserved = reserved_regions(live)
    if not reserved:
        raise SystemExit('the live /reserved-memory node has no region')
    dram = Region('dram', dram_base, dram_size, 'Conv')
    inside = [f'{r.name}@{r.base:#x}+{r.size:#x}' for r in reserved if r.overlaps(dram)]
    if inside:
        failures.append('live /reserved-memory regions inside the ADT DRAM: ' + ', '.join(inside))
    usable = [r for r in regions if r.hob == 'AddMem' and r.kind in WRITABLE]
    clashes = [f'{r.name} ({r.kind}) and {c.name}@{c.base:#x}' for r in usable for c in reserved if c.no_map and c.overlaps(r)]
    if clashes:
        failures.append('UniXNU memory over a live no-map region: ' + ', '.join(clashes))

    cpu_failures, cpus = cpu_check(root, live)
    failures += cpu_failures

    total = sum(size for _, size in ranges)
    return {
        'result': 'FAIL' if failures else 'PASS',
        'memory': {'adt_dram': [hex(dram_base), hex(dram_size)], 'ram_high': [hex(high.base), hex(high.size), high.kind] if high else None,
                   'darwinboot_window': hex(window), 'board_owned_memory_size': wanted,
                   'outside_ranges': len(chosen.get('darwinboot-memory-outside', b'')) // 16, 'live_ranges': len(ranges),
                   'live_total_bytes': total, 'live_total_gib': round(total / GIB, 2),
                   'live_runs_over_1gib': [[hex(b), hex(s)] for b, s in runs if s >= GIB],
                   'live_reserved_regions': len(reserved), 'live_no_map_regions': sum(1 for r in reserved if r.no_map),
                   'adt_dram_gib': round(dram_size / GIB, 2), 'window_gib': round(window / GIB, 2)},
        'chosen': {'kernel_ctrr_to_be_enabled': ctrr.hex() if ctrr is not None else None},
        'cpus': cpus,
        'failures': failures,
    }, chosen.get('unique-chip-id')


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-adt.py')
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--payload', type=Path, help='a payload FAT: the device tree of each xnu entry')
    source.add_argument('--adt', type=Path)
    parser.add_argument('--live-dts', required=True, type=Path, help='the tablet live device tree, decompiled')
    args = parser.parse_args()

    if args.adt:
        adts = [(args.adt.name, args.adt.read_bytes())]
    else:
        with tempfile.TemporaryDirectory(prefix='tb321fu-adt-', dir=args.payload.parent) as scratch:
            adts = payload_adts(args.payload, scratch)
    live = args.live_dts.read_text(errors='replace')
    board = tomllib.loads((DEVICE / 'board.toml').read_text())
    regions = board_regions(MEMORY_MAP)
    reports, marks = {}, set()
    for name, blob in adts:
        reports[name], chip = check(adt_node(blob)[0], live, board, regions)
        if chip and len(chip) == 8:
            seed = struct.unpack('<Q', chip)[0]
            marks |= {f'{seed:x}', f'{seed:016x}', str(seed), chip.hex()}
    result = 'FAIL' if any(report['result'] != 'PASS' for report in reports.values()) else 'PASS'
    text = json.dumps({'result': result, 'entries': reports}, indent=2)
    if any(mark in text.lower() for mark in marks if mark != '0'):
        raise SystemExit('FAIL: the report carries the unique-chip-id value and is withheld')
    print(text)
    return 1 if result != 'PASS' else 0


if __name__ == '__main__':
    sys.exit(main())
