# SPDX-License-Identifier: GPL-2.0-or-later
import os
import re
import struct
import subprocess
import tomllib
from dataclasses import dataclass
from pathlib import Path

EFI_TYPES = {0: 'Reserv', 3: 'BsCode', 4: 'BsData', 5: 'RtCode', 6: 'RtData', 7: 'Conv', 11: 'MmIO'}
WRITABLE = {'Conv', 'BsCode', 'BsData', 'RtCode', 'RtData', 'LdCode', 'LdData'}

LIB_ROW = re.compile(r'\{"(\w+)",\s*(0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+),\s*(\w+),\s*(\w+),\s*(\w+),\s*(\w+),\s*(\w+)\}')
STOCK_NODE = re.compile(r'memory@[0-9A-Fa-f]+ \{(.*?)\};', re.S)


@dataclass(frozen=True)
class Region:
    name: str
    base: int
    size: int
    kind: str
    hob: str = ''
    no_map: bool = True

    @property
    def end(self):
        return self.base + self.size

    def overlaps(self, other):
        return self.base < other.end and other.base < self.end


def dtc(source, *args, fmt_in='dtb', fmt_out='dts'):
    command = ['dtc', '-q', '-I', fmt_in, '-O', fmt_out, *args]
    if isinstance(source, (bytes, bytearray)):
        return subprocess.run(command, input=source, capture_output=True, check=True).stdout
    return subprocess.run([*command, str(source)], capture_output=True, check=True).stdout


def board_regions(memory_map_c):
    text = Path(memory_map_c).read_text()
    rows = LIB_ROW.findall(text)
    expected = text.count('{"')
    if len(rows) != expected:
        raise SystemExit(f'{memory_map_c}: {expected} rows, {len(rows)} parsed')
    return [Region(name, int(base, 16), int(size, 16), kind, hob) for name, base, size, hob, _, _, kind, _ in rows]


def stock_memmap_dtb(xbl_config):
    image = Path(xbl_config).read_bytes()
    offset = 0
    while (offset := image.find(b'\xd0\x0d\xfe\xed', offset)) >= 0:
        size = struct.unpack('>I', image[offset + 4:offset + 8])[0]
        blob = image[offset:offset + size]
        if 0x100 < size <= len(image) - offset and b'UEFI_FD' in blob:
            return blob
        offset += 4
    raise SystemExit(f'{xbl_config}: no memory map device tree')


def stock_regions(xbl_config):
    text = dtc(stock_memmap_dtb(xbl_config)).decode()
    regions = []
    for block in STOCK_NODE.findall(text):
        name = re.search(r'MemLabel = "([^"]+)"', block)
        reg = re.search(r'\breg = <([^>]*)>', block)
        if not name or not reg:
            raise SystemExit(f'{xbl_config}: memory node without MemLabel or reg')
        kind = re.search(r'MemoryType = \[([0-9a-f]+)\]', block)
        for base, size in pairs(cells(reg.group(1))):
            regions.append(Region(name.group(1), base, size, EFI_TYPES.get(int(kind.group(1), 16), '?') if kind else '?'))
    return regions


def node_body(text, pattern):
    match = re.search(r'\n\t(?:[\w-]+: )?' + pattern + r' \{(.*?)\n\t\};', text, re.S)
    return match.group(1) if match else None


def cells(value):
    return [int(cell, 16) for cell in value.split()]


def pairs(values):
    return [((values[i] << 32) | values[i + 1], (values[i + 2] << 32) | values[i + 3]) for i in range(0, len(values) - 3, 4)]


def reserved_regions(dts_text):
    body = node_body(dts_text, 'reserved-memory')
    if body is None:
        raise SystemExit('no /reserved-memory node')
    regions = []
    for name, block in re.findall(r'\n\t\t(?:[\w-]+: )?([\w,.+-]+(?:@(?:0x)?[0-9a-fA-F]+)?) \{(.*?)\n\t\t\};', body, re.S):
        reg = re.search(r'\breg = <([^>]*)>', block)
        if not reg:
            continue
        for base, size in pairs(cells(reg.group(1))):
            if size:
                regions.append(Region(name.split('@')[0], base, size, 'Reserv', no_map='no-map;' in block))
    return sorted(set(regions), key=lambda r: (r.base, r.name))


def memory_ranges(dts_text):
    ranges = []
    for block in re.findall(r'\n\t(?:[\w-]+: )?memory(?:@[0-9a-fA-F]+)? \{(.*?)\n\t\};', dts_text, re.S):
        if 'device_type = "memory"' not in block:
            continue
        reg = re.search(r'\breg = <([^>]*)>', block)
        ranges += [(base, size) for base, size in pairs(cells(reg.group(1))) if size]
    return ranges


def contiguous_runs(ranges):
    runs = []
    for base, size in sorted(ranges):
        if runs and runs[-1][0] + runs[-1][1] == base:
            runs[-1][1] += size
        else:
            runs.append([base, size])
    return [tuple(run) for run in runs]


def compile_dts(source, include_dirs):
    args = []
    for directory in include_dirs:
        args += ['-i', str(directory)]
    return dtc(source, *args, fmt_in='dts', fmt_out='dts').decode()


def adt_node(blob, at=0):
    count, children = struct.unpack_from('<II', blob, at)
    at += 8
    properties = {}
    for _ in range(count):
        name, size = struct.unpack_from('<32sI', blob, at)
        at += 36
        size &= 0x7fffffff
        key = name.rstrip(b'\0').decode()
        if key in properties:
            raise SystemExit(f'the ADT repeats the property {key} in one node')
        properties[key] = blob[at:at + size]
        at += size + (-size % 4)
    nodes = []
    for _ in range(children):
        child, at = adt_node(blob, at)
        nodes.append(child)
    return (properties, nodes), at


def adt_child(node, name):
    found = [child for child in node[1] if child[0].get('name', b'').rstrip(b'\0') == name.encode()]
    if len(found) != 1:
        raise SystemExit(f'the ADT has {len(found)} {name} nodes')
    return found[0]


def payload_efi(payload, scratch):
    copied = subprocess.run(['mcopy', '-i', str(payload), '-s', '::/EFI', str(scratch)], capture_output=True, text=True,
                            env=dict(os.environ, MTOOLS_SKIP_CHECK='1'))
    if copied.returncode != 0:
        raise SystemExit(f'mcopy of {payload} failed ({copied.returncode}): {copied.stderr.strip()}')
    unixnu = Path(scratch) / 'EFI/UniXNU'
    return unixnu, tomllib.loads((unixnu / 'unixnu.toml').read_text())
