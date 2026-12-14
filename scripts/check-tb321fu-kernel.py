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
           '_native_gop_handoff_call')
ABSENT = ('_native_ufs_rpmb_scsi', '_native_ufs_store_write_cached')
STRINGS = (b'owner Data: apfs_boot_util shim stage %d, status %d', b'/private/var/ngpu/bootshim\0',
           b'apfs-boot-shim\0')
KEY_STORE = (b'AppleKeyStore: service started on IOResources, user client %s\n', b'offline-key-events\0')
TRACE = (b'initproc-trace\0', b'crash-trace\0', b'%s: pid %d pc %#llx lr %#llx fp %#llx sp %#llx\n')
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
           b'tb321fu display: copy parts, flush %u ms release %u ms, copier tid %llu user %u system %u ms, '
           b'at the slots running %u set %u port %u other %u, at hand overs %u\n',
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
           b'tb321fu display: scheduler %.16s\n', b'tb321fu display: gic typer %08x, %u lines\n',
           b'tb321fu display: ipi spi %u, set %u group %u edge %u enabled %u, route %llx\n',
           b'tb321fu display: copier cpu %d, bound %d\n',
           b'tb321fu display: copier cpu %d not running, cpu_running %d',
           b'tb321fu display: ipi route %u, words %08x %08x\n')
USB = (b'tb321fu usb: %s%s at %llu s, %u events, %u setups, %llu bytes sent, %u pending, %llu dropped, '
       b'dsts 0x%08x, event count 0x%x, smmu not read beside storage\n',)
AES = (b'tb321fu aes: IOAESAccelerator registered',)
NET = (b'tb321fu net: Ethernet controller started, hardware address',)


def firmware_pin():
    spec = importlib.util.spec_from_file_location('tb321fu_payload',
                                                  Path(__file__).resolve().with_name('check-tb321fu-payload.py'))
    payload = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(payload)
    return (payload.GMU_FIRMWARE, 'kFirmware'), (payload.SQE_FIRMWARE, 'kSqe'), (payload.ZAP_FIRMWARE, 'kZap')


PINS = firmware_pin()
GPU_SOURCE = Path(__file__).resolve().parents[1] / 'package/gpu/Gpu.cpp'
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
       b'slow %u\n', b'tb321fu gpu: metal long jobs, %u %u %u %u %u %u %u %u\n',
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
       *(text.encode() + b'\0' for pin, _ in PINS for text in (pin[0], pin[3])))
LEVEL_WORDS, AB_SHARE, MAX_AB_VOTE, GPU_ROWS = {1: 0x097f0101, 8: 0x37550105, 11: 0x3fff0106}, 25, 0xfffe, 11
FILESET = ('com.apple.iokit.IOMobileGraphicsFamily', 'com.apple.iokit.IOSurface',
           'com.apple.iokit.IOCryptoAcceleratorFamily', 'com.apple.iokit.IONetworkingFamily',
           'com.apple.iokit.IOTimeSyncFamily')
FILESET_READ = 'com.apple.iokit.IOGraphicsFamily'
WINDOWS = ('OS', 'SystemOS', 'App')
CALLS = (('_load_init_program', '_sheng_boot_watchdog_policy'), ('_bsd_init', '_native_key_store_start'),
         ('_proc_prepareexit', '_native_initproc_trace'), ('_proc_prepareexit', '_native_crash_exit_trace'),
         (('_native_mobile_graphics_load_probe', '_bsd_init'), '_native_legacy_display_probe'),
         ('_bsd_autoconf', '_native_legacy_display_late_probe'),
         ('_native_legacy_display_probe', '_native_software_aes_load'),
         ('_native_legacy_display_probe', '__GLOBAL__sub_I_NativeAES.cpp'),
         ('_native_legacy_display_probe', '_native_ethernet_load'),
         ('_native_legacy_display_probe', '__GLOBAL__sub_I_Ethernet.cpp'),
         ('_native_legacy_display_probe', '__GLOBAL__sub_I_NativeGOPPresenter.cpp'),
         ('_native_legacy_display_late_probe', '_native_software_aes_start'),
         ('_native_legacy_display_late_probe', '_native_ethernet_start'),
         ('_native_legacy_display_late_probe', '_native_tb321fu_gpu_start'))
WINDOW = ('_native_legacy_display_probe', '__ZN11OSMetaClass10preModLoadEPKc', '__ZN11OSMetaClass11postModLoadEPv',
          ('_native_software_aes_load', '_native_ethernet_load'),
          ('__GLOBAL__sub_I_NativeAES.cpp', '__GLOBAL__sub_I_Ethernet.cpp',
           '__GLOBAL__sub_I_NativeGOPPresenter.cpp'))
BL, BL_MASK = 0x94000000, 0x3ffffff
USER_VA, USER_VA_BITS, BOOT_VA_BITS = '_pmap_user_va_bits', 47, 38
SYSCTL_VA, T0SZ_GLOBAL, T0SZ_USER, T0SZ_BOOT = '_virtual_address_size', '_gT0Sz', 17, 26
MOVZ_W, MOVZ_MASK, RETURNS = 0x52800000, 0xffe00000, (0xd65f03c0, 0xd65f0fff)
LOCKDOWN, LOCKDOWN_BASE = ('_sysctl__security_mac_lockdown_mode_state_public',
                          '_sysctl__security_mac_lockdown_mode_state')
OID_AUTO, CTLFLAG_RD, CTLTYPE, CTLTYPE_INT = -1, 0x80000000, 0xf, 2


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
            found[bytes(data[start:data.index(b'\0', start)]).decode(errors='replace')] = start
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


def pin_failures(source):
    return [f'{GPU_SOURCE.name} does not pin {pin[0]} at mode 0{pin[1]:o} and {pin[2]} bytes, the pin of '
            'check-tb321fu-payload.py' for pin, prefix in PINS
            if f'{prefix}Mode = 0{pin[1]:o}, {prefix}Bytes = {pin[2]};' not in source]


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


def failures(data, table, key, headers):
    found = [f'{name} is not defined in the kernel' for name in DEFINED if name not in table]
    found += [f'{name} is in the kernel' for name in ABSENT if name in table]
    found += [f'{name} is in the kernel' for name in sorted(table) if name.startswith('_boot_reset_')]
    found += [f'the string {text!r} is not in the kernel'
              for text in STRINGS + KEY_STORE + TRACE + DISPLAY + USB + AES + NET + GPU if text not in data]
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
    source = GPU_SOURCE.read_text()
    levels, rows, bandwidth_words = level_words(source)
    found = failures(data, table, key, headers) + pin_failures(source) + levels
    if found:
        raise SystemExit(f'{args.kernel}:\n' + '\n'.join(found))
    for pin, prefix in PINS:
        if not pin_failures(source.replace(f'{prefix}Bytes = {pin[2]};', f'{prefix}Bytes = {pin[2] + 1};')):
            raise SystemExit(f'the check takes a {GPU_SOURCE.name} with another size of {pin[0]} than the pin')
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
    *_, at = lockdown_oid(data, table)
    for byte, flip, prefix, what in ((7, 0x80, f'{LOCKDOWN} is OID', 'is not read only'),
                                     (8, 0x01, f'{LOCKDOWN} has arg1', 'points elsewhere')):
        data[at + byte] ^= flip
        red = failures(data, table, key, headers)
        data[at + byte] ^= flip
        if not any(line.startswith(prefix) for line in red):
            raise SystemExit(f'the check takes a kernel whose {LOCKDOWN} {what}')
    for name in FILESET:
        at = fileset_entries(data)[name]
        data[at] ^= 0x20
        red = failures(data, table, key, headers)
        data[at] ^= 0x20
        if f'the kernel collection holds no {name}' not in red:
            raise SystemExit(f'the check takes a kernel collection without {name}')
    for text in STRINGS + KEY_STORE + TRACE + DISPLAY + USB + AES + NET + GPU:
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
    print(f'{USER_VA}: returns {USER_VA_BITS}, the user TTBR0 range; a return of {BOOT_VA_BITS} refused')
    print(f'{SYSCTL_VA}: machdep.virtual_address_size reports {USER_VA_BITS}; {BOOT_VA_BITS} refused')
    print(f'{T0SZ_GLOBAL}: {T0SZ_USER}; {T0SZ_BOOT} refused')
    number, kind, arg1, _ = lockdown_oid(data, table)
    print(f'{LOCKDOWN}: OID {number} kind {kind:#x}, a read only int, arg1 {arg1:#x} as {LOCKDOWN_BASE}; the kind '
          'without CTLFLAG_RD and a changed arg1 refused')
    print('apfs_boot_util shim: ' + ', '.join(repr(text) for text in STRINGS) +
          ' in the kernel; each with a changed byte refused')
    print('AppleKeyStore: ' + ', '.join(repr(text) for text in KEY_STORE) +
          ' in the kernel; each with a changed byte refused')
    print('initproc and crash traces: ' + ', '.join(repr(text) for text in TRACE) +
          ' in the kernel; each with a changed byte refused')
    print('display: ' + ', '.join(repr(text) for text in DISPLAY) + ' in the kernel; each with a changed byte refused')
    print('usb console: ' + ', '.join(repr(text) for text in USB) + ' in the kernel; each with a changed byte refused')
    print('software AES: ' + ', '.join(repr(text) for text in AES) + ' in the kernel; each with a changed byte refused')
    print('en0: ' + ', '.join(repr(text) for text in NET) + ' in the kernel; each with a changed byte refused')
    print('gpu: ' + ', '.join(repr(text) for text in GPU) + ' in the kernel; each with a changed byte refused')
    for pin, _ in PINS:
        print(f'gpu pin: {pin[0]} mode 0{pin[1]:o}, {pin[2]} bytes, sha256 {pin[3][:16]} in check-tb321fu-payload.py, '
              f'{GPU_SOURCE.name} and the kernel; another size in {GPU_SOURCE.name} refused')
    print(f'gpu levels: {GPU_SOURCE.name} rows 1 to {GPU_ROWS} give the bandwidth words ' +
          ' '.join(f'{bandwidth_words[row]:08x}' for row in sorted(bandwidth_words)) + '; rows ' +
          ', '.join(str(row) for row in LEVEL_WORDS) + ' as pinned; each row with another peak refused')
    entries = fileset_entries(data)
    print(f'kernel collection: {len(entries)} fileset entries, ' + ', '.join(FILESET) + ' among them, each with a '
          f'changed byte refused; {FILESET_READ} {"present" if FILESET_READ in entries else "absent"}')
    print('PASS')


if __name__ == '__main__':
    main()
