#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import base64
import importlib.util
import json
import os
import plistlib
import re
import secrets
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1]
ACCOUNT = 'seilent'


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded


def template(build, folder):
    parts = folder / build.USER_TEMPLATE
    (parts / 'Non_localized/Library/Preferences').mkdir(parents=True)
    (parts / 'English.lproj/Desktop').mkdir(parents=True)
    return folder


def plain(build, check, volume):
    for name, record in (('users/root', {'name': ['root'], 'uid': ['0']}), ('groups/admin', {'name': ['admin']}),
                         ('groups/staff', {'name': ['staff']})):
        build.write_root(volume / check.DSLOCAL / f'{name}.plist', plistlib.dumps(record), 0o600)
    (volume / 'Users/Shared').mkdir(parents=True)
    (volume / 'private/etc').mkdir(parents=True)


def seeded(build, check, source, volume, password):
    plain(build, check, volume)
    preferences = build.region_preferences('en-JP', 'en_JP')
    build.add_user(volume / build.DSLOCAL, ACCOUNT, password, real_name=ACCOUNT)
    build.write_root(volume / check.SETUP_DONE, b'', 0o644)
    build.write_root(volume / build.SETUP_SKIP, plistlib.dumps({'SkipSetupItems': build.SETUP_SKIP_ITEMS}), 0o644)
    build.add_home(source, volume, ACCOUNT, preferences=preferences)
    build.add_preferences(volume / build.GLOBAL_PREFS, preferences, 0o644)
    build.add_time_zone(volume, 'Asia/Tokyo')
    for name in (*check.SCALE_FILES, *check.TOUR_FILES):
        build.add_file(volume, name, check.ROOT / 'package/LaunchAgents' / Path(name).name)
    build.add_auto_login(volume, ACCOUNT, password)


def edit(path, change):
    record = plistlib.loads(path.read_bytes())
    change(record)
    path.write_bytes(plistlib.dumps(record))


def link(path):
    kept = path.with_name(path.name + '.kept')
    path.rename(kept)
    path.symlink_to(kept.name)


def cases(build, check):
    user, groups = f'{check.USERS}/{ACCOUNT}.plist', f'{check.DSLOCAL}/groups'
    other = build.kcpassword(secrets.token_hex(8))
    return (
        ('uid 502', {'account'}, lambda v: edit(v / user, lambda r: r.update(uid=['502']))),
        ('another shell', {'account'}, lambda v: edit(v / user, lambda r: r.update(shell=['/bin/sh']))),
        ('a second account', {'account'}, lambda v: build.write_root(
            v / check.USERS / 'other.plist', plistlib.dumps({'name': ['other'], 'uid': ['502']}), 0o600)),
        ('a second home', {'account'}, lambda v: (v / 'Users/other').mkdir()),
        ('an unreadable user record', {'account', 'groups', 'password_agrees'},
         lambda v: (v / user).write_bytes(b'bplist00')),
        ('no admin membership', {'groups'},
         lambda v: edit(v / groups / 'admin.plist', lambda r: r.update(users=[]))),
        ('no staff membership by uid', {'groups'},
         lambda v: edit(v / groups / 'staff.plist', lambda r: r.update(groupmembers=[]))),
        ('an unreadable login window file', {'auto_login'},
         lambda v: (v / check.LOGINWINDOW).write_bytes(b'bplist00')),
        ('no automatic login', {'auto_login'},
         lambda v: edit(v / check.LOGINWINDOW, lambda r: r.pop('autoLoginUser'))),
        ('kcpassword at mode 644', {'auto_login'}, lambda v: (v / check.KCPASSWORD).chmod(0o644)),
        ('kcpassword of another password', {'password_agrees'},
         lambda v: (v / check.KCPASSWORD).write_bytes(other)),
        ('kcpassword of a wrong length', {'password_agrees'},
         lambda v: (v / check.KCPASSWORD).write_bytes((v / check.KCPASSWORD).read_bytes()[:-1])),
        ('no setup marker', {'setup_done'}, lambda v: (v / check.SETUP_DONE).unlink()),
        ('one setup page fewer', {'setup_skip'},
         lambda v: edit(v / check.SETUP_SKIP, lambda r: r['SkipSetupItems'].pop())),
        ('a home of root', {'home'}, lambda v: os.chown(v / 'Users' / ACCOUNT, 0, 0)),
        ('no .skipbuddy', {'home'}, lambda v: (v / 'Users' / ACCOUNT / '.skipbuddy').unlink()),
        ('a home with only .skipbuddy', {'home', 'region'},
         lambda v: [shutil.rmtree(p) for p in (v / 'Users' / ACCOUNT).iterdir() if p.is_dir()]),
        ('another language', {'region'},
         lambda v: edit(v / check.GLOBAL_PREFS, lambda r: r.update(AppleLanguages=['en-US']))),
        ('no region in the home', {'region'}, lambda v: (v / 'Users' / ACCOUNT / check.GLOBAL_PREFS).unlink()),
        ('no time zone', {'region'}, lambda v: (v / check.LOCALTIME).unlink()),
        ('another scale script', {'scale_files'}, lambda v: (v / check.SCALE_FILES[1]).write_bytes(b'')),
        ('another tour script', {'tour_files'}, lambda v: (v / check.TOUR_FILES[1]).write_bytes(b'')),
        ('no tour job', {'tour_files'}, lambda v: (v / check.TOUR_FILES[0]).unlink()),
        ('an agents folder of the account', {'scale_files', 'tour_files'},
         lambda v: os.chown((v / check.SCALE_FILES[0]).parent, 501, 20)),
        ('an agents folder open to all', {'scale_files', 'tour_files'},
         lambda v: (v / check.SCALE_FILES[0]).parent.chmod(0o777)),
        ('no scale job', {'scale_files'}, lambda v: (v / check.SCALE_FILES[0]).unlink()),
        ('a linked login window file', {'auto_login', 'links'}, lambda v: link(v / check.LOGINWINDOW)),
        ('a linked managed folder', {'links'}, lambda v: link((v / check.SETUP_SKIP).parent)),
    )


def scan_cases(unixnu, build, check, volume, password, work):
    account, shadow, report = work / 'account.json', work / 'shadow', work / 'report.json'
    account.write_text(json.dumps({'name': ACCOUNT, 'password': password}))
    shadow.write_bytes(check.shadow_hash(volume, ACCOUNT))
    held = plistlib.loads(shadow.read_bytes())['SALTED-SHA512-PBKDF2']
    texts = (('neither', '', 0), ('the password', password, 1), ('the hash', held['entropy'].hex(), 1),
             ('the salt', held['salt'].hex(), 1), ('the kcpassword bytes', build.kcpassword(password).hex(), 1),
             ('the account file in base64', base64.b64encode(account.read_bytes()).decode(), 1),
             ('the hash record in base64', base64.b64encode(shadow.read_bytes()).decode(), 1),
             ('the hash record as Python writes it', repr(held), 1),
             ('the hash in spaced hex', held['entropy'].hex(' ').upper(), 1),
             ('the hash split over lines', '\n'.join(re.findall('.{1,40}', held['entropy'].hex())), 1))
    for name, text, wanted in texts:
        report.write_text('{"result": "%s"}' % text)
        run = subprocess.run([sys.executable, SCRIPTS / 'scan-tb321fu-seed.py', '--unixnu', unixnu,
                              '--account', account, '--shadow', shadow, report], capture_output=True, text=True)
        said = (run.stdout + run.stderr).strip()
        if (run.returncode, said) != (wanted, 'report.json holds the password or its hash' if wanted else 'clean'):
            raise SystemExit(f'scan case, a report with {name}: status {run.returncode}')
    shadow.unlink()
    report.write_text('{}')
    run = subprocess.run([sys.executable, SCRIPTS / 'scan-tb321fu-seed.py', '--unixnu', unixnu,
                          '--account', account, '--shadow', shadow, report], capture_output=True, text=True)
    if (run.returncode, run.stdout.strip()) != (0, 'clean, with no hash file to look for'):
        raise SystemExit(f'scan case, no hash file: status {run.returncode}')
    return len(texts) + 1


def main():
    parser = argparse.ArgumentParser(prog='seed-cases')
    parser.add_argument('--unixnu', required=True, type=Path)
    args = parser.parse_args()
    if os.geteuid() != 0:
        parser.error('run as root: the cases need files of root and of the account')
    os.umask(0o022)
    check = module('seed', SCRIPTS / 'check-tb321fu-seed.py')
    build = check.builder(args.unixnu)
    password = secrets.token_hex(11)
    with tempfile.TemporaryDirectory(prefix='tb321fu-seed-cases-') as scratch:
        work = Path(scratch)
        source, empty, good = template(build, work / 'template'), work / 'empty', work / 'good'
        plain(build, check, empty)
        seeded(build, check, source, good, password)
        everything = {'account', 'groups', 'auto_login', 'password_agrees', 'setup_done', 'setup_skip', 'home',
                      'region', 'scale_files', 'tour_files'}
        plainly = {'accounts', 'homes', 'auto_login_user', 'kcpassword', 'setup_done', 'setup_skip'}
        runs = [('the account seed', good, ACCOUNT, set()), ('the plain seed', empty, None, set()),
                ('the plain seed, account asked', empty, ACCOUNT, everything),
                ('the account seed, no account asked', good, None, plainly)]
        for number, (name, wanted, change) in enumerate(cases(build, check)):
            volume = work / f'case-{number}'
            subprocess.run(['cp', '-Rp', good, volume], check=True)
            change(volume)
            runs.append((name, volume, ACCOUNT, wanted))
        broken = work / 'broken'
        plain(build, check, broken)
        build.write_root(broken / check.USERS / 'other.plist', b'bplist00', 0o600)
        build.write_root(broken / check.LOGINWINDOW, b'bplist00', 0o644)
        runs.append(('unreadable records, no account asked', broken, None, {'accounts', 'auto_login_user'}))
        for name, volume, account, wanted in runs:
            found = check.failures(check.facts(volume, account, build), account)
            if set(found) != wanted:
                raise SystemExit(f'seed case, {name}: failures {sorted(found)}, not {sorted(wanted)}')
        (work / 'template' / build.USER_TEMPLATE / 'English.lproj/Desktop').rmdir()
        (work / 'template' / build.USER_TEMPLATE / 'English.lproj').rmdir()
        try:
            build.add_home(source, work / 'no-template', ACCOUNT)
        except SystemExit:
            pass
        else:
            raise SystemExit('the builder makes a home from a user template with no English.lproj')
        scans = scan_cases(args.unixnu, build, check, good, password, work)
    print(f'seed cases: {len(runs)} volumes and {scans} reports, each with its own failures')


if __name__ == '__main__':
    main()
