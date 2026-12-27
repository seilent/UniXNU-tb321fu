#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

FOOTER_BYTES, HEADER_BYTES, BLOCK_BYTES = 64, 256, 4096
LIBAVB = 1, 2
ALGORITHMS = {1: (32, 256), 2: (32, 512), 3: (32, 1024), 4: (64, 256), 5: (64, 512), 6: (64, 1024)}
PROPERTY, HASH = 0, 2
HASH_BYTES, PROPERTY_BYTES = 132, 32


def footer_failures(footer, size):
    if len(footer) != FOOTER_BYTES or footer[:4] != b'AVBf':
        return ['the last 64 bytes are no footer'], None
    major, _, original, at, length = struct.unpack_from('>2I3Q', footer, 4)
    failures = [] if major == 1 else [f'the footer has version {major}']
    if at % BLOCK_BYTES or original != at or at + BLOCK_BYTES > size - BLOCK_BYTES:
        failures.append(f'the footer puts the block at {at} of {size} bytes, after an image of {original}')
    if not HEADER_BYTES < length <= BLOCK_BYTES:
        failures.append(f'the footer gives the block {length} bytes')
    return failures, (at, length)


def descriptor_failures(data, partition, original):
    failures, hashes, at = [], [], 0
    while at < len(data):
        if at + 16 > len(data):
            return failures + ['a descriptor is cut off'], hashes
        tag, following = struct.unpack_from('>2Q', data, at)
        end = at + 16 + following
        if following % 8 or end > len(data):
            return failures + [f'the descriptor at {at} takes {following} bytes'], hashes
        if tag == HASH and end - at >= HASH_BYTES:
            image, algorithm = struct.unpack_from('>Q32s', data, at + 16)
            name, salt, digest, flags = struct.unpack_from('>4I', data, at + 56)
            told = data[at + HASH_BYTES:at + HASH_BYTES + name]
            if HASH_BYTES + name + salt + digest > end - at:
                failures.append(f'the hash descriptor at {at} is shorter than its fields')
            elif (image, algorithm.rstrip(b'\0'), told, digest, flags) != (
                    original, b'sha256', partition.encode(), 32, 0):
                failures.append(f'the hash descriptor is of {told} with {image} bytes, {algorithm.rstrip(bytes(1))}, '
                                f'a digest of {digest} bytes and flags {flags}')
            hashes.append(data[at + HASH_BYTES + name:at + HASH_BYTES + name + salt + digest])
        elif tag == PROPERTY and end - at >= PROPERTY_BYTES:
            key, value = struct.unpack_from('>2Q', data, at + 16)
            body = data[at + PROPERTY_BYTES:end]
            if key + value + 2 > len(body) or body[key] or body[key + value + 1]:
                failures.append(f'the property descriptor at {at} is shorter than its fields')
        else:
            failures.append(f'the descriptor at {at} has tag {tag} and {following} bytes')
        at = end
    if len(hashes) != 1:
        failures.append(f'the block holds {len(hashes)} hash descriptors')
    return failures, hashes


def block_failures(block, length, partition, original):
    if len(block) < HEADER_BYTES or block[:4] != b'AVB0':
        return ['the footer names no signature block'], None
    major, minor, auth, aux, algorithm = struct.unpack_from('>2I2QI', block, 4)
    fields = struct.unpack_from('>10Q', block, 32)
    (hash_at, hash_size, sig_at, sig_size, key_at, key_size, meta_at, meta_size, desc_at, desc_size) = fields
    flags = struct.unpack_from('>I', block, 120)[0]
    failures = [] if major == LIBAVB[0] and minor <= LIBAVB[1] else [f'the block needs libavb {major}.{minor}']
    failures += [] if block[175] == 0 else ['the release string has no end']
    failures += [f'the {name} data takes {size} bytes, no multiple of 64' for name, size in
                 (('authentication', auth), ('auxiliary', aux)) if size % 64]
    failures += [] if flags == 0 else [f'the block has flags {flags}']
    if HEADER_BYTES + auth + aux > min(length, len(block)):
        return failures + [f'the block takes {HEADER_BYTES + auth + aux} bytes, the footer gives it {length}'], None
    failures += [f'the {name} lies outside its data' for name, at, size, room in
                 (('hash', hash_at, hash_size, auth), ('signature', sig_at, sig_size, auth),
                  ('key', key_at, key_size, aux), ('key metadata', meta_at, meta_size, aux),
                  ('descriptor list', desc_at, desc_size, aux)) if at + size > room]
    failures += [] if desc_at % 8 == 0 else [f'the descriptor list starts at {desc_at}, no multiple of 8']
    wanted = ALGORITHMS.get(algorithm)
    if wanted is None or (hash_size, sig_size) != wanted:
        failures.append(f'algorithm {algorithm} has a hash of {hash_size} and a signature of {sig_size} bytes')
    if failures:
        return failures, None
    told = block[HEADER_BYTES + hash_at:HEADER_BYTES + hash_at + hash_size]
    carried = block[HEADER_BYTES + auth:HEADER_BYTES + auth + aux]
    if hashlib.new('sha256' if hash_size == 32 else 'sha512', block[:HEADER_BYTES] + carried).digest() != told:
        failures.append('the hash of the block is another one')
    found, hashes = descriptor_failures(carried[desc_at:desc_at + desc_size], partition, original)
    return failures + found, hashes[0] if len(hashes) == 1 else None


def image_failures(data, partition, size, place=None):
    if len(data) != size:
        return [f'the image takes {len(data)} bytes, the partition {size}']
    failures, block = footer_failures(data[-FOOTER_BYTES:], size)
    if failures:
        return failures
    at, length = block
    if place is not None and at != place:
        failures.append(f'the signature block is at {at}, not at {place}')
    found, digest = block_failures(data[at:at + length], length, partition, at)
    failures += found
    if not found and hashlib.sha256(digest[:-32] + data[:at]).digest() != digest[-32:]:
        failures.append('the hash of the image is another one')
    return failures


def tool_failures(image, partition, key):
    failures = []
    with tempfile.TemporaryDirectory(prefix='tb321fu-avb-') as scratch:
        named = Path(scratch) / f'{partition}.img'
        named.symlink_to(image.resolve())
        for command in (['info_image', '--image', named], ['verify_image', '--image', named, '--key', key]):
            result = subprocess.run(['avbtool', *map(str, command)], capture_output=True, text=True)
            if result.returncode != 0:
                said = (result.stderr.strip() or result.stdout.strip() or 'nothing').splitlines()[-1]
                failures.append(f'avbtool {command[0]}: {said}')
    return failures


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-avb.py')
    parser.add_argument('image', type=Path)
    parser.add_argument('--partition', required=True)
    parser.add_argument('--bytes', required=True, type=int)
    parser.add_argument('--place', type=int)
    parser.add_argument('--key', required=True, type=Path)
    args = parser.parse_args()
    failures = image_failures(args.image.read_bytes(), args.partition, args.bytes, args.place)
    failures += tool_failures(args.image, args.partition, args.key)
    print(json.dumps({'image': str(args.image), 'partition': args.partition, 'result': 'FAIL' if failures else 'PASS',
                      'failures': failures}, indent=2))
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()
