#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tb321fu_maps import Region, contiguous_runs, dtc, memory_ranges, reserved_regions, stock_regions

STOCK_DISPLAY = ('Display_Demura', 'Display_Reserved')
CLUSTERS = [('cpu0', 'E'), ('cpu1', 'E'), ('cpu2', 'P'), ('cpu3', 'P'), ('cpu4', 'P'), ('cpu5', 'P'), ('cpu6', 'P'), ('cpu7', 'P')]


def cell_pair(value):
    return f'0x{value >> 32:x} 0x{value & 0xffffffff:x}'


def node_name(region):
    return region.name.lower().replace('_', '-')


def main():
    parser = argparse.ArgumentParser(prog='gen-board-dts.py')
    parser.add_argument('--board-dtb', required=True, type=Path)
    parser.add_argument('--live-dts', required=True, type=Path)
    parser.add_argument('--xbl-config', required=True, type=Path)
    args = parser.parse_args()

    reserved = [r for r in reserved_regions(dtc(args.board_dtb).decode()) if r.no_map]
    for region in stock_regions(args.xbl_config):
        if region.name in STOCK_DISPLAY and not any(region.overlaps(r) for r in reserved):
            reserved.append(Region(node_name(region), region.base, region.size, 'Reserv'))
    reserved.sort(key=lambda r: r.base)

    base, size = max(contiguous_runs(memory_ranges(args.live_dts.read_text(errors='replace'))), key=lambda run: run[1])

    lines = ['// SPDX-License-Identifier: BSD-3-Clause', '/*', ' * Copyright (c) 2023, Linaro Limited', ' */', '',
             '/dts-v1/;', '/include/ "sm8650.dtsi"', '', '/ {',
             '\tmodel = "Lenovo Legion Y700 (2025)";',
             '\tcompatible = "lenovo,tb321fu", "qcom,sm8650";', '',
             f'\tmemory@{base:x} {{', '\t\tdevice_type = "memory";',
             f'\t\treg = <{cell_pair(base)} {cell_pair(size)}>;', '\t};', '',
             '\treserved-memory {', '\t\t#address-cells = <2>;', '\t\t#size-cells = <2>;', '\t\tranges;', '']
    for region in reserved:
        lines.append(f'\t\t{region.name}@{region.base:x} {{ reg = <{cell_pair(region.base)} {cell_pair(region.size)}>; no-map; }};')
    lines += ['\t};', '};', '']
    for label, cluster in CLUSTERS:
        lines.append(f'&{label} {{ unixnu,cluster-type = "{cluster}"; }};')
    sys.stdout.write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
