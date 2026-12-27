#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import hmac
import importlib.util
import json
import os
import plistlib
import re
import stat
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DSLOCAL = 'private/var/db/dslocal/nodes/Default'
USERS = f'{DSLOCAL}/users'
LOGINWINDOW = 'Library/Preferences/com.apple.loginwindow.plist'
GLOBAL_PREFS = 'Library/Preferences/.GlobalPreferences.plist'
KCPASSWORD = 'private/etc/kcpassword'
LOCALTIME = 'private/etc/localtime'
SETUP_DONE = 'private/var/db/.AppleSetupDone'
SETUP_SKIP = 'Library/Managed Preferences/com.apple.SetupAssistant.managed.plist'
FIRST_ACCOUNT_UID = 500
ACCOUNT_UID, STAFF_GID = 501, 20
REGION = {'AppleLanguages': ['en-JP'], 'AppleLocale': 'en_JP'}
TIME_ZONE = '/var/db/timezone/zoneinfo/Asia/Tokyo'
SCALE_FILES = ('Library/LaunchAgents/org.unixnu.tb321fu.scale.plist',
               'Library/LaunchAgents/org.unixnu.tb321fu.scale.js')
TOUR_FILES = ('Library/LaunchAgents/org.unixnu.tb321fu.tour.plist',
              'Library/LaunchAgents/org.unixnu.tb321fu.tour.js')


def plist_of(command):
    return plistlib.loads(subprocess.run(command, check=True, capture_output=True).stdout)


def builder(unixnu):
    spec = importlib.util.spec_from_file_location('seed_builder', unixnu / 'scripts/make-macos-data-seed.py')
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded


def plist_file(path):
    if path.is_symlink() or not path.is_file():
        return None
    try:
        value = plistlib.loads(path.read_bytes())
    except Exception:
        return None
    return value if isinstance(value, dict) else None


def accounts(volume):
    users = volume / USERS
    if users.is_symlink() or not users.is_dir() or not (users / 'root.plist').is_file():
        return None
    found = []
    for path in sorted(users.glob('*.plist')):
        user = plist_file(path)
        if user is None:
            found.append({'name': path.stem, 'uid': None})
            continue
        uid = int(user.get('uid', ['-1'])[0])
        if uid >= FIRST_ACCOUNT_UID:
            found.append({'name': user.get('name', [path.stem])[0], 'uid': uid})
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
    record = plist_file(prefs)
    return '' if record is None else record.get('autoLoginUser')


def owned(path, kind, uid, gid, mode=None):
    if not os.path.lexists(path):
        return False
    found = path.lstat()
    return (kind(found.st_mode) and (found.st_uid, found.st_gid) == (uid, gid) and
            mode in (None, stat.S_IMODE(found.st_mode)))


def shadow_hash(volume, account):
    try:
        return plist_file(volume / USERS / f'{account}.plist')['ShadowHashData'][0]
    except (KeyError, IndexError, TypeError):
        return None


def password_agrees(volume, account, build):
    try:
        stored = (volume / KCPASSWORD).read_bytes()
        key = build.KCPASSWORD_KEY
        password = bytes(b ^ key[i % len(key)] for i, b in enumerate(stored)).partition(b'\0')[0].decode()
        shadow = plistlib.loads(shadow_hash(volume, account))['SALTED-SHA512-PBKDF2']
        made = hashlib.pbkdf2_hmac('sha512', password.encode(), shadow['salt'], shadow['iterations'],
                                   len(shadow['entropy']))
        return bool(password) and build.kcpassword(password) == stored and hmac.compare_digest(made, shadow['entropy'])
    except Exception:
        return False


def region_set(path, uid, gid):
    prefs = plist_file(path) or {}
    return owned(path, stat.S_ISREG, uid, gid) and all(prefs.get(key) == value for key, value in REGION.items())


def member(volume, group, account, guid):
    record = plist_file(volume / DSLOCAL / 'groups' / f'{group}.plist') or {}
    return bool(guid) and account in record.get('users', []) and guid in record.get('groupmembers', [])


def root_only(folder):
    if folder.is_symlink() or not folder.is_dir():
        return False
    found = folder.lstat()
    return found.st_uid == 0 and not found.st_mode & 0o022


def agent_file(volume, name):
    source = ROOT / 'package/LaunchAgents' / Path(name).name
    folder = (volume / name).parent
    return (root_only(folder) and owned(volume / name, stat.S_ISREG, 0, 0, 0o644) and
            (volume / name).read_bytes() == source.read_bytes())


def place(path):
    if not os.path.lexists(path):
        return 'absent'
    found = path.lstat()
    target = f' to {os.readlink(path)}' if path.is_symlink() else ''
    return f'{stat.filemode(found.st_mode)} {found.st_uid}:{found.st_gid}{target}'


def places(volume, account):
    home = f'Users/{account}'
    return {name: place(volume / name) for name in (
        KCPASSWORD, SETUP_DONE, SETUP_SKIP, LOGINWINDOW, GLOBAL_PREFS, LOCALTIME, str(Path(SCALE_FILES[0]).parent),
        *SCALE_FILES, *TOUR_FILES, home, f'{home}/.skipbuddy', f'{home}/Library', f'{home}/Library/Preferences',
        f'{home}/{GLOBAL_PREFS}')}


def region_read(path):
    return {key: (plist_file(path) or {}).get(key) for key in REGION}


def account_facts(volume, account, build):
    record = plist_file(volume / USERS / f'{account}.plist') or {}
    guid = record.get('generateduid', [None])[0]
    home, zone = volume / 'Users' / account, volume / LOCALTIME
    return {
        'record': (record.get('home'), record.get('shell')) == ([f'/Users/{account}'], ['/bin/zsh']),
        'groups': all(member(volume, group, account, guid) for group in ('admin', 'staff')),
        'kcpassword_file': owned(volume / KCPASSWORD, stat.S_ISREG, 0, 0, 0o600),
        'password_agrees': password_agrees(volume, account, build),
        'setup_done_file': owned(volume / SETUP_DONE, stat.S_ISREG, 0, 0, 0o644),
        'setup_skip_items': owned(volume / SETUP_SKIP, stat.S_ISREG, 0, 0, 0o644) and
        plist_file(volume / SETUP_SKIP) == {'SkipSetupItems': build.SETUP_SKIP_ITEMS},
        'home_folders': owned(home, stat.S_ISDIR, ACCOUNT_UID, STAFF_GID, 0o750) and
        owned(home / '.skipbuddy', stat.S_ISREG, ACCOUNT_UID, STAFF_GID) and
        owned(home / 'Library', stat.S_ISDIR, ACCOUNT_UID, STAFF_GID, 0o700) and
        owned(home / 'Library/Preferences', stat.S_ISDIR, ACCOUNT_UID, STAFF_GID),
        'region': region_set(volume / GLOBAL_PREFS, 0, 0) and
        region_set(home / GLOBAL_PREFS, ACCOUNT_UID, STAFF_GID) and
        zone.is_symlink() and os.readlink(zone) == TIME_ZONE,
        'scale_files': all(agent_file(volume, name) for name in SCALE_FILES),
        'tour_files': all(agent_file(volume, name) for name in TOUR_FILES),
        'setup_skip_symlink': any((volume / path).is_symlink() for path in (SETUP_SKIP, Path(SETUP_SKIP).parent)),
    }


def facts(volume, account=None, build=None):
    report = {
        'accounts': accounts(volume),
        'homes': homes(volume),
        'loginwindow_symlink': (volume / LOGINWINDOW).is_symlink(),
        'auto_login_user': auto_login_user(volume),
        'kcpassword': os.path.lexists(volume / KCPASSWORD),
        'setup_done': os.path.lexists(volume / SETUP_DONE),
        'setup_skip': os.path.lexists(volume / SETUP_SKIP),
    }
    if account:
        report['account'] = account_facts(volume, account, build)
        report['places'] = places(volume, account)
        report['region'] = [region_read(folder / GLOBAL_PREFS) for folder in (volume, volume / 'Users' / account)]
    return report


def failures(report, account=None):
    if account:
        held = report['account']
        checks = (
            ('account', report['accounts'] != [{'name': account, 'uid': ACCOUNT_UID}] or report['homes'] != [account] or
             not held['record']),
            ('groups', not held['groups']),
            ('auto_login', report['auto_login_user'] != account or not held['kcpassword_file']),
            ('password_agrees', not held['password_agrees']),
            ('setup_done', not held['setup_done_file']),
            ('setup_skip', not held['setup_skip_items']),
            ('home', not held['home_folders']),
            ('region', not held['region']),
            ('scale_files', not held['scale_files']),
            ('tour_files', not held['tour_files']),
            ('links', report['loginwindow_symlink'] or held['setup_skip_symlink']),
        )
    else:
        checks = (
            ('accounts', report['accounts'] is None or report['accounts']),
            ('homes', report['homes'] is None or report['homes']),
            ('loginwindow_symlink', report['loginwindow_symlink']),
            ('auto_login_user', report['auto_login_user'] is not None),
            ('kcpassword', report['kcpassword']),
            ('setup_done', report['setup_done']),
            ('setup_skip', report['setup_skip']),
        )
    return [name for name, bad in checks if bad]


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-seed.py')
    parser.add_argument('--unixnu', required=True, type=Path)
    parser.add_argument('--volume-uuid', required=True)
    parser.add_argument('--account', help='the one account the seed must hold; without it the seed must hold none')
    parser.add_argument('--shadow-out', type=Path, help="a new file for the account's hash, for scan-tb321fu-seed.py")
    parser.add_argument('seed', type=Path)
    args = parser.parse_args()
    if args.shadow_out and not args.account:
        parser.error('--shadow-out needs --account')
    sys.path.insert(0, str(args.unixnu / 'drivers/DarwinBoot/Test'))
    import packed_ramdisk

    build = builder(args.unixnu) if args.account else None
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
                **facts(volume, args.account, build),
            }
            if args.shadow_out:
                with os.fdopen(os.open(args.shadow_out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'wb') as handle:
                    handle.write(shadow_hash(volume, args.account) or b'')
        finally:
            for target in detach:
                result = subprocess.run(['hdiutil', 'detach', target, '-force'], capture_output=True, text=True)
                detached.append((target, result.returncode, result.stderr.strip()))
    failed = [f'{target} rc {code}: {error}' for target, code, error in detached if code != 0]
    if failed:
        raise SystemExit('hdiutil detach failed: ' + '; '.join(failed))

    found = ['volume_uuid'] if (report['volume_uuid'] or '').upper() != args.volume_uuid.upper() else []
    found += failures(report, args.account)
    report['result'] = 'FAIL' if found else 'PASS'
    report['failures'] = found
    print(json.dumps(report, indent=2))
    if found:
        sys.exit(1)


if __name__ == '__main__':
    main()
