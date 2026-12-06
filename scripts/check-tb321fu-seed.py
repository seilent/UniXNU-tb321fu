#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
import os
import plistlib
import re
import subprocess
import sys
import tempfile
from pathlib import Path

USERS = 'private/var/db/dslocal/nodes/Default/users'
LOGINWINDOW = 'Library/Preferences/com.apple.loginwindow.plist'
KCPASSWORD = 'private/etc/kcpassword'
SETUP_DONE = 'private/var/db/.AppleSetupDone'
SETUP_SKIP = 'Library/Managed Preferences/com.apple.SetupAssistant.managed.plist'
FIRST_ACCOUNT_UID = 500


def plist_of(command):
    return plistlib.loads(subprocess.run(command, check=True, capture_output=True).stdout)


def accounts(volume):
    users = volume / USERS
    if users.is_symlink() or not users.is_dir() or not (users / 'root.plist').is_file():
        return None
    found = []
    for record in sorted(users.glob('*.plist')):
        user = plistlib.loads(record.read_bytes())
        uid = int(user.get('uid', ['-1'])[0])
        if uid >= FIRST_ACCOUNT_UID:
            found.append({'name': user.get('name', [record.stem])[0], 'uid': uid})
    return found


def homes(volume):
    users = volume / 'Users'
    if users.is_symlink() or not users.is_dir():
        return None
    return sorted(p.name for p in users.iterdir() if p.name not in ('Shared', '.localized'))


def auto_login_user(volume):
    prefs = volume / LOGINWINDOW
    if prefs.is_symlink() or not prefs.is_file():
        return None
    return plistlib.loads(prefs.read_bytes()).get('autoLoginUser')


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-seed.py')
    parser.add_argument('--unixnu', required=True, type=Path)
    parser.add_argument('--volume-uuid', required=True)
    parser.add_argument('seed', type=Path)
    args = parser.parse_args()
    sys.path.insert(0, str(args.unixnu / 'drivers/DarwinBoot/Test'))
    import packed_ramdisk

    blob = args.seed.read_bytes()
    logical, extents = packed_ramdisk.regions(blob)
    with tempfile.TemporaryDirectory(prefix='tb321fu-seed-') as scratch:
        raw = Path(scratch) / 'seed.raw'
        with raw.open('wb') as handle:
            handle.truncate(logical)
            for offset, data in extents:
                handle.seek(offset)
                handle.write(data)
        attached = plist_of(['hdiutil', 'attach', '-imagekey', 'diskimage-class=CRawDiskImage', '-readonly', '-nobrowse',
                             '-owners', 'on', '-mountrandom', scratch, '-plist', str(raw)])
        entities = attached['system-entities']
        points = [Path(entry['mount-point']) for entry in entities if entry.get('mount-point')]
        disks = sorted({entry['dev-entry'] for entry in entities
                        if re.fullmatch(r'/dev/disk\d+', entry.get('dev-entry', ''))})
        detach = [str(points[0])] if len(points) == 1 else disks
        detached = []
        try:
            if len(points) != 1:
                raise SystemExit(f'the seed mounts {len(points)} volumes, not one')
            volume = points[0]
            report = {
                'seed_sha256': hashlib.sha256(blob).hexdigest(),
                'seed_bytes': len(blob),
                'logical_bytes': logical,
                'volume_uuid': plist_of(['diskutil', 'info', '-plist', str(volume)]).get('VolumeUUID'),
                'accounts': accounts(volume),
                'homes': homes(volume),
                'loginwindow_symlink': (volume / LOGINWINDOW).is_symlink(),
                'auto_login_user': auto_login_user(volume),
                'kcpassword': os.path.lexists(volume / KCPASSWORD),
                'setup_done': os.path.lexists(volume / SETUP_DONE),
                'setup_skip': os.path.lexists(volume / SETUP_SKIP),
            }
        finally:
            for target in detach:
                result = subprocess.run(['hdiutil', 'detach', target, '-force'], capture_output=True, text=True)
                detached.append((target, result.returncode, result.stderr.strip()))
    failed = [f'{target} rc {code}: {error}' for target, code, error in detached if code != 0]
    if failed:
        raise SystemExit('hdiutil detach failed: ' + '; '.join(failed))

    failures = [name for name, bad in (
        ('volume_uuid', (report['volume_uuid'] or '').upper() != args.volume_uuid.upper()),
        ('accounts', report['accounts'] is None or report['accounts']),
        ('homes', report['homes'] is None or report['homes']),
        ('loginwindow_symlink', report['loginwindow_symlink']),
        ('auto_login_user', report['auto_login_user'] is not None),
        ('kcpassword', report['kcpassword']),
        ('setup_done', report['setup_done']),
        ('setup_skip', report['setup_skip']),
    ) if bad]
    report['result'] = 'FAIL' if failures else 'PASS'
    report['failures'] = failures
    print(json.dumps(report, indent=2))
    if failures:
        sys.exit(1)


if __name__ == '__main__':
    main()
