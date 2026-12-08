#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import contextlib
import hashlib
import importlib.util
import json
import shutil
import subprocess
import sys
from pathlib import Path

DEVICE = Path(__file__).resolve().parents[1]
HEADER = 544
GENERATION = 1
CHUNK = 8 << 20
UPLOAD = {'manifest.header.bin', 'trusted-key.bin', 'verification.json'}
DERIVED = 'trusted_key_sha256'


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded


class Stream:
    def __init__(self, blocks):
        self.blocks, self.chunk, self.at = blocks, b'', 0

    def read(self, size):
        out = bytearray()
        while len(out) < size:
            if self.at == len(self.chunk):
                self.chunk, self.at = next(self.blocks, b''), 0
                if not self.chunk:
                    break
            take = min(size - len(out), len(self.chunk) - self.at)
            out += self.chunk[self.at:self.at + take]
            self.at += take
        return bytes(out)


def header_failures(name, header, key, size, image_sha256, table_sha256):
    if header is None:
        return [f'{name}: no committed manifest.header.bin']
    failures = []
    if key is None or hashlib.sha256(key).digest() != header[120:152]:
        failures.append(f'{name}: trusted-key.bin is not the anchor the committed header signs')
    if len(header) != HEADER:
        failures.append(f'{name}: committed header is {len(header)} bytes, not {HEADER}')
    if int.from_bytes(header[24:32], 'little') != size:
        signed = int.from_bytes(header[24:32], 'little')
        failures.append(f'{name}: committed header signs {signed} bytes, window {size}')
    if header[56:88].hex() != image_sha256:
        failures.append(f'{name}: committed header signs image {header[56:88].hex()}, window {image_sha256}')
    if header[88:120].hex() != table_sha256:
        failures.append(f'{name}: committed table digest {header[88:120].hex()}, this table {table_sha256}')
    return failures


def upload_failures(directory):
    failures = []
    for path in sorted(Path(directory).rglob('*')):
        if path.is_dir():
            continue
        if path.name not in UPLOAD or path.parent.parent != Path(directory):
            failures.append(f'{path.relative_to(directory)}: not a policy file')
        if b'PRIVATE KEY' in path.read_bytes():
            failures.append(f'{path.relative_to(directory)}: holds a private key')
        if path.name == 'verification.json':
            try:
                record = json.loads(path.read_text())
            except ValueError:
                record = None
            if not isinstance(record, dict) or DERIVED in record:
                failures.append(f'{path.relative_to(directory)}: not a verification record, or one with {DERIVED}, '
                                'the sha256 of trusted-key.bin')
    return failures


def tables(args):
    sys.path.insert(0, str(args.unixnu / 'scripts'))
    from unixnu import cli, userdata
    from unixnu.config import Context
    from unixnu.ipsw import Ipsw
    from unixnu.util import Error
    ctx = Context(cli.parser().parse_args(['build', 'userdata', '-D', str(args.device), '--os', args.os]))
    policies = args.policies or args.device / 'scripts/policies' / ctx.board['ipsw']['build']
    root = ctx.board.get('root', {})
    source = Ipsw(ctx)
    signer = module('vroot_manifest', args.unixnu / 'kits/VerifiedRoot/tools/manifest.py')
    helper = module('root_policies', args.unixnu / 'scripts/make-root-policies.py')
    host = args.out / 'host'
    subprocess.run([sys.executable, str(args.unixnu / 'kits/VerifiedRoot/tests/check.py'), '--output', str(host),
                    '--openssl-prefix', str(helper.openssl_prefix())], check=True, stdout=subprocess.DEVNULL)
    keys = host / 'keys'
    objects, failures = [], []
    for window in ctx.board['userdata']['windows']:
        try:
            source.member(window['component'])
        except Error:
            if not window.get('optional'):
                raise
            continue
        name = window['name']
        volume, pin = root.get(f'{name.lower()}_volume_uuid'), root.get(f'{name.lower()}_image_sha256')
        if not volume or not pin:
            raise SystemExit(f'{name}: the OS profile has no [root] {name.lower()}_volume_uuid and _image_sha256')
        dmg = source.disk_image(window['component'])
        size = userdata.image_size(dmg)
        work = args.out / name
        if work.exists():
            shutil.rmtree(work)
        with contextlib.closing(userdata.disk_blocks(dmg, size)) as blocks:
            record = signer.make(Stream(blocks), size, keys / 'owner.pem', keys / 'owner-public.pem', volume,
                                 GENERATION, work)
        if record['image_sha256'] != pin:
            failures.append(f'{name}: window sha256 {record["image_sha256"]}, the OS profile pins {pin}')
        header, key = policies / name / 'manifest.header.bin', policies / name / 'trusted-key.bin'
        if header.is_file() or not args.sign:
            failures += header_failures(name, header.read_bytes() if header.is_file() else None,
                                        key.read_bytes() if key.is_file() else None, size,
                                        record['image_sha256'], record['hash_table_sha256'])
        if not args.sign:
            for leftover in ('header.bin', 'signature.bin', 'manifest.bin', 'trusted-key.bin', 'manifest.json'):
                (work / leftover).unlink()
        objects.append(f'--object={name}.vroot={work / "hashes.bin"}')
        print(json.dumps({'window': name, 'image_bytes': size, 'image_sha256': record['image_sha256'],
                          'block_count': record['block_count'], 'table_bytes': record['block_count'] * 32,
                          'table_sha256': record['hash_table_sha256'], 'volume_uuid': record['volume_uuid']}))
    if not args.sign:
        shutil.rmtree(keys)
    if failures:
        raise SystemExit('\n'.join(failures))
    (args.out / 'objects.txt').write_text(''.join(line + '\n' for line in objects))


def sign(args):
    report = json.loads(args.report.read_text())
    host = args.tables / 'host'
    verify = args.unixnu / 'kits/VerifiedRoot/tools/verify_image.py'
    anchors = set()
    for window in report['windows']:
        name = window['name']
        work = args.tables / name
        record = json.loads((work / 'manifest.json').read_text())
        carve = args.tables / 'carve.img'
        destination = args.out / name
        destination.mkdir(parents=True, exist_ok=True)
        try:
            with args.image.open('rb') as image, carve.open('wb') as target:
                image.seek(window['offset'])
                left = window['size']
                while left:
                    data = image.read(min(CHUNK, left))
                    if not data:
                        raise SystemExit(f'{name}: the image ends inside the window')
                    target.write(data)
                    left -= len(data)
            subprocess.run(['df', '-h', str(args.tables)], check=True)
            subprocess.run([sys.executable, str(verify), '--library', str(host / 'verified-root.dylib'),
                            '--manifest', str(work / 'manifest.bin'), '--trusted-key', str(work / 'trusted-key.bin'),
                            '--image', str(carve), '--volume-uuid', record['volume_uuid'],
                            '--minimum-generation', str(GENERATION),
                            '--output', str(destination / 'verification.json')], check=True)
        finally:
            carve.unlink(missing_ok=True)
        verification = json.loads((destination / 'verification.json').read_text())
        with (work / 'manifest.bin').open('rb') as envelope:
            header = envelope.read(HEADER)
        anchor = hashlib.sha256((work / 'trusted-key.bin').read_bytes())
        if (verification['image_sha256'] != window['sha256'] or header[56:88].hex() != window['sha256'] or
                (work / 'manifest.bin').stat().st_size != HEADER + 32 * verification['blocks_verified'] or
                verification.pop(DERIVED) != anchor.hexdigest() or header[120:152] != anchor.digest()):
            raise SystemExit(f'{name}: the signed manifest does not describe the window of the image and its anchor')
        (destination / 'verification.json').write_text(json.dumps(verification, indent=2) + '\n')
        (destination / 'manifest.header.bin').write_bytes(header)
        shutil.copyfile(work / 'trusted-key.bin', destination / 'trusted-key.bin')
        anchors.add(anchor.hexdigest())
    shutil.rmtree(host / 'keys')
    if len(anchors) != 1:
        raise SystemExit(f'the windows carry {len(anchors)} anchors, not one')
    print(json.dumps({'policies': str(args.out), 'anchor_sha256': anchors.pop(),
                      'windows': [w['name'] for w in report['windows']]}))


def guard(args):
    failures = upload_failures(args.directory)
    if failures:
        raise SystemExit('\n'.join(failures))


def main():
    parser = argparse.ArgumentParser(prog='make-tb321fu-root-tables.py')
    sub = parser.add_subparsers(dest='command', required=True)
    t = sub.add_parser('tables')
    t.add_argument('--unixnu', type=Path, required=True)
    t.add_argument('-D', '--device', type=Path, default=DEVICE)
    t.add_argument('--os', required=True)
    t.add_argument('--out', type=Path, required=True)
    t.add_argument('--policies', type=Path)
    t.add_argument('--sign', action='store_true')
    s = sub.add_parser('sign')
    s.add_argument('--unixnu', type=Path, required=True)
    s.add_argument('--tables', type=Path, required=True)
    s.add_argument('--image', type=Path, required=True)
    s.add_argument('--report', type=Path, required=True)
    s.add_argument('--out', type=Path, required=True)
    g = sub.add_parser('guard')
    g.add_argument('directory', type=Path)
    args = parser.parse_args()
    for name in ('unixnu', 'device', 'out', 'tables', 'image', 'report', 'policies'):
        if getattr(args, name, None) is not None:
            setattr(args, name, getattr(args, name).resolve())
    {'tables': tables, 'sign': sign, 'guard': guard}[args.command](args)


if __name__ == '__main__':
    main()
