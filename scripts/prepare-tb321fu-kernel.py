#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import contextlib
import hashlib
import io
import json
import os
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
import tomllib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tb321fu_symbols import kernel_symbols

DEVICE = Path(__file__).resolve().parents[1]
SUBTYPES = {'arm64': 0, 'arm64e': 2}
RESET_DELAY_MAX = 20
BLOCK = 1 << 20


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def kernel_line(unixnu, board, extra):
    local = unixnu / 'unixnu.local.toml'
    if local.is_file():
        names = {item.split('=', 1)[0] for item in extra}
        local_args = tomllib.loads(local.read_text()).get('build', {}).get('kernel_args', [])
        extra = [item for item in local_args if item.split('=', 1)[0] not in names] + extra
    names = {item.split('=', 1)[0] for item in extra}
    return ' '.join(extra + [item for item in board['payload'].get('kernel_args', []) if item.split('=', 1)[0] not in names])


def profile(unixnu, board):
    return tomllib.loads((unixnu / 'profiles/os' / board['board']['os_profile'] / 'profile.toml').read_text())['os']


def check_kernel(kernel, arch):
    if len(kernel) < 32:
        raise SystemExit(f'{len(kernel)} bytes is no kernel')
    magic, cpu, subtype, kind = struct.unpack_from('<4I', kernel)
    if (magic, cpu, subtype & 0xff, kind) != (0xfeedfacf, 0x100000c, SUBTYPES[arch], 12):
        raise SystemExit(f'not an {arch} kernel collection (magic {magic:#x}, cpu {cpu:#x}, '
                         f'subtype {subtype:#x}, filetype {kind}): the probe and the seal take the plain kernel')


def probe(unixnu, uefi, kernel, options):
    script = runpy.run_path(str(unixnu / 'scripts/patch-xnu-entry-probe.py'))
    main = script['main']
    if 'kernel_symbols' not in main.__globals__:
        raise SystemExit('patch-xnu-entry-probe.py has no kernel_symbols to replace: the probe changed at this UniXNU pin')
    main.__globals__['kernel_symbols'] = kernel_symbols
    argv, sys.argv = sys.argv, ['patch-xnu-entry-probe.py', str(kernel), *options]
    environ = os.environ.get('UNIXNU_UEFI')
    os.environ['UNIXNU_UEFI'] = str(uefi)
    output = io.StringIO()
    try:
        with contextlib.redirect_stdout(output):
            main()
    finally:
        sys.argv = argv
        if environ is None:
            os.environ.pop('UNIXNU_UEFI')
        else:
            os.environ['UNIXNU_UEFI'] = environ
    return output.getvalue().strip()


def reset_delay(value):
    seconds = int(value)
    if not 0 < seconds <= RESET_DELAY_MAX:
        raise argparse.ArgumentTypeError(f'1 to {RESET_DELAY_MAX} s, well before the 30 s watchdog bite')
    return seconds


def main():
    parser = argparse.ArgumentParser(prog='prepare-tb321fu-kernel.py')
    parser.add_argument('kernel', type=Path, help='the plain kernel.macho of a package run')
    parser.add_argument('out', type=Path, help='the DBKLZMA1 kernel for the payload')
    parser.add_argument('--unixnu', required=True, type=Path)
    parser.add_argument('--uefi', required=True, type=Path)
    parser.add_argument('--kernel-arg', action='append', default=[], help='as unixnu build payload --kernel-arg')
    parser.add_argument('--no-bars', action='store_true', help='leave the entry probe out, so the kernel paints no bar')
    parser.add_argument('--reset-delay', type=reset_delay, help='a PSCI reset this many seconds after the MMU is on; none without it')
    parser.add_argument('--plain-out', type=Path, help='also keep the probed and sealed kernel.macho here')
    args = parser.parse_args()
    if args.no_bars and args.reset_delay:
        parser.error('--reset-delay is part of the entry probe, which --no-bars leaves out')

    report_path = args.out.with_name(args.out.name + '.json')
    outputs = [args.out, report_path] + ([args.plain_out] if args.plain_out else [])
    if len({path.resolve() for path in outputs + [args.kernel]}) != len(outputs) + 1:
        raise SystemExit('the input kernel and each output need their own path')
    for path in outputs:
        path.unlink(missing_ok=True)
    original = args.kernel.read_bytes()
    input_sha256 = hashlib.sha256(original).hexdigest()
    board = tomllib.loads((DEVICE / 'board.toml').read_text())
    if board['payload'].get('install'):
        raise SystemExit('board.toml [payload.install] adds confirm_args to the sealed line; this script does not take them')
    os_profile = profile(args.unixnu, board)
    check_kernel(original, os_profile['arch'])
    line = kernel_line(args.unixnu, board, args.kernel_arg)
    options = (['--no-bars'] if args.no_bars else ['--reset-delay', str(args.reset_delay)] if args.reset_delay else
               ['--no-reset'])

    with tempfile.TemporaryDirectory(prefix='tb321fu-kernel-', dir=args.out.parent) as scratch:
        work = Path(scratch) / 'kernel.macho'
        work.write_bytes(original)
        patched = 'left out' if args.no_bars else probe(args.unixnu, args.uefi, work, options)
        probed = work.read_bytes()
        if probed == original and not args.no_bars:
            raise SystemExit('the entry probe changed no byte of the kernel')
        changed = sum(sum(1 for a, b in zip(original[at:at + BLOCK], probed[at:at + BLOCK]) if a != b)
                      for at in range(0, len(original), BLOCK) if original[at:at + BLOCK] != probed[at:at + BLOCK])
        env = dict(os.environ, UNIXNU_XNU_ARCH=os_profile['arch'], UNIXNU_IOS_VERSION=os_profile['ios_version'])
        sealed = subprocess.run(['python3', str(args.unixnu / 'scripts/seal-source-crypto-kernel.py'), str(work),
                                 f'--kernel-args={line}'], cwd=args.unixnu / 'scripts', env=env, capture_output=True, text=True)
        if sealed.returncode != 0:
            raise SystemExit(f'the crypto seal failed ({sealed.returncode}): {(sealed.stderr or sealed.stdout).strip()}')
        seal = json.loads(work.with_name(work.name + '.crypto-hmac.json').read_text())
        if seal['kernel_sha256'] != sha256(work):
            raise SystemExit('the seal report is not of the sealed kernel')
        packed_path = Path(scratch) / 'kernel.lzma'
        packed = subprocess.run(['python3', str(DEVICE / 'scripts/pack-tb321fu-kernel.py'), str(work), str(packed_path)],
                                capture_output=True, text=True)
        if packed.returncode != 0:
            raise SystemExit(f'pack-tb321fu-kernel.py failed ({packed.returncode}): {packed.stderr.strip()}')
        lzma = json.loads(packed.stdout)
        if lzma['expanded_sha256'] != seal['kernel_sha256'] or lzma['lzma_sha256'] != sha256(packed_path):
            raise SystemExit('the LZMA kernel does not expand to the sealed kernel')
        report = {'input': str(args.kernel), 'input_sha256': input_sha256, 'kernel_args': line,
                  'probe': options, 'probe_result': patched, 'probe_bytes_changed': changed,
                  'sealed_sha256': seal['kernel_sha256'], 'seal_hmac_sha256': seal['hmac_sha256'],
                  'seal_static_if_sites': seal['static_if_sites_prepatched'], 'lzma': str(args.out),
                  'lzma_sha256': lzma['lzma_sha256'], 'lzma_bytes': lzma['lzma_bytes'],
                  'expanded_sha256': lzma['expanded_sha256'], 'hardware_tested': False}
        if args.plain_out:
            shutil.copyfile(work, args.plain_out)
        shutil.move(packed_path, args.out)
    report_path.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
