#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
import lzma
import struct
from pathlib import Path

DICTIONARY = 64 << 20
KERNEL_LIMIT = 256 << 20


def main():
    parser = argparse.ArgumentParser(prog='pack-tb321fu-kernel.py')
    parser.add_argument('kernel', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    kernel = args.kernel.read_bytes()
    if kernel[:4] != struct.pack('<I', 0xfeedfacf):
        raise SystemExit(f'{args.kernel} is not a 64 bit Mach-O')
    if len(kernel) > KERNEL_LIMIT:
        raise SystemExit(f'{args.kernel} is {len(kernel)} bytes, past the {KERNEL_LIMIT} bytes DarwinBoot reads')

    alone = lzma.compress(kernel, format=lzma.FORMAT_ALONE,
                          filters=[{'id': lzma.FILTER_LZMA1, 'preset': 9, 'dict_size': DICTIONARY}])
    stream = alone[:5] + struct.pack('<Q', len(kernel)) + alone[13:]
    packed = struct.pack('<8sIIQQ', b'DBKLZMA1', 1, 0, len(kernel), len(stream)) + stream

    properties, dictionary = alone[0], struct.unpack_from('<I', alone, 1)[0]
    decoder = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=[{
        'id': lzma.FILTER_LZMA1, 'dict_size': dictionary, 'lc': properties % 9, 'lp': properties // 9 % 5,
        'pb': properties // 45}])
    expanded = decoder.decompress(packed[32 + 13:])
    if expanded != kernel or not decoder.eof or decoder.unused_data:
        raise SystemExit('the stream does not expand to the kernel')

    args.out.write_bytes(packed)
    print(json.dumps({'kernel': args.kernel.name, 'kernel_bytes': len(kernel),
                      'kernel_sha256': hashlib.sha256(kernel).hexdigest(), 'lzma': args.out.name,
                      'lzma_bytes': len(packed), 'lzma_sha256': hashlib.sha256(packed).hexdigest(),
                      'expanded_sha256': hashlib.sha256(expanded).hexdigest(), 'properties': properties,
                      'dictionary': dictionary}, indent=2))


if __name__ == '__main__':
    main()
