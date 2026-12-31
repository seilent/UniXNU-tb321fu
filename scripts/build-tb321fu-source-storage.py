#!/usr/bin/env python3
# Copyright (c) 2026, UniXNU contributors. All rights reserved.
# SPDX-License-Identifier: BSD-2-Clause-Patent
import argparse
import hashlib
import importlib.util
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tomllib
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ALLOWED = {
    '0001-tb321fu-mmio-single-access.patch': {'NativeUfs.cpp': {'lines': ((92, 100),)}},
    '0002-tb321fu-host-checks.patch': {'NativeUfs.cpp': {'lines': ((180, 222), (995, 1012))},
                                       'RootQueue.h': {'after': (2,)}},
    '0003-tb321fu-probe-readout.patch': {'NativeUfs.cpp': {'lines': ((824, 859), (2167, 2216))}},
    '0004-tb321fu-host-lock-busy.patch': {'RootCommands.h': {'lines': ((240, 257), (266, 274), (282, 341))}},
    '0005-tb321fu-touch-stream.patch': {'NativeUfs.cpp': {'lines': ((988, 988), (1040, 1040), (1346, 1346))}},
    '0006-tb321fu-touch-translate.patch': {'NativeUfs.cpp': {'lines': ((1077, 1084),), 'after': (40,)},
                                           'SmmuTakeover.h': {'after': (127,)},
                                           'on': ('0005-tb321fu-touch-stream.patch',),
                                           'alone': {'NativeUfs.cpp': {'lines': ((990, 1006), (1066, 1097),
                                                                                 (1139, 1146), (1408, 1408)),
                                                                       'after': (40,)},
                                                     'SmmuTakeover.h': {'after': (127,)}}},
    '0007-tb321fu-internal-disk.patch': {'NativeUfs.cpp': {'after': (6, 1848)}},
    '0008-tb321fu-wifi-stream.patch': {'NativeUfs.cpp': {'after': (987, 1039, 1345)},
                                       'SmmuTakeover.h': {'after': (127,)},
                                       'on': ('0005-tb321fu-touch-stream.patch', '0006-tb321fu-touch-translate.patch'),
                                       'alone': {'NativeUfs.cpp': {'after': (998, 1171, 1480)},
                                                 'SmmuTakeover.h': {'after': (274,)}}},
}
LOCK = '0004-tb321fu-host-lock-busy.patch'
FIXTURES = (('allowlist-layout.patch', 'RootLayout.h:'), ('allowlist-stop-queue.patch', 'RootQueue.h:18:'),
            ('allowlist-store-write.patch', 'NativeUfs.cpp:1328:'),
            ('allowlist-host-window.patch', 'RootCommands.h:278:'))
INTERNAL = (b'Protocol Characteristics', b'Physical Interconnect Location', b'Internal')
ACCESSORS = {'__ZL6read32mm': 'ldr', '__ZL7write32mmj': 'str'}
KIT_CALLS = ('_ArmSmmu4KBuild', '_ArmSmmu4KEncodeContext', '_ArmSmmu4KValidateContextReadback')
DEFINED = ('_native_source_storage_start', '_native_ufs_source_create', '_verified_root_key',
           '_native_ram_block_volume_seed', '_sheng_boot_watchdog_policy', '_boot_log_start',
           '_native_key_store_start', '_native_aks_device_id', '_native_keyevents_allocate', '_native_initproc_trace')
EVENTS_INIT = '__GLOBAL__sub_I_NativeKeyStoreEvents.cpp'
ABSENT = ('_native_ufs_rpmb_scsi', '_native_ufs_store_write_cached')
SHENG_CASES = ('SmmuTakeover', 'TransferPoll')
COUNT_PARTS = ('BitCommit does not call persist::commitCounted between its lock and unlock of bitLock',
               'directReadWrite names native_data_persist_present', 'directReadWrite names native_data_persist_writes',
               'the non-direct path does not publish present by a release store after its add',
               'PersistCount.h does not add the writes relaxed before its release store of present',
               'BootLog.c does not load present with acquire, then the writes, before the D row, and print both')
COUNT_LOCK, COUNT_UNLOCK = '      IOLockLock(disk->bitLock);\n', '      IOLockUnlock(disk->bitLock);\n'
COUNT_CALL = ('      const bool ok = persist::commitCounted(disk->overlay, store, index, count, '
              '&native_data_persist_writes,\n' + ' ' * 45 + '&native_data_persist_present);\n')
COUNT_LOADS = ('    const uint64_t pres = __atomic_load_n(&native_data_persist_present, __ATOMIC_ACQUIRE);\n',
               '    const uint64_t wr = __atomic_load_n(&native_data_persist_writes, __ATOMIC_RELAXED);\n')
HOST = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-g']
WINDOWS = (('OS', 'UNIXNU_ROOT_OS'), ('SystemOS', 'UNIXNU_ROOT_SYSTEMOS'), ('App', 'UNIXNU_ROOT_APP'))
MACRO = 'OSDefineMetaClassAndAbstractStructors(IOBlockStorageDevice,IOService)'
NOTICE = ('/* Changed by UniXNU-tb321fu on 2026-12-08: the metaclass registers as UniXNUBlockStorageDevice below '
          'the loaded IOStorageFamily class. */\n')
REGISTRATION = '''
extern "C" const OSMetaClass *native_source_storage_parent(void);
OSDefineMetaClassWithInit(IOBlockStorageDevice, IOService, )
IOBlockStorageDevice::MetaClass::MetaClass()
    : OSMetaClass("UniXNUBlockStorageDevice", native_source_storage_parent(), sizeof(IOBlockStorageDevice)) {}
OSDefineAbstractStructors(IOBlockStorageDevice, IOService)
OSDefineOperatorMethods(IOBlockStorageDevice)
'''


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


def series(folder, allowed=None):
    names = [line.strip() for line in (folder / 'series').read_text().splitlines()
             if line.strip() and not line.startswith('#')]
    unnamed = [name for name in names if allowed is not None and name not in allowed]
    if unnamed:
        raise SystemExit(f'patches/ufs/series: {", ".join(unnamed)} not named in the patch allowlist')
    return [folder / name for name in names]


def ram_block(unixnu, patches, out):
    if out.exists():
        shutil.rmtree(out)
    shutil.copytree(unixnu / 'drivers/RamBlock', out, ignore=shutil.ignore_patterns('Test', '.git'))
    subprocess.run(['git', 'init', '-q', str(out)], check=True)
    for patch in patches:
        subprocess.run(['git', '-C', str(out), 'apply', str(patch)], check=True)
    return out / 'NativeRamBlock.cpp'


def store_stop_failures(text):
    attach = text[text.find('  void attachStore() {'):text.find('  bool available() const')]
    direct = text[text.find('IOReturn NativeRamBlock::directReadWrite('):]
    direct = direct[:direct.find('\n}\n')]
    error = direct[direct.find('  if (storeError) {'):]
    error = error[:error.find('\n  }\n')]
    failures = [] if text.count('persist::storeStop(') == 2 else [f'{text.count("persist::storeStop(")} store stops, not 2']
    if 'persist::storeStop(mode, native_data_persist_state)' not in attach[attach.rfind('native_data_persist_gpt_after'):]:
        failures.append('attachStore does not stop at its end')
    if 'if (storeError) {' not in direct or 'persist::storeStop(storeMode, 5)' not in error:
        failures.append('directReadWrite does not stop on a store error')
    return failures


def store_count_failures(text, count, log):
    commit = text[text.find('  struct BitCommit {'):]
    commit = commit[:commit.find('\n  };\n')]
    direct = text[text.find('IOReturn NativeRamBlock::directReadWrite('):]
    direct = direct[:direct.find('\n}\n')]
    plain = text[text.find('  if(!direct && write && actual==bytes'):]
    plain = plain[:plain.find('  if(write)__atomic_fetch_add(&native_ram_block_writes')]
    add = plain.find('__atomic_fetch_add(&native_data_persist_writes,n,__ATOMIC_RELAXED);')
    store = plain.find('__atomic_store_n(&native_data_persist_present,overlay.present,__ATOMIC_RELEASE);')
    added = count.find('__atomic_fetch_add(writes, count, __ATOMIC_RELAXED);')
    stored = count.find('__atomic_store_n(present, ov.present, __ATOMIC_RELEASE);')
    compose = log[log.find('static size_t compose('):]
    compose = compose[:compose.find('\n}\n')]
    acquire = compose.find('__atomic_load_n(&native_data_persist_present, __ATOMIC_ACQUIRE)')
    relaxed = compose.find('__atomic_load_n(&native_data_persist_writes, __ATOMIC_RELAXED)')
    row = compose.find('snprintf(row, sizeof row, "D st=')
    arguments = compose[row:compose.find(');', row)] if row >= 0 else ''
    held = (COUNT_LOCK + COUNT_CALL + COUNT_UNLOCK in commit, 'native_data_persist_present' not in direct,
            'native_data_persist_writes' not in direct,
            0 <= add < store and 'native_data_persist_present=' not in plain, 0 <= added < stored,
            0 <= acquire < relaxed < row and '(unsigned long long)pres' in arguments and
            '(unsigned long long)wr' in arguments)
    return [part for part, good in zip(COUNT_PARTS, held) if not good]


def stage(refer, commit, out, patches, base=()):
    subprocess.run(['git', '-C', str(refer), 'cat-file', '-e', f'{commit}^{{commit}}'], check=True)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    tree = subprocess.run(['git', '-C', str(refer), 'archive', commit], check=True, stdout=subprocess.PIPE).stdout
    subprocess.run(['tar', '-x', '-C', str(out)], input=tree, check=True)
    git = ['git', '-C', str(out), '-c', 'user.name=tb321fu', '-c', 'user.email=tb321fu@localhost']
    subprocess.run(['git', 'init', '-q', str(out)], check=True)
    subprocess.run(git + ['add', '-A'], check=True)
    subprocess.run(git + ['commit', '-q', '-m', commit], check=True)
    for patch in base:
        subprocess.run(git + ['apply', str(patch)], check=True)
        subprocess.run(git + ['add', '-A'], check=True)
        subprocess.run(git + ['commit', '-q', '-m', patch.name], check=True)
    for patch in patches:
        subprocess.run(git + ['apply', str(patch)], check=True)
    subprocess.run(git + ['add', '-A'], check=True)
    return subprocess.run(git + ['diff', '--cached', '-U0', 'HEAD'], check=True, text=True,
                          stdout=subprocess.PIPE).stdout


def files(directory):
    return {str(path.relative_to(directory)): sha(path) for path in sorted(directory.rglob('*'))
            if path.is_file() and '.git' not in path.relative_to(directory).parts}


def every_patch():
    union = {}
    for allowed in ALLOWED.values():
        for name, spans in allowed.items():
            if name in ('on', 'alone'):
                continue
            for kind, values in spans.items():
                union.setdefault(name, {}).setdefault(kind, ())
                union[name][kind] += values
    return union


def allowlist_failures(diff, allowed):
    failures, name, old, hunk = [], None, 0, False
    for line in diff.splitlines():
        if line.startswith('diff --git '):
            name, hunk = line.split(' b/', 1)[1], False
            if name not in allowed:
                failures.append(f'{name}: no patch of the allowlist changes it')
            continue
        header = re.match(r'@@ -(\d+)(?:,(\d+))? \+\d+(?:,\d+)? @@', line)
        if header:
            old, hunk = int(header.group(1)) + (header.group(2) == '0'), True
            continue
        if not hunk or name not in allowed or not line or line[0] not in ' +-':
            continue
        if line[0] == ' ':
            old += 1
            continue
        lines, after, at = allowed[name].get('lines', ()), allowed[name].get('after', ()), old
        if line[0] == '-':
            inside = any(start <= at <= end for start, end in lines)
            old += 1
        else:
            inside = any(start <= at <= end + 1 for start, end in lines) or at - 1 in after
        if not inside:
            failures.append(f'{name}:{at}: {line[:60]!r} is outside the allowlist')
    return failures


def accessor_failures(objdump, obj):
    text = subprocess.run([objdump, '-d', '--no-show-raw-insn', '--no-leading-addr',
                           '--disassemble-symbols=' + ','.join(ACCESSORS), str(obj)],
                          check=True, text=True, stdout=subprocess.PIPE).stdout
    bodies, current = {}, None
    for line in text.splitlines():
        label = re.fullmatch(r'(?:[0-9a-f]+ )?<?([\w.$]+)>?:', line.strip())
        if label:
            current = label.group(1)
            bodies[current] = []
        elif current and line.strip():
            bodies[current].append(' '.join(line.split(';')[0].split()))
    failures = []
    for symbol, wanted in ACCESSORS.items():
        body = bodies.get(symbol)
        if not body:
            failures.append(f'{symbol}: not in {obj.name}')
            continue
        memory = [instruction for instruction in body if re.match(r'(ld|st)\w*\s', instruction)]
        if len(memory) != 1:
            failures.append(f'{symbol}: {len(memory)} memory accesses {memory}, not one')
        for instruction in memory:
            if not re.fullmatch(rf'{wanted} w(?:[12]?\d|30), \[x(?:[12]?\d|30), x(?:[12]?\d|30)\]', instruction):
                failures.append(f'{symbol}: {instruction!r} is not one {wanted} of a w register at a register '
                                'offset with no writeback')
    return failures


def call_failures(objdump, obj):
    rows = [line.split() for line in subprocess.run([objdump, '-t', str(obj)], check=True, text=True,
                                                    stdout=subprocess.PIPE).stdout.splitlines()]
    undefined = {row[-1] for row in rows if len(row) >= 3 and '*UND*' in row}
    defined = {row[-1] for row in rows if len(row) >= 3 and '*UND*' not in row}
    return ([f'{name}: not referenced by {obj.name}' for name in KIT_CALLS if name not in undefined] +
            [f'{name}: defined in {obj.name}, not taken from the kit' for name in KIT_CALLS if name in defined])


def internal_failures(content, name):
    return [f'{name} does not hold the text {text.decode()!r}' for text in INTERNAL
            if not re.search(rb'(?<![ -~])' + text + rb'\0', content)]


def symbol_failures(nm, archive):
    rows = [line.split() for line in subprocess.run([nm, '-P', str(archive)], check=True, text=True,
                                                     stdout=subprocess.PIPE).stdout.splitlines()]
    symbols = [(row[0], row[1]) for row in rows if len(row) >= 2 and not row[0].endswith(':')]
    defined = {name for name, kind in symbols if kind not in 'Uvw'}
    every = {name for name, _ in symbols}
    failures = [f'{name} is not defined in the archive' for name in DEFINED if name not in defined]
    failures += [f'{name} is in the archive' for name in ABSENT if name in every]
    failures += [f'{name} is in the archive' for name in sorted(every) if name.startswith('_boot_reset_')]
    if '_PE_builtin_boot_args' in defined:
        failures.append('_PE_builtin_boot_args is defined in the archive')
    return failures


def init_failures(nm, objdump, obj):
    sections = subprocess.run([objdump, '--section-headers', str(obj)], check=True, text=True,
                              stdout=subprocess.PIPE).stdout
    rows = [line.split() for line in subprocess.run([nm, '-P', str(obj)], check=True, text=True,
                                                     stdout=subprocess.PIPE).stdout.splitlines()]
    failures = [f'{obj.name} runs an initializer at kernel start'] if '__mod_init_func' in sections else []
    if not any(len(row) >= 2 and row[0] == EVENTS_INIT and row[1] == 'T' for row in rows):
        failures.append(f'{EVENTS_INIT} is no global function of {obj.name}')
    return failures


def host(command, log, env):
    result = subprocess.run(command, env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=120)
    log.write_text(result.stdout)
    if result.returncode:
        raise SystemExit(f'{command[0]} {Path(command[-1]).name}: rc {result.returncode}\n{result.stdout[-4000:]}')
    return result.stdout


def host_cases(staged, unlocked, device, out, ram, kit, xnu):
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, PATH='/usr/bin:' + os.environ.get('PATH', ''))
    openssl = subprocess.run(['brew', '--prefix', 'openssl@3'], check=True, text=True,
                             stdout=subprocess.PIPE).stdout.strip()
    passed = [host([sys.executable, str(staged / 'tests/check_root_path_host.py'), '--output', str(out / 'root-path'),
                    '--openssl-prefix', openssl], out / 'root-path.log', env)]
    cases = [(staged / f'tests/{name}.cpp', [], []) for name in SHENG_CASES]
    cases += [(device / 'scripts/ufs-cases/TakeoverCheck.cpp', ['-I', str(staged)], []),
              (device / 'scripts/ufs-cases/StorageGate.cpp', ['-I', str(device / 'package')], []),
              (device / 'scripts/ufs-cases/BootLogOpen.cpp', ['-I', str(device / 'package')], []),
              (device / 'scripts/ufs-cases/PictureRecord.cpp', ['-I', str(device / 'package')], []),
              (device / 'scripts/ufs-cases/PanelWords.cpp', ['-I', str(device / 'package')], []),
              (device / 'scripts/ufs-cases/TourScript.cpp', ['-I', str(device / 'package')],
               [str(device / f'package/tour/{name}.txt')
                for name in ('tour', 'kept', 'restart', 'shutdown', 'wide', 'safari', 'load')]),
              (device / 'scripts/ufs-cases/TouchRecovery.cpp', ['-I', str(device / 'package/touch')], []),
              (device / 'scripts/ufs-cases/TouchPace.cpp', ['-I', str(device / 'package')], []),
              (device / 'scripts/ufs-cases/AvoidedCores.cpp', ['-iquote', str(xnu)], []),
              (device / 'scripts/ufs-cases/Hold.cpp', ['-iquote', str(xnu)], []),
              (device / 'scripts/ufs-cases/WifiWords.cpp', ['-I', str(device / 'package/wifi')], []),
              (device / 'scripts/ufs-cases/WifiKeys.cpp', ['-I', str(device / 'package/wifi')], []),
              (device / 'scripts/ufs-cases/PcieWords.cpp', ['-I', str(device / 'package/wifi')], []),
              (device / 'scripts/ufs-cases/DmaWords.cpp', ['-I', str(device / 'package/wifi')], []),
              (device / 'scripts/ufs-cases/WindowPool.cpp', ['-I', str(device / 'package/wifi/bsd')], []),
              (device / 'scripts/ufs-cases/Frames.cpp', ['-I', str(device / 'package/network')], []),
              (device / 'scripts/ufs-cases/WifiStream.cpp',
               ['-I', str(staged), '-I', str(kit), '-I', str(device / 'package/wifi')], []),
              (device / 'scripts/ufs-cases/MemoryTest.cpp', ['-iquote', str(xnu)], []),
              (device / 'scripts/ufs-cases/OwnedPage.cpp', ['-I', str(device / 'package/gpu')], []),
              (device / 'scripts/ufs-cases/Rtc.cpp', ['-I', str(device / 'package')], []),
              (device / 'scripts/ufs-cases/PowerKey.cpp', ['-I', str(device / 'package')], []),
              (device / 'scripts/ufs-cases/PersistStop.cpp', ['-I', str(ram)], []),
              (device / 'scripts/ufs-cases/PersistCount.cpp', ['-I', str(ram)], []),
              (device / 'scripts/ufs-cases/PersistReset.cpp', ['-I', str(ram)], []),
              (device / 'scripts/ufs-cases/SmmuPlan.cpp', ['-I', str(staged)],
               [str(device / 'scripts/ufs-cases/smmu-5a-smmu.txt')]),
              (device / 'scripts/ufs-cases/SmmuTranslate.cpp', ['-I', str(staged), '-I', str(kit)], []),
              (device / 'scripts/ufs-cases/HostLock.cpp', ['-I', str(staged)], [])]
    for source, includes, arguments in cases:
        binary = out / source.stem
        host(['xcrun', 'clang++', *HOST, *includes, str(source), '-o', str(binary)], out / f'{source.stem}.build.log',
             env)
        passed.append(host([str(binary), *arguments], out / f'{source.stem}.log', env))
    lock = device / 'scripts/ufs-cases/HostLock.cpp'
    binary = out / 'HostLockUnlocked'
    host(['xcrun', 'clang++', *HOST, '-I', str(unlocked), str(lock), '-o', str(binary)],
         out / 'HostLockUnlocked.build.log', env)
    result = subprocess.run([str(binary)], env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=120)
    (out / 'HostLockUnlocked.log').write_text(result.stdout)
    if result.returncode == 0:
        raise SystemExit(f'HostLock.cpp passes against patches/ufs without {LOCK}')
    passed.append(f'PASS: host lock: the case fails against patches/ufs without {LOCK}, rc {result.returncode}')
    literal = re.search(r'constexpr uint32_t kProbeDmaBytes = (\d+);', (staged / 'NativeUfs.cpp').read_text())
    if not literal:
        raise SystemExit('NativeUfs.cpp: probe 7 names no kProbeDmaBytes')
    for value, compiles in ((int(literal.group(1)), True), (int(literal.group(1)) + 4096, False)):
        case = out / f'ProbeDma{value}.cpp'
        case.write_text('#include <cstdint>\nnamespace {\n#include "RootTransportLayout.h"\n}\n'
                        f'static_assert(kDmaBytes == {value}, "probe 7 allocates the root path DMA size");\n')
        result = subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsyntax-only', '-I', str(staged), str(case)],
                                env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if (result.returncode == 0) != compiles:
            raise SystemExit(f'probe 7 DMA size case {value}: rc {result.returncode}, expected '
                             f'{"a compile" if compiles else "a refusal"}\n{result.stdout[-2000:]}')
        passed.append(f'probe 7 DMA size {value}: {"equal to kDmaBytes" if compiles else "refused"}')
    return [line for text in passed for line in text.splitlines() if line.startswith('PASS') or 'DMA size' in line]


def policy_failures(policies, expected):
    failures, headers, keys = [], [], set()
    for name, (digest, identity) in expected.items():
        key = (policies / name / 'trusted-key.bin').read_bytes()
        header = (policies / name / 'manifest.header.bin').read_bytes()
        verification = json.loads((policies / name / 'verification.json').read_text())
        if (len(key) != 395 or not verification.get('real_c_signature_and_block_verification') or
                verification.get('image_sha256') != digest or verification.get('volume_uuid') != identity.upper()):
            failures.append(f'{name}: {policies / name} is no complete verification of the profile image')
        if len(header) != 544 or header[56:88].hex() != digest:
            failures.append(f'{name}: manifest.header.bin does not sign the profile image')
        if header[40:56] != uuid.UUID(identity).bytes:
            failures.append(f'{name}: manifest.header.bin names volume {uuid.UUID(bytes=header[40:56])}, not the '
                            f'profile\'s {identity}')
        block, size, count = struct.unpack('<QQQ', header[16:40])
        if (size != verification.get('image_bytes') or block * count != size or
                verification.get('blocks_verified') != count):
            failures.append(f'{name}: manifest.header.bin covers {count} blocks of {block} bytes, {size} bytes, not '
                            f'the {verification.get("image_bytes")} bytes the C check verified')
        if header[120:152] != hashlib.sha256(key).digest():
            failures.append(f'{name}: trusted-key.bin is not the anchor manifest.header.bin signs')
        keys.add(key)
        headers.append(header)
    if len(keys) != 1:
        failures.append(f'{policies}: the windows carry {len(keys)} anchors, not one')
    return failures, headers, keys.pop() if len(keys) == 1 else None


def anchor_text(key):
    return '#include <stdint.h>\nconst uint8_t verified_root_key[395] = {' + ','.join(str(b) for b in key) + '};\n'


def anchor_failures(text, headers):
    found = re.search(r'verified_root_key\[395\] = \{([0-9,]+)\};', text)
    key = bytes(int(value) for value in found.group(1).split(',')) if found else b''
    if len(key) != 395:
        return [f'the kernel anchor holds {len(key)} bytes, not 395']
    return [f'policy {index}: signs anchor {header[120:152].hex()[:16]}, the kernel links '
            f'{hashlib.sha256(key).hexdigest()[:16]}' for index, header in enumerate(headers)
            if header[120:152] != hashlib.sha256(key).digest()]


def policy_bundle(headers, out):
    cursor = 32 + 16 * len(headers)
    table = bytearray()
    for header in headers:
        table += struct.pack('<QQ', cursor, len(header))
        cursor += len(header)
    (out / 'root-policies.bin').write_bytes(struct.pack('<8sQQQ', b'VROOTB01', 1, len(headers), cursor) + table +
                                            b''.join(headers))


def main():
    parser = argparse.ArgumentParser(prog='build-tb321fu-source-storage.py')
    parser.add_argument('--tree', type=Path, default=ROOT)
    parser.add_argument('--device', type=Path, default=os.environ.get('UNIXNU_DEVICE'))
    parser.add_argument('--unixnu', type=Path)
    args = parser.parse_args()
    if not args.device:
        parser.error('UNIXNU_DEVICE is not set; run through unixnu build kernel')
    tree, device = args.tree.resolve(), Path(args.device).resolve()
    unixnu = (args.unixnu or (tree / 'components.toml').resolve().parent).resolve()
    if not (unixnu / 'kits/VerifiedRoot/include/verified_root.h').is_file():
        parser.error(f'{unixnu} is no UniXNU checkout with kits/VerifiedRoot: pass --unixnu')
    build_id = os.environ.get('UNIXNU_IPSW_BUILD')
    storage_commit = os.environ.get('UNIXNU_IOSTORAGEFAMILY_COMMIT')
    if not build_id or not storage_commit:
        parser.error('UNIXNU_IPSW_BUILD and UNIXNU_IOSTORAGEFAMILY_COMMIT are not set; run through unixnu build kernel')
    if os.environ.get('UNIXNU_XNU_ARCH') != 'arm64e' or os.environ.get('UNIXNU_XNU_TARGET') != 'macosx':
        parser.error('this archive is for the arm64e kernel of the macOS profile')
    build = helper('source_compile', tree / 'scripts/build-sheng-source-drivers.py')
    headers = helper('source_headers', tree / 'scripts/prepare-storage-headers.py')
    target = helper('source_target', tree / 'scripts/kernel_target.py')
    pin = next(source['commit'] for source in tomllib.loads((device / 'feeds.toml').read_text())['source']
               if source['name'] == 'ShengUfsPort')
    refer = tree / 'refer/ShengUfsPort'
    out = tree / 'build/tb321fu-source-storage'
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    patches = series(device / 'patches/ufs', ALLOWED)
    for patch in patches:
        allowed = ALLOWED[patch.name]
        base = [patch.with_name(name) for name in allowed.get('on', ())]
        failures = allowlist_failures(stage(refer, pin, out / 'alone', [patch], base), allowed.get('alone', allowed))
        if failures:
            raise SystemExit(f'{patch.name} leaves its own ranges:\n' + '\n'.join(failures))
    stage(refer, pin, out / 'alone', [])
    staged = out / 'ShengUfs'
    diff = stage(refer, pin, staged, patches)
    failures = allowlist_failures(diff, every_patch())
    if failures:
        raise SystemExit('patches/ufs leave the allowlist:\n' + '\n'.join(failures))
    for fixture, where in FIXTURES:
        path = device / 'scripts/ufs-cases' / fixture
        subprocess.run(['git', '-C', str(out / 'alone'), 'apply', '--check', str(path)], check=True)
        red = allowlist_failures(diff + path.read_text(), every_patch())
        if not any(failure.startswith(where) for failure in red):
            raise SystemExit(f'the allowlist takes the fixture {fixture}: {red}')
    shutil.rmtree(out / 'alone')
    unlocked = out / 'unlocked'
    stage(refer, pin, unlocked, [patch for patch in patches if patch.name != LOCK])
    checks = []

    def passed(text):
        checks.append(text)
        print(text, flush=True)

    passed(f'allowlist: each of {len(patches)} patches inside its own ranges, the series inside them all, the '
           'RootLayout.h:108, RootQueue.h hostStopQueue, NativeUfs.cpp:1328 store write and RootCommands.h:278 '
           'hostInWindow fixtures refused')
    ram_patches = series(device / 'patches/ramblock')
    ram = ram_block(unixnu, ram_patches, out / 'RamBlock')
    unpatched = ram_block(unixnu, [], out / 'RamBlockPin')
    text = ram.read_text()
    failures = store_stop_failures(text)
    stop = '    if (const char *stop = persist::storeStop(storeMode, 5))\n'
    moved = text.replace(stop, '', 1).replace('  void persistFailed() {', '  void persistFailed() {\n' + stop + '      ;', 1)
    if failures or len(store_stop_failures(unpatched.read_text())) != 3 or not store_stop_failures(moved):
        raise SystemExit(f'NativeRamBlock.cpp store stops: {failures or "the pin or a stop outside directReadWrite passes"}')
    passed('ramblock: patches/ramblock stops the boot at the end of attachStore and in directReadWrite on a store '
           'error; the pin and a stop moved out of directReadWrite refused')
    counted = (ram.parent / 'PersistCount.h').read_text()
    pin_count = unpatched.with_name('PersistCount.h')
    bootlog = (device / 'package/BootLog.c').read_text()
    outside = text.replace(COUNT_LOCK + COUNT_CALL + COUNT_UNLOCK, COUNT_LOCK + COUNT_UNLOCK + COUNT_CALL, 1)
    crossed = text.replace(COUNT_CALL, COUNT_CALL.replace('&native_data_persist_writes', '&@').replace(
        '&native_data_persist_present', '&native_data_persist_writes').replace('&@', '&native_data_persist_present'), 1)
    relaxed = counted.replace('__ATOMIC_RELEASE', '__ATOMIC_RELAXED')
    plain = (device / 'scripts/ufs-cases/bootlog-plain-loads.txt').read_text()
    swapped = bootlog.replace(COUNT_LOADS[0] + COUNT_LOADS[1], COUNT_LOADS[1] + COUNT_LOADS[0], 1)
    globals_row = bootlog.replace('(unsigned long long)pres,', '(unsigned long long)native_data_persist_present,', 1)
    reds = ((unpatched.read_text(), pin_count.read_text() if pin_count.is_file() else '', bootlog, COUNT_PARTS[:5]),
            (outside, counted, bootlog, COUNT_PARTS[:1]), (crossed, counted, bootlog, COUNT_PARTS[:1]),
            (text, relaxed, bootlog, COUNT_PARTS[4:5]), (text, counted, plain, COUNT_PARTS[5:]),
            (text, counted, swapped, COUNT_PARTS[5:]), (text, counted, globals_row, COUNT_PARTS[5:]))
    failures = store_count_failures(text, counted, bootlog)
    if failures or any(store_count_failures(*red) != list(parts) for *red, parts in reds):
        raise SystemExit(f'NativeRamBlock.cpp store counts: {failures or "a red passes or fails another part"}')
    passed('ramblock: patches/ramblock counts each store commit\'s pages and publishes present under bitLock, a '
           'release store after the add, and BootLog loads present with acquire before the writes; the pin, a commit '
           'counted outside bitLock, a relaxed publication and BootLog\'s plain or swapped loads refused')
    for line in host_cases(staged, unlocked, device, out / 'host', ram.parent,
                           unixnu / 'kits/ArmSmmu4K', tree / '.cache/xnu-work/osfmk'):
        passed(line)
    shutil.rmtree(unlocked)
    header_report = headers.prepare((tree / 'refer/IOStorageFamily').resolve(), storage_commit, out / 'headers')
    expected = {}
    for name, prefix in WINDOWS:
        digest, identity = os.environ.get(prefix + '_SHA256'), os.environ.get(prefix + '_UUID')
        if not digest or not identity:
            parser.error(f'the OS profile has no [root] {name.lower()}_image_sha256 and {name.lower()}_volume_uuid')
        expected[name] = (digest, identity)
    failures, headers, key = policy_failures(device / 'scripts/policies' / build_id, expected)
    if failures:
        raise SystemExit('scripts/policies:\n' + '\n'.join(failures))
    policy_bundle(headers, out)
    anchor = out / 'RootAnchor.c'
    anchor.write_text(anchor_text(key))
    failures = anchor_failures(anchor.read_text(), headers)
    other = bytearray(key)
    other[-4] ^= 1
    if failures or not anchor_failures(anchor_text(bytes(other)), headers):
        raise SystemExit(f'the kernel anchor and the policy headers: {failures or "a changed anchor passes"}')
    passed(f'anchor: the kernel links the anchor all {len(headers)} headers sign, sha256 '
                  f'{hashlib.sha256(key).hexdigest()[:16]}; a changed anchor refused')
    base = out / 'IOBlockStorageDevice.cpp'
    original = (tree / 'refer/IOStorageFamily/IOBlockStorageDevice.cpp').read_text()
    end = original.index(' */\n') + len(' */\n')
    if original.count(MACRO) != 1 or '@APPLE_LICENSE_HEADER_END@' not in original[:end]:
        parser.error('the pinned IOBlockStorageDevice.cpp changed its license header or registration macro')
    base.write_text(original[:end] + NOTICE + original[end:].replace(MACRO, REGISTRATION))
    macos = out / 'macos-target.h'
    macos.write_text('#include <TargetConditionals.h>\n#undef TARGET_OS_OSX\n#define TARGET_OS_OSX 1\n')
    obj = tree / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
    cpp = json.loads((obj / 'iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))
    c = json.loads((obj / 'osfmk/DEVELOPMENT/startup.o.json').read_text().strip().rstrip(','))
    bsd = json.loads((obj / 'bsd/DEVELOPMENT/kern_exec.o.json').read_text().strip().rstrip(','))
    includes = ['-I', str(out / 'headers/include'), '-I', str(unixnu / 'kits/VerifiedRoot/include'),
                '-I', str(unixnu / 'drivers/VirtioMmioBlock'), '-I', str(tree / '.cache/xnu-work/osfmk'),
                '-I', str(unixnu / 'kits/ArmSmmu4K')]
    flags = ['-DNATIVE_UFS_SOURCE_API=1', '-DNATIVE_VERIFIED_BLOCK=1', '-DNATIVE_VERIFIED_BLOCK_MULTI_POLICY=1',
             '-DNATIVE_VERIFIED_POLICY_HANDOFF=1', '-include', str(macos)]
    sources = [base, staged / 'NativeUfs.cpp', ram, unpatched, device / 'package/SourceStorage.cpp',
               device / 'package/SourceRootPolicies.cpp', device / 'package/SourceRootBinding.cpp',
               device / 'package/BootWatchdogPolicy.c', device / 'package/BootLog.c', device / 'package/KeyStore.cpp',
               device / 'package/InitprocTrace.c', device / 'package/KeptClock.c', device / 'package/PowerKey.c',
               device / 'package/Beat.c', device / 'package/CallTrace.c',
               unixnu / 'kits/VerifiedRoot/src/verified_root.c',
               unixnu / 'kits/VerifiedRoot/adapters/xnu_crypto.c', anchor]
    objcopy, objdump, nm = tool('llvm-objcopy'), tool('llvm-objdump'), tool('llvm-nm')
    objects, inputs = [], {}
    for source in sources:
        bsd_file = source.name in ('BootWatchdogPolicy.c', 'InitprocTrace.c', 'KeptClock.c', 'Beat.c', 'CallTrace.c')
        record = (bsd if bsd_file else c) if source.suffix == '.c' else cpp
        output = out / ((source.parent.name if source == unpatched else '') + source.stem + '.o')
        command = build.compile_command(record, source, output, includes, flags)
        if source == base:
            command.append('-Wno-error')
        result = subprocess.run(command, cwd=record['directory'], text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT)
        (out / (output.stem + '.command.json')).write_text(json.dumps(command, indent=2) + '\n')
        (out / (output.stem + '.log')).write_text(result.stdout)
        if result.returncode:
            raise SystemExit(result.stdout[-6000:])
        target.check_object(output.read_bytes(), source.name)
        if source == unpatched:
            if '_native_ufs_store_write_cached is in the archive' not in symbol_failures(nm, output):
                raise SystemExit('the symbol check takes NativeRamBlock.cpp without patches/ramblock')
            if len(internal_failures(output.read_bytes(), output.name)) != len(INTERNAL):
                raise SystemExit('the internal disk check takes NativeRamBlock.cpp without patches/ramblock')
            passed('ramblock: NativeRamBlock.cpp without patches/ramblock imports _native_ufs_store_write_cached and '
                   'is refused, and holds no text of an internal disk; the patched one writes the store through')
            continue
        if source.name == 'NativeUfs.cpp':
            failures = accessor_failures(objdump, output)
            if failures:
                raise SystemExit('NativeUfs.cpp register accessors:\n' + '\n'.join(failures))
            for fixture in ('accessor-postindex', 'accessor-wzr'):
                fixed = out / f'{fixture}.o'
                subprocess.run(['xcrun', 'clang', '-target', target.TRIPLE, '-c',
                                str(device / f'scripts/ufs-cases/{fixture}.s'), '-o', str(fixed)], check=True)
                if not accessor_failures(objdump, fixed):
                    raise SystemExit(f'the accessor check takes the {fixture} fixture')
            passed('accessors: one ldr and one str at a register offset, '
                          'the post-index and wzr fixtures refused')
            failures = call_failures(objdump, output)
            if failures:
                raise SystemExit('NativeUfs.cpp kit calls:\n' + '\n'.join(failures))
            fixed = out / 'kit-calls-missing.o'
            subprocess.run(['xcrun', 'clang', '-target', target.TRIPLE, '-c',
                            str(device / 'scripts/ufs-cases/kit-calls-missing.s'), '-o', str(fixed)], check=True)
            if call_failures(objdump, fixed) != [f'{KIT_CALLS[2]}: not referenced by {fixed.name}']:
                raise SystemExit('the kit call check takes the kit-calls-missing fixture')
            passed('kit calls: NativeUfs.o references ' + ', '.join(KIT_CALLS) + ' and defines none of them, '
                   'the kit-calls-missing fixture refused')
        if source.name in ('NativeUfs.cpp', 'NativeRamBlock.cpp'):
            content = output.read_bytes()
            failures = internal_failures(content, output.name)
            external = re.sub(rb'(?<![ -~])Internal\0', b'External\0', content)
            if failures or len(internal_failures(external, output.name)) != 1:
                raise SystemExit(f'internal disk: {failures or "a disk marked External passes"}')
            passed(f'internal disk: {output.name} holds the three texts of an internal disk, the same object with '
                   'External refused')
        if source.name in ('IOBlockStorageDevice.cpp', 'NativeUfs.cpp', 'NativeRamBlock.cpp'):
            late = output.with_suffix('.late.o')
            subprocess.run([objcopy, '--remove-section=__DATA,__mod_init_func',
                            f'--globalize-symbol=__GLOBAL__sub_I_{source.name}', output, late], check=True)
            output = late
        objects.append(output)
        inputs[str(source)] = sha(source)
    events_source = tree / 'drivers/AppleKeyStoreState/NativeKeyStoreEvents.cpp'
    events = tree / 'build/apple-key-store-state/NativeKeyStoreEvents.o'
    if not events.is_file():
        raise SystemExit(f'{events} is missing: component:AppleKeyStoreState builds it before this recipe')
    late = out / 'NativeKeyStoreEvents.late.o'
    subprocess.run([objcopy, '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={EVENTS_INIT}', events,
                    late], check=True)
    failures = init_failures(nm, objdump, late)
    if failures or not init_failures(nm, objdump, events):
        raise SystemExit(f'NativeKeyStoreEvents.o: {failures or "the object as built passes"}')
    passed('keystore: NativeKeyStoreEvents.o registers AppleKeyStore only through native_key_store_start; '
           'the object as built, with its initializer at kernel start, refused')
    objects.append(late)
    inputs[str(events_source)] = sha(events_source)
    inputs[str(events)] = sha(events)
    staged_files = files(staged)
    if inputs[str(staged / 'NativeUfs.cpp')] != staged_files['NativeUfs.cpp']:
        raise SystemExit('the compiled NativeUfs.cpp is not the staged one')
    archive = out / 'libTb321fuSourceStorage.a'
    subprocess.run(['xcrun', 'ar', 'rcs', archive, *objects], check=True)
    failures = symbol_failures(nm, archive)
    if failures:
        raise SystemExit('libTb321fuSourceStorage.a:\n' + '\n'.join(failures))
    passed('symbols: ' + ', '.join(DEFINED) + ' defined; ' + ', '.join(ABSENT) +
                  ', _boot_reset_* and a defined _PE_builtin_boot_args absent')
    stage(refer, pin, out / 'recheck', patches)
    again = files(out / 'recheck')
    changed = sorted(name for name in set(staged_files) | set(again) if staged_files.get(name) != again.get(name))
    if changed:
        raise SystemExit('a second export of the pin with patches/ufs differs from what was compiled: ' +
                         ', '.join(changed))
    shutil.rmtree(out / 'recheck')
    passed(f'export: a second export of {pin[:8]} with patches/ufs equals the stage NativeUfs.cpp was compiled from')
    report = dict(archive=str(archive), archive_sha256=sha(archive), ufs_commit=pin,
                  patches={patch.name: sha(patch) for patch in patches + ram_patches}, stage_sha256=staged_files,
                  sources=inputs,
                  headers=header_report, target=target.TRIPLE, policy_bundle_sha256=sha(out / 'root-policies.bin'),
                  trusted_key_sha256=hashlib.sha256(key).hexdigest(), checks=checks)
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(archive)


if __name__ == '__main__':
    main()
