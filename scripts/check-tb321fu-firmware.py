#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import filecmp
import json
import os
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tb321fu_guard import REQUIRED, fdf_infs, inf_facts, judge, package_roots, pins, resolve

DEVICE = Path(os.environ.get('UNIXNU_DEVICE') or Path(__file__).resolve().parents[1])
OVERLAY = DEVICE / 'firmware/overlay'


def main():
    uefi = Path(os.environ['UNIXNU_UEFI'])
    failures = []
    for source in sorted(p for p in OVERLAY.rglob('*') if p.is_file()):
        deployed = uefi / source.relative_to(OVERLAY)
        if not deployed.is_file() or not filecmp.cmp(source, deployed, shallow=False):
            failures.append(f'{deployed} differs from the repository overlay')

    package = uefi / 'Platforms/Lenovo/tb321fuPkg'
    for deployed in sorted(p for p in package.rglob('*') if p.is_file()):
        if not (OVERLAY / deployed.relative_to(uefi)).is_file():
            failures.append(f'{deployed} is not in the repository overlay')
    dsc = (package / 'tb321fu.dsc').read_text()
    if not re.search(r'^\s*USE_CUSTOM_DISPLAY_DRIVER\s*=\s*0\s*$', dsc, re.M):
        failures.append('USE_CUSTOM_DISPLAY_DRIVER is not 0')
    if 'gQcomPkgTokenSpaceGuid.PcdBuildXblHobs|FALSE' not in dsc:
        failures.append('PcdBuildXblHobs is not FALSE')
    if not re.search(r'^\s*PlatformPeiLib\|tb321fuPkg/Library/PlatformPeiLib/PlatformPeiLib\.inf\s*$', dsc, re.M):
        failures.append('PlatformPeiLib is not the board library that hands the dead man record to DXE')

    roots = package_roots(DEVICE, uefi, Path.cwd())
    upstream = pins(DEVICE)
    workflow = re.search(r'porting-record\.yml@([0-9a-f]{40})', (DEVICE / '.github/workflows/porting-record.yml').read_text())
    if not workflow or workflow.group(1) != upstream['unixnu']['porting_record_commit']:
        failures.append('.github/workflows/porting-record.yml does not call UniXNU at porting_record_commit of upstream.toml')
    infs = fdf_infs(package / 'tb321fu.fdf', roots, failures)
    modules = []
    for inf in REQUIRED:
        if inf not in infs:
            failures.append(f'{inf} missing from the FDF')
    for inf in sorted(set(infs)):
        path = resolve(inf, roots)
        if path is None:
            failures.append(f'{inf}: not found in the package paths')
            continue
        facts = inf_facts(path)
        modules.append({'inf': inf, 'path': str(path), **facts})
        failures += judge(inf, facts, upstream)

    for failure in failures:
        print(f'build guard: {failure}', file=sys.stderr)
    result = 'FAIL' if failures else 'PASS'
    record = os.environ.get('TB321FU_RECORD')
    if record:
        Path(record, 'build-guard.json').write_text(json.dumps({'result': result, 'modules': modules, 'failures': failures}, indent=2) + '\n')
    print(f'build guard: {result}, {len(set(infs))} FDF modules')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
