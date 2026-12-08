#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import importlib.util
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import tomllib
from pathlib import Path

DEVICE = Path(__file__).resolve().parents[1]
BLOCK = 4096
SECTOR = 512
MIB = 1 << 20
CHUNK = 8 * MIB
HEADER = 4096
POLICY_HEADER = 544
ENTRY = struct.Struct('<32sQQII32s40s')


def seed_rules():
    spec = importlib.util.spec_from_file_location('seed', Path(__file__).resolve().parent / 'check-tb321fu-seed.py')
    seed = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(seed)
    return seed


def capacity():
    spec = tomllib.loads((DEVICE / 'board.toml').read_text())['userdata']
    return (spec['last_lba'] - spec['first_lba'] + 1) * spec['lba_bytes']


def manifest(header, size, report, policies):
    failures = []
    magic, (version, count, image_bytes) = header[:8], struct.unpack_from('<IIQ', header, 8)
    if magic != b'SHNGROOT' or version != 2:
        failures.append(f'manifest magic {magic!r} version {version}, where the policy tables need version 2')
    if image_bytes != size or image_bytes != report.get('image_bytes'):
        failures.append(f'manifest image_bytes {image_bytes}, file {size}, report {report.get("image_bytes")}')
    if hashlib.sha256(header[:4064]).digest() != header[4064:HEADER]:
        failures.append('manifest SHA-256 at 4064 does not cover bytes 0 to 4063')
    if hashlib.sha256(header).hexdigest() != report.get('manifest_sha256'):
        failures.append('manifest block differs from the report manifest_sha256')
    entries = []
    for index in range(min(count, 8)):
        name, offset, length, block, flags, digest, _ = ENTRY.unpack_from(header, 24 + ENTRY.size * index)
        entries.append({'name': name.rstrip(b'\0').decode(), 'offset': offset, 'size': length, 'block': block,
                        'flags': flags, 'sha256': digest.hex()})
    windows = [e for e in entries if (e['block'], e['flags']) == (SECTOR, 1)]
    objects = [e for e in entries if (e['block'], e['flags']) == (BLOCK, 3)]
    if count > 8 or entries != windows + objects:
        failures.append(f'{count} manifest entries, {len(windows)} windows then {len(objects)} data objects')
    for key, listed in (('windows', windows), ('objects', objects)):
        if [{k: e[k] for k in ('name', 'offset', 'size', 'sha256')} for e in listed] != report.get(key):
            failures.append(f'manifest {key} differ from the report')
    if [o['name'] for o in objects] != [f'{w["name"]}.vroot' for w in windows]:
        failures.append(f'data objects {[o["name"] for o in objects]}, where each window needs its <window>.vroot '
                        'table in window order')
    for window, table in zip(windows, objects):
        signed, key = policies.get(window['name'], (None, None))
        if signed is None or len(signed) != POLICY_HEADER:
            failures.append(f'window {window["name"]} has no committed policy header')
            continue
        if key is None or hashlib.sha256(key).digest() != signed[120:152]:
            failures.append(f'window {window["name"]}: trusted-key.bin is not the anchor its header signs')
        signed_bytes, blocks = struct.unpack_from('<QQ', signed, 24)
        if signed_bytes != window['size'] or signed[56:88].hex() != window['sha256']:
            failures.append(f'window {window["name"]} differs from its committed policy header')
        if table['size'] != 32 * blocks or table['sha256'] != signed[88:120].hex():
            failures.append(f'object {table["name"]} differs from the committed table digest {signed[88:120].hex()}')
    end = MIB
    for e in windows + objects:
        if (e['offset'] % MIB or e['offset'] < end or e['block'] == SECTOR and e['size'] % SECTOR or
                e['offset'] + e['size'] > size):
            failures.append(f'{e["name"]} at {e["offset"]:#x} + {e["size"]:#x} is out of order or bounds')
        end = e['offset'] + (e['size'] + MIB - 1) // MIB * MIB
    if end != size:
        failures.append(f'the last entry ends at {end:#x}, the image at {size:#x}')
    return windows, objects, failures


def contents(image, windows, size):
    whole = hashlib.sha256()
    hashes = [hashlib.sha256() for _ in windows]
    spans = [(w['offset'], w['offset'] + w['size']) for w in windows]
    nonzero = 0
    with image.open('rb') as handle:
        at = 0
        while at < size:
            data = handle.read(min(CHUNK, size - at))
            if not data:
                break
            whole.update(data)
            end = at + len(data)
            cursor = max(at, HEADER)
            for (start, stop), digest in zip(spans, hashes):
                if start < end and stop > at:
                    digest.update(data[max(start, at) - at:min(stop, end) - at])
                if cursor < min(start, end):
                    gap = data[cursor - at:min(start, end) - at]
                    nonzero += len(gap) - gap.count(0)
                cursor = max(cursor, stop)
            if cursor < end:
                gap = data[cursor - at:]
                nonzero += len(gap) - gap.count(0)
            at = end
    return whole.hexdigest(), [h.hexdigest() for h in hashes], nonzero, at


def volumes(seed, image, window, scratch):
    start, count = window['offset'] // SECTOR, window['size'] // SECTOR
    attached = seed.plist_of(['hdiutil', 'attach', '-imagekey', 'diskimage-class=CRawDiskImage', '-section',
                              f'{start},{count}', '-readonly', '-nobrowse', '-owners', 'on', '-mountrandom', scratch,
                              '-plist', str(image)])
    entities = attached['system-entities']
    disks = sorted({e['dev-entry'] for e in entities if re.fullmatch(r'/dev/disk\d+', e.get('dev-entry', ''))})
    found = []
    try:
        for point in (Path(e['mount-point']) for e in entities if e.get('mount-point')):
            info = seed.plist_of(['diskutil', 'info', '-plist', str(point)])
            found.append({
                'window': window['name'],
                'volume': info.get('VolumeName'),
                'volume_uuid': info.get('VolumeUUID'),
                'accounts': seed.accounts(point),
                'homes': seed.homes(point),
                'loginwindow_symlink': (point / seed.LOGINWINDOW).is_symlink(),
                'auto_login_user': seed.auto_login_user(point),
                'kcpassword': os.path.lexists(point / seed.KCPASSWORD),
                'setup_done': os.path.lexists(point / seed.SETUP_DONE),
                'setup_skip': os.path.lexists(point / seed.SETUP_SKIP),
            })
    finally:
        for disk in disks:
            subprocess.run(['hdiutil', 'detach', disk, '-force'], capture_output=True)
    return found


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-userdata.py')
    parser.add_argument('image', type=Path)
    parser.add_argument('report', type=Path)
    parser.add_argument('--policies', required=True, type=Path)
    args = parser.parse_args()
    report = json.loads(args.report.read_text())
    policies = {path.parent.name: (path.read_bytes(), (path.parent / 'trusted-key.bin').read_bytes()
                                   if (path.parent / 'trusted-key.bin').is_file() else None)
                for path in args.policies.glob('*/manifest.header.bin')}
    size = args.image.stat().st_size
    limit = capacity()
    with args.image.open('rb') as handle:
        header = handle.read(HEADER)
    windows, objects, failures = manifest(header, size, report, policies)
    if size % BLOCK or size > limit or report.get('userdata_bytes') != limit:
        failures.append(f'image {size} bytes, userdata {limit} bytes, report userdata_bytes {report.get("userdata_bytes")}')
    whole, hashes, nonzero, read = contents(args.image, windows + objects, size)
    if read != size or whole != report.get('image_sha256'):
        failures.append('the image differs from the report image_sha256')
    failures += [f'{e["name"]} differs from its manifest SHA-256' for e, h in zip(windows + objects, hashes)
                 if h != e['sha256']]
    if nonzero:
        failures.append(f'{nonzero} nonzero bytes outside the manifest, the windows and the data objects')
    seed = seed_rules()
    found = []
    with tempfile.TemporaryDirectory(prefix='tb321fu-userdata-') as scratch:
        for window in windows:
            try:
                mounted = volumes(seed, args.image, window, scratch)
            except subprocess.CalledProcessError as error:
                failures.append(f'window {window["name"]}: hdiutil attach rc {error.returncode}: {error.stderr!r}')
                continue
            if not mounted:
                failures.append(f'window {window["name"]} mounts no volume')
            found += mounted
    for volume in found:
        for name, bad in (('accounts', volume['accounts']), ('homes', volume['homes']),
                          ('loginwindow_symlink', volume['loginwindow_symlink']),
                          ('auto_login_user', volume['auto_login_user'] is not None), ('kcpassword', volume['kcpassword']),
                          ('setup_done', volume['setup_done']), ('setup_skip', volume['setup_skip'])):
            if bad:
                failures.append(f'{volume["window"]} {volume["volume"]}: {name}')
    result = {'image_bytes': size, 'image_sha256': whole, 'userdata_bytes': limit, 'windows': windows,
              'objects': objects, 'policies': str(args.policies), 'volumes': found,
              'result': 'FAIL' if failures else 'PASS', 'failures': failures}
    print(json.dumps(result, indent=2))
    if failures:
        sys.exit(1)


if __name__ == '__main__':
    main()
