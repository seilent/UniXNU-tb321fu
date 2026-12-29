#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import re
import struct
import sys
import zlib
from pathlib import Path

BLOCK = 4096
LOG = struct.Struct('<8sIIQQ8I')
RECORD = struct.Struct('<8sQ10I2Q32s')
HEAD, HEAD_BLOCKS, HEAD_BYTES = struct.Struct('<8sQ2I'), 17, 65536
PANIC_BLOCKS = 2 * HEAD_BLOCKS
SPAN_BYTES = 1048576
SPAN_BLOCKS = PANIC_BLOCKS + 1 + SPAN_BYTES // BLOCK
FORMAT_565, STORED, DEFLATED = 1, 0, 1


def window(blob):
    if len(blob) < BLOCK:
        raise SystemExit('the file is shorter than one block')
    magic, version, _, boot, _, blocks, _, _, _, first, size, count, _ = LOG.unpack_from(blob)
    if magic != b'SHLOG001' or version < 2:
        raise SystemExit('block 0 holds no SHLOG001 header of version 2 or later')
    if blocks * BLOCK != len(blob):
        raise SystemExit(f'the header names {blocks} blocks, the file holds {len(blob) / BLOCK:g}')
    if first + size * count > blocks:
        raise SystemExit('the header\'s slots end past the window')
    return boot, first + size * count, blocks


def records(blob):
    boot, block, blocks = window(blob)
    other = 0
    found = []
    while block < blocks:
        fields = RECORD.unpack_from(blob, block * BLOCK)
        if fields[0] != b'TBPIC001' or fields[1] != boot:
            other += fields[0] == b'TBPIC001'
            block += 1
            continue
        number, uptime, width, height, form, packing, raw, packed, crc, torn = fields[2:12]
        found.append((block, number, uptime, width, height, form, packing, raw, packed, crc, torn, fields[14]))
        block += 1 + (packed + BLOCK - 1) // BLOCK
    return found, other


def head(blob):
    boot, _, blocks = window(blob)
    at = (blocks - HEAD_BLOCKS) * BLOCK
    magic, owner, size, whole = HEAD.unpack_from(blob, at)
    if magic != b'TBHEAD01' or owner != boot or not 0 < size <= HEAD_BYTES:
        return None, False
    return blob[at + BLOCK:at + BLOCK + size], bool(whole)


def panic(blob):
    boot, _, blocks = window(blob)
    at = (blocks - PANIC_BLOCKS) * BLOCK
    magic, owner, size, uptime = HEAD.unpack_from(blob, at)
    if magic != b'TBPANIC1' or not 0 < size <= HEAD_BYTES:
        return None, 0, False
    return re.sub(rb'(?m)^ECID: .*$', b'ECID: left out', blob[at + BLOCK:at + BLOCK + size]), uptime, owner == boot


def span(blob):
    boot, _, blocks = window(blob)
    at = (blocks - SPAN_BLOCKS) * BLOCK
    magic, owner, size, uptime = HEAD.unpack_from(blob, at)
    if magic != b'TBSPAN01' or owner != boot or not 0 < size <= SPAN_BYTES:
        return None, 0
    return blob[at + BLOCK:at + BLOCK + size], uptime


def pixels(blob, record):
    block, _, _, width, height, form, packing, raw, packed, crc, _, _ = record
    data = blob[(block + 1) * BLOCK:(block + 1) * BLOCK + packed]
    if len(data) != packed or not packed:
        return None, 'its data ends past the window'
    if zlib.crc32(data) != crc:
        return None, f'its data has the CRC {zlib.crc32(data):08x}, the record {crc:08x}'
    if (form != FORMAT_565 or packing not in (STORED, DEFLATED) or not 0 < width <= 4096 or not 0 < height <= 4096 or
            raw != width * height * 2):
        return None, f'format {form}, packing {packing}, {width} by {height}, {raw} bytes'
    if packing == DEFLATED:
        try:
            stream = zlib.decompressobj()
            data = stream.decompress(data, raw + 1)
        except zlib.error as error:
            return None, f'its data does not unpack: {error}'
    return (data, '') if len(data) == raw else (None, f'its data unpacks to {len(data)} bytes, not {raw}')


def png(width, height, data):
    red = bytes((value * 255 + 15) // 31 for value in range(32))
    green = bytes((value * 255 + 31) // 63 for value in range(64))
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for value in struct.unpack_from(f'<{width}H', data, y * width * 2):
            rows += bytes((red[value >> 11], green[value >> 5 & 63], red[value & 31]))

    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(bytes(rows), 6)) + chunk(b'IEND', b''))


def main():
    parser = argparse.ArgumentParser(prog='read-tb321fu-pictures.py')
    parser.add_argument('log', type=Path, help='log.bin of microos-unixnu-log read')
    parser.add_argument('out', type=Path, help='directory for the PNG files')
    args = parser.parse_args()
    blob = args.log.read_bytes()
    found, other = records(blob)
    args.out.mkdir(parents=True, exist_ok=True)
    first, whole = head(blob)
    (args.out / 'head.txt').unlink(missing_ok=True)
    if first is None:
        print("the window holds no first lines of this boot's kernel log")
    else:
        (args.out / 'head.txt').write_bytes(first)
        print(f"the first {len(first)} bytes of this boot's kernel log: {args.out / 'head.txt'}"
              f'{"" if whole else ", not the full 64 KiB"}')
    text, uptime, own = panic(blob)
    (args.out / 'panic.txt').unlink(missing_ok=True)
    if text is None:
        print('the window holds no panic')
    else:
        (args.out / 'panic.txt').write_bytes(text)
        print(f'the panic of {"this" if own else "an earlier"} boot, {uptime} s after its log began: '
              f'{args.out / "panic.txt"}')
    middle, uptime = span(blob)
    (args.out / 'middle.txt').unlink(missing_ok=True)
    if middle is None:
        print('the window holds no lines of this boot after the first 64 KiB')
    else:
        (args.out / 'middle.txt').write_bytes(middle)
        print(f"{len(middle)} bytes of this boot's kernel log after the first 64 KiB, to {uptime} s of uptime: "
              f"{args.out / 'middle.txt'}")
    bad = 0
    for record in found:
        block, number, uptime, width, height, _, _, raw, packed, _, torn, name = record
        name = re.sub(r'[^A-Za-z0-9-]', '_', name.split(b'\0', 1)[0].decode('ascii', 'replace')) or 'unnamed'
        data, why = pixels(blob, record)
        if data is None:
            bad += 1
            print(f'picture {number} {name} at block {block}: {why}')
            continue
        path = args.out / f'{number:02}-{name}.png'
        path.write_bytes(png(width, height, data))
        print(f'picture {number} {name}: {width} by {height} at {uptime} ms, {packed} of {raw} bytes, torn {torn}, '
              f'{path}')
    print(f'{len(found) - bad} pictures of this boot written, {bad} refused, {other} records of other boots left out')
    sys.exit(1 if bad or not (found or first or text or middle) else 0)


if __name__ == '__main__':
    main()
