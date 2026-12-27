#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import base64
import importlib.util
import json
import plistlib
import re
from pathlib import Path


def builder(unixnu):
    path = Path(__file__).resolve().with_name('check-tb321fu-seed.py')
    spec = importlib.util.spec_from_file_location('seed', path)
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded.builder(unixnu)


def forms(secret):
    found = {secret, secret.hex().encode(), repr(secret)[2:-1].encode(),
             json.dumps(secret.decode('latin-1'))[1:-1].encode()}
    for pad in range(3):
        text = base64.b64encode(bytes(pad) + secret)
        found.add(text[(0, 2, 3)[pad]:len(text) - (0, 3, 2)[(pad + len(secret)) % 3]])
    return found


def secrets(account, shadow, build):
    password = json.loads(account)['password']
    values = [account, password.encode(), build.kcpassword(password)]
    if shadow:
        held = plistlib.loads(shadow)['SALTED-SHA512-PBKDF2']
        values += [shadow, held['entropy'], held['salt']]
    return set().union(*map(forms, values))


def holds(data, wanted):
    joined = re.sub(rb'[\s:]', b'', data)
    return any(secret in text for secret in wanted for text in (data, joined, data.lower(), joined.lower()))


def main():
    parser = argparse.ArgumentParser(prog='scan-tb321fu-seed.py')
    parser.add_argument('--unixnu', required=True, type=Path)
    parser.add_argument('--account', required=True, type=Path)
    parser.add_argument('--shadow', required=True, type=Path)
    parser.add_argument('files', nargs='+', type=Path)
    args = parser.parse_args()
    build = builder(args.unixnu)
    try:
        shadow = args.shadow.read_bytes() if args.shadow.exists() else b''
        wanted = secrets(args.account.read_bytes(), shadow, build)
    except Exception:
        raise SystemExit('the account files do not read') from None
    for path in args.files:
        if holds(path.read_bytes(), wanted):
            raise SystemExit(f'{path.name} holds the password or its hash')
    print('clean' if shadow else 'clean, with no hash file to look for')


if __name__ == '__main__':
    main()
