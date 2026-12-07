# Copyright (c) 2026, UniXNU contributors. All rights reserved.
# SPDX-License-Identifier: BSD-2-Clause-Patent
import subprocess

HEX = set('0123456789abcdef')
KERNEL_SYMBOLS = 'Symbols for com.apple.kernel:'


def kernel_symbols(kernel):
    table, section = {}, None
    for line in subprocess.run(['llvm-nm', '-n', str(kernel)], capture_output=True, text=True, check=True).stdout.splitlines():
        if line.startswith('Symbols for '):
            section = line.strip()
            continue
        parts = line.split()
        if section == KERNEL_SYMBOLS and len(parts) == 3 and set(parts[0]) <= HEX:
            table.setdefault(int(parts[0], 16), parts[2])
    if not table:
        raise SystemExit(f'llvm-nm lists no {KERNEL_SYMBOLS} section in {kernel}')
    return table
