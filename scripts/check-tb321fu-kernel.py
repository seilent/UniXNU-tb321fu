#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import shutil
import struct
import subprocess
from pathlib import Path

DEFINED = ('_native_source_storage_start', '_native_ufs_source_create', '_verified_root_key',
           '_native_ufs_store_open', '_native_source_root_policies_load', '_native_ram_block_volume_seed',
           '_native_owner_root_authenticated_opens', '_sheng_boot_watchdog_policy', '_boot_log_start')
ABSENT = ('_native_ufs_rpmb_scsi', '_native_ufs_store_write_cached')
WINDOWS = ('OS', 'SystemOS', 'App')
CALLER, CALLEE = '_load_init_program', '_sheng_boot_watchdog_policy'
USER_VA, USER_VA_BITS = '_pmap_user_va_bits', 47
MOVZ_W0, RETURNS = 0x52800000, (0xd65f03c0, 0xd65f0fff)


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


def user_va_bits(data, table):
    rows = table.get(USER_VA, [])
    if len(rows) != 1:
        return None, None
    at = offset(data, rows[0][0], 16)
    for index in range(0, 16, 4):
        word = struct.unpack_from('<I', data, at + index)[0]
        if word & 0xffe0001f == MOVZ_W0:
            return (word >> 5) & 0xffff, at + index
        if word in RETURNS:
            break
    return None, None


def policies(directory):
    keys = {(directory / name / 'trusted-key.bin').read_bytes() for name in WINDOWS}
    if len(keys) != 1:
        raise SystemExit(f'{directory}: the windows carry {len(keys)} anchors, not one')
    return keys.pop(), {name: (directory / name / 'manifest.header.bin').read_bytes() for name in WINDOWS}


def failures(data, table, key, headers):
    found = [f'{name} is not defined in the kernel' for name in DEFINED if name not in table]
    found += [f'{name} is in the kernel' for name in ABSENT if name in table]
    found += [f'{name} is in the kernel' for name in sorted(table) if name.startswith('_boot_reset_')]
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
    sites = call_sites(data, table, CALLER, CALLEE)
    if sites is None:
        found.append(f'{CALLER} and {CALLEE} are not one definition each')
    elif not sites:
        found.append(f'{CALLER} makes no call to {CALLEE}')
    bits, _ = user_va_bits(data, table)
    if bits != USER_VA_BITS:
        found.append(f'{USER_VA} returns {bits}, not the {USER_VA_BITS} bit user range of sheng-user-va-47bit.patch')
    return found


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-kernel.py')
    parser.add_argument('kernel', type=Path)
    parser.add_argument('--policies', type=Path, required=True)
    args = parser.parse_args()
    data = bytearray(args.kernel.read_bytes())
    table = symbols(args.kernel)
    key, headers = policies(args.policies)
    found = failures(data, table, key, headers)
    if found:
        raise SystemExit(f'{args.kernel}:\n' + '\n'.join(found))
    for name, flip in (('_verified_root_key', 1), ('_PE_builtin_boot_args', 0x20)):
        at = offset(data, table[name][0][0], 1)
        data[at] ^= flip
        red = failures(data, table, key, headers)
        data[at] ^= flip
        if not red:
            raise SystemExit(f'the check takes a kernel with a changed {name}')
    _, at = user_va_bits(data, table)
    word = struct.unpack_from('<I', data, at)[0]
    struct.pack_into('<I', data, at, MOVZ_W0 | 38 << 5)
    red = failures(data, table, key, headers)
    struct.pack_into('<I', data, at, word)
    if not any(line.startswith(f'{USER_VA} returns 38') for line in red):
        raise SystemExit(f'the check takes a kernel whose {USER_VA} returns 38')
    for at in call_sites(data, table, CALLER, CALLEE):
        struct.pack_into('<I', data, at, struct.unpack_from('<I', data, at)[0] + 1)
    red = failures(data, table, key, headers)
    if f'{CALLER} makes no call to {CALLEE}' not in red:
        raise SystemExit(f'the check takes a kernel whose {CALLER} calls past {CALLEE}')
    print('symbols: ' + ', '.join(DEFINED) + ' defined; ' + ', '.join(ABSENT) + ' and _boot_reset_* absent')
    print('_PE_builtin_boot_args: the one weak default, an empty string, so the kernel carries no built in arguments; '
          'a changed first byte refused')
    print(f'anchor: the kernel links trusted-key.bin, sha256 {hashlib.sha256(key).hexdigest()[:16]}, which all '
          f'{len(headers)} headers sign; a changed byte refused')
    print(f'{CALLER}: calls {CALLEE}; a call moved by one instruction refused')
    print(f'{USER_VA}: returns {USER_VA_BITS}, the user TTBR0 range; a return of 38 refused')
    print('PASS')


if __name__ == '__main__':
    main()
