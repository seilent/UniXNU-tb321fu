#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
import os
import re
import sys
import tomllib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tb321fu_maps import WRITABLE, board_regions, compile_dts, memory_ranges, reserved_regions, stock_regions

DEVICE = Path(os.environ.get('UNIXNU_DEVICE') or Path(__file__).resolve().parents[1])
PACKAGE = DEVICE / 'firmware/overlay/Platforms/Lenovo/tb321fuPkg'
CONFIG = DEVICE / 'firmware/overlay/Resources/Configs/tb321fu.toml'
STOCK_ONLY = {'NOMAP', 'DDR', 'IMEM'}
BOARD_ONLY = {'FD_Reserved', 'RAM_High'}
FD_SPLIT = ('FD_Reserved', 'UEFI_FD', 'UEFI_FD_Reserved')
ABL_KERNEL_BASE = 0xA8000000
ABL_KERNEL_LOAD = 0xA8080000
ABL_REGION = 0x5600000


def pcd(dsc, name):
    match = re.search(r'\.' + name + r'\|(0x[0-9A-Fa-f]+)', dsc)
    if not match:
        raise SystemExit(f'{name} missing from the board DSC')
    return int(match.group(1), 16)


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-memory-map.py')
    parser.add_argument('--xbl-config', type=Path, default=DEVICE / '.cache/firmware/xbl_config_a')
    parser.add_argument('--soc-dts', type=Path, default=os.environ.get('TB321FU_SOC_DTS'))
    record = os.environ.get('TB321FU_RECORD')
    parser.add_argument('--record', type=Path, default=Path(record) / 'memory-map.json' if record else None)
    args = parser.parse_args()
    if args.soc_dts is None or not (Path(args.soc_dts) / 'sm8650.dtsi').is_file():
        raise SystemExit('the sm8650 SoC dts directory is needed: --soc-dts or TB321FU_SOC_DTS')

    failures = []
    board = board_regions(PACKAGE / 'Library/MemoryMapLib/MemoryMapLib.c')
    named = {r.name: r for r in board}
    if len(named) != len(board):
        failures.append('duplicate region name in MemoryMapLib.c')
    if len(board) > 128:
        failures.append(f'{len(board)} regions, Silicium takes 128')
    for index, left in enumerate(board):
        if left.size == 0:
            failures.append(f'{left.name} is empty')
        for right in board[index + 1:]:
            if left.overlaps(right):
                failures.append(f'{left.name} overlaps {right.name}')

    stock = {r.name: r for r in stock_regions(args.xbl_config)}
    for name, region in named.items():
        if name in BOARD_ONLY or name in FD_SPLIT:
            continue
        reference = stock.get(name)
        if reference is None:
            failures.append(f'{name} is not in the stock map')
        elif (region.base, region.size, region.kind) != (reference.base, reference.size, reference.kind):
            failures.append(f'{name} {region.base:#x}+{region.size:#x} {region.kind}, stock {reference.base:#x}+{reference.size:#x} {reference.kind}')
    for name in sorted(set(stock) - set(named) - STOCK_ONLY):
        failures.append(f'stock region {name} missing from MemoryMapLib.c')
    split = [named[name] for name in FD_SPLIT]
    stock_fd = (stock['UEFI_FD'].base, stock['UEFI_FD_Reserved'].end)
    if (split[0].base, split[-1].end) != stock_fd or any(a.end != b.base for a, b in zip(split, split[1:])):
        failures.append('FD_Reserved, UEFI_FD and UEFI_FD_Reserved do not tile the stock UEFI_FD and UEFI_FD_Reserved')
    if any(named[name].kind != 'BsData' for name in FD_SPLIT):
        failures.append('the FD regions are not BsData')

    config = tomllib.loads(CONFIG.read_text())['uefi_fd']
    fd = named['UEFI_FD']
    if (config['base'], config['size']) != (fd.base, fd.size):
        failures.append(f'FD {config["base"]:#x}+{config["size"]:#x} differs from UEFI_FD {fd.base:#x}+{fd.size:#x}')
    kernel = named['Kernel']
    if fd.end > ABL_KERNEL_BASE:
        failures.append('the FD reaches the ABL kernel region')
    if kernel.kind != 'Reserv' or not (kernel.base <= ABL_KERNEL_BASE and ABL_KERNEL_BASE + ABL_REGION <= kernel.end):
        failures.append('Kernel does not reserve the ABL load region')
    if not (kernel.base <= ABL_KERNEL_LOAD < kernel.end):
        failures.append('the ABL kernel load address is outside Kernel')

    dsc = (PACKAGE / 'tb321fu.dsc').read_text()
    stack = named['UEFI_Stack']
    if (pcd(dsc, 'PcdCPUCoresStackBase'), pcd(dsc, 'PcdCPUCorePrimaryStackSize')) != (stack.base, stack.size):
        failures.append('the stack PCDs differ from UEFI_Stack')

    dts = compile_dts(DEVICE / 'dts/tb321fu.dts', [Path(args.soc_dts)])
    carveouts = [r for r in reserved_regions(dts) if r.no_map]
    for region in board:
        if region.hob != 'AddMem' or region.kind not in WRITABLE:
            continue
        for carveout in carveouts:
            if region.overlaps(carveout):
                failures.append(f'{region.name} ({region.kind}) overlaps the carveout {carveout.name}@{carveout.base:x}')
    splash = [c for c in carveouts if c.name == 'splash-region']
    display = named['Display_Reserved']
    if len(splash) != 1 or (splash[0].base, splash[0].size) != (display.base, display.size):
        failures.append('Display_Reserved differs from the DTS splash-region')
    memory = memory_ranges(dts)
    high = named['RAM_High']
    if memory != [(high.base, high.size)] or high.kind != 'Conv':
        failures.append(f'the DTS memory node {[(hex(b), hex(s)) for b, s in memory]} is not RAM_High')

    result = {'result': 'FAIL' if failures else 'PASS', 'regions': len(board), 'carveouts': len(carveouts),
              'fd': [hex(fd.base), hex(fd.size)], 'ram_high': [hex(high.base), hex(high.size)], 'failures': failures}
    if args.record:
        args.record.write_text(json.dumps(result, indent=2) + '\n')
    for failure in failures:
        print(f'memory map: {failure}', file=sys.stderr)
    print(f'memory map: {result["result"]}, {len(board)} regions, {len(carveouts)} DTS carveouts, FD {fd.base:#x}+{fd.size:#x}')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
