#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tomllib
from pathlib import Path

DEVICE = Path(__file__).resolve().parents[1]
DEFCONFIG = 'tb321fu_macos_defconfig'
OUTPUTS = ('SILICIUM_UEFI.fd', 'firmware.json', 'fv-modules.json', 'fv-modules.txt', 'build-guard.json', 'memory-map.json')
DEPLOYED = ('Platforms/Lenovo/tb321fuPkg/', 'Resources/Configs/tb321fu.toml', 'Build/')


def git(path, *args):
    return subprocess.run(['git', '-C', str(path), *args], check=True, capture_output=True, text=True).stdout


def pinned_and_clean(path, commit, allowed):
    if git(path, 'rev-parse', 'HEAD').strip() != commit:
        raise SystemExit(f'{path} is not at the pin {commit}')
    dirty = [line for line in git(path, 'status', '--porcelain', '--ignore-submodules=none').splitlines()
             if not any(line[3:].startswith(prefix) for prefix in allowed)]
    if dirty:
        raise SystemExit(f'{path} has changes outside the deployed overlay: ' + '; '.join(dirty))


def main():
    parser = argparse.ArgumentParser(prog='build-tb321fu-firmware.py')
    parser.add_argument('--unixnu', required=True, type=Path)
    parser.add_argument('--uefi', required=True, type=Path)
    parser.add_argument('--record', required=True, type=Path)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--target', default='DEBUG', choices=('DEBUG', 'RELEASE'))
    parser.add_argument('-j', '--jobs', type=int, default=os.cpu_count())
    args = parser.parse_args()
    if args.target != 'DEBUG':
        raise SystemExit(f'{args.target} compiles out the dead man log: build DEBUG')

    pins = tomllib.loads((DEVICE / 'upstream.toml').read_text())
    pinned_and_clean(args.unixnu, pins['unixnu']['commit'], ('out/',))
    pinned_and_clean(args.uefi, pins['uefi']['commit'], DEPLOYED)
    if not (DEVICE / 'local.toml').is_file():
        raise SystemExit(f'{DEVICE / "local.toml"} missing: copy local.toml.example and point edk2 at the Mu_Basecore checkout')
    if not os.environ.get('CLANG_BIN'):
        raise SystemExit('CLANG_BIN must name a directory with clang, lld-link, llvm-lib and llvm-rc')

    args.record.mkdir(parents=True, exist_ok=True)
    for name in OUTPUTS:
        (args.record / name).unlink(missing_ok=True)

    board = tomllib.loads((DEVICE / 'board.toml').read_text())
    profile = board['board']['os_profile']
    if (args.uefi / DEPLOYED[0]).exists():
        shutil.rmtree(args.uefi / DEPLOYED[0])
    (args.uefi / DEPLOYED[1]).unlink(missing_ok=True)
    shutil.copytree(DEVICE / 'firmware/overlay', args.uefi, dirs_exist_ok=True)

    driver = [sys.executable, str(args.unixnu / 'unixnu')]
    common = ['-D', str(DEVICE), '--os', profile]
    subprocess.run(driver + ['fetch', 'sm8650', 'XnuPrelink'] + common, check=True, cwd=args.unixnu)
    subprocess.run(driver + ['defconfig', DEFCONFIG] + common, check=True, cwd=args.unixnu)
    status = json.loads(subprocess.run(driver + ['status', '--json'] + common, check=True, cwd=args.unixnu,
                                       capture_output=True, text=True).stdout)
    edk2 = next(m['path'] for m in status['modules'] if m['kind'] == 'refer' and m['name'] == 'edk2')
    if not Path(edk2).resolve().is_relative_to(args.uefi.resolve()):
        raise SystemExit(f'edk2 at {edk2} is outside {args.uefi}: the uefi pin covers only its own Mu_Basecore')
    env = dict(os.environ, TB321FU_SOC_DTS=str(Path(status['profiles']['soc']) / 'dts'), TB321FU_EDK2=edk2,
               TB321FU_RECORD=str(args.record.resolve()))
    subprocess.run(driver + ['build', 'firmware', '--uefi', str(args.uefi), '--target', args.target, '-j', str(args.jobs)] + common,
                   check=True, cwd=args.unixnu, env=env)

    work = Path(status['output'])
    fd = args.uefi / board['firmware']['fd'].format(target=args.target)
    build = fd.parent.parent / 'AARCH64'
    with open(args.record / 'fv-modules.txt', 'w') as listing:
        subprocess.run([sys.executable, str(DEVICE / 'scripts/check-tb321fu-fv.py'), str(fd), '--device', str(DEVICE),
                        '--uefi', str(args.uefi), '--tree', str(work / 'tree'), '--build', str(build),
                        '--record', str(args.record / 'fv-modules.json')], check=True, env=env, stdout=listing)
    shutil.copy2(fd, args.record / 'SILICIUM_UEFI.fd')
    for log in (work / 'logs').glob('*.log'):
        shutil.copy2(log, args.record / log.name)
    report = {'fd': str(fd), 'fd_bytes': fd.stat().st_size, 'fd_sha256': hashlib.sha256(fd.read_bytes()).hexdigest(),
              'target': args.target, 'unixnu': pins['unixnu']['commit'], 'uefi': pins['uefi']['commit'],
              'device': args.revision, 'soc_dts': env['TB321FU_SOC_DTS'], 'edk2': edk2, 'output': str(work)}
    (args.record / 'firmware.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
