#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
import lzma
import re
import struct
import sys
import tomllib
import uuid
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tb321fu_guard import REQUIRED, SEC_LIBRARIES, STORAGE_USERS, fdf_infs, inf_facts, judge, package_roots, pins, storage_guids

DEAD_MAN, LANDINGS = '/Tb321fuDeadManDxe.inf', ('bootloader', 'system')
LZMA_GUID = uuid.UUID('ee4e5898-3914-4259-9d6e-dc7bd79403cf')
FILE_TYPES = {0x01: 'RAW', 0x02: 'FREEFORM', 0x03: 'SEC', 0x04: 'PEI_CORE', 0x05: 'DXE_CORE', 0x06: 'PEIM', 0x07: 'DRIVER',
              0x08: 'COMBINED', 0x09: 'APPLICATION', 0x0A: 'MM', 0x0B: 'FV_IMAGE', 0xF0: 'PAD'}
SECTION_COMPRESSION, SECTION_GUID, SECTION_PE32, SECTION_PIC, SECTION_TE = 0x01, 0x02, 0x10, 0x11, 0x12
SECTION_UI, SECTION_FV, SECTION_FREEFORM_GUID, SECTION_RAW = 0x15, 0x17, 0x18, 0x19
DATA_FILES = {'RAW', 'FREEFORM'}
CODE_SECTIONS = {SECTION_PE32, SECTION_PIC, SECTION_TE}
KNOWN_SECTIONS = CODE_SECTIONS | {SECTION_COMPRESSION, SECTION_GUID, 0x13, 0x14, 0x15, 0x17, 0x18, 0x19, 0x1B, 0x1C}
TE_MACHINES = {0x014C, 0x0200, 0x01C2, 0x01C4, 0x0EBC, 0x5064, 0x6264, 0x8664, 0xAA64}
EFI_SUBSYSTEMS = {10, 11, 12, 13}


class Volume:
    def __init__(self):
        self.files = []
        self.failures = []


def align(value, boundary):
    return (value + boundary - 1) // boundary * boundary


def embedded_image(data):
    for match in re.finditer(b'MZ', data):
        at = match.start()
        if at + 0x40 <= len(data):
            header = at + struct.unpack_from('<I', data, at + 0x3C)[0]
            if header + 4 <= len(data) and data[header:header + 4] == b'PE\0\0':
                return at
    for match in re.finditer(b'VZ', data):
        at = match.start()
        if at + 40 <= len(data):
            machine, sections, subsystem = struct.unpack_from('<HBB', data, at + 2)
            if machine in TE_MACHINES and 0 < sections <= 96 and subsystem in EFI_SUBSYSTEMS:
                return at
    return None


def parse_sections(data, depth, volume, entry):
    offset = 0
    while offset < len(data):
        if len(data) - offset < 4:
            volume.failures.append(f'{entry["guid"]}: truncated section header at {offset:#x}')
            return
        size = int.from_bytes(data[offset:offset + 3], 'little')
        kind = data[offset + 3]
        header = 4
        if size == 0xFFFFFF:
            size = struct.unpack_from('<I', data, offset + 4)[0]
            header = 8
        if size < header or offset + size > len(data):
            volume.failures.append(f'{entry["guid"]}: section at {offset:#x} has size {size:#x}')
            return
        body = data[offset + header:offset + size]
        entry['sections'].append(kind)
        if kind not in KNOWN_SECTIONS:
            volume.failures.append(f'{entry["guid"]}: section kind {kind:#x} this check does not open')
            return
        if kind in CODE_SECTIONS:
            entry['code'].append(body)
        elif kind == SECTION_RAW:
            entry['data'].append(body)
        elif kind == SECTION_FREEFORM_GUID:
            entry['data'].append(body[16:])
        if kind == SECTION_UI and entry['name'] is None:
            entry['name'] = body.decode('utf-16-le').rstrip('\x00')
        elif kind == SECTION_FV:
            parse_fv(body, depth + 1, volume)
        elif kind == SECTION_GUID:
            definition = uuid.UUID(bytes_le=bytes(body[:16]))
            data_offset, attributes = struct.unpack_from('<HH', body, 16)
            inner = body[data_offset - header:]
            if definition == LZMA_GUID:
                inner = lzma.decompress(inner, format=lzma.FORMAT_ALONE)
            elif attributes & 0x01:
                volume.failures.append(f'{entry["guid"]}: GUIDed section {definition} needs processing this check cannot do')
                return
            parse_sections(inner, depth, volume, entry)
        elif kind == SECTION_COMPRESSION:
            volume.failures.append(f'{entry["guid"]}: compression section this check cannot open')
            return
        offset = align(offset + size, 4)


def parse_fv(data, depth, volume):
    if len(data) < 64 or data[40:44] != b'_FVH':
        volume.failures.append(f'firmware volume at depth {depth}: signature missing')
        return
    length = struct.unpack_from('<Q', data, 32)[0]
    if length > len(data):
        volume.failures.append(f'firmware volume at depth {depth}: length {length:#x} past its data')
        return
    offset = struct.unpack_from('<H', data, 48)[0]
    extension = struct.unpack_from('<H', data, 52)[0]
    if extension:
        offset = extension + struct.unpack_from('<I', data, extension + 16)[0]
    offset = align(offset, 8)
    while offset + 24 <= length:
        name = data[offset:offset + 16]
        if name == b'\xff' * 16:
            if data[offset:length].strip(b'\xff'):
                volume.failures.append(f'firmware volume at depth {depth}: data after free space at {offset:#x}')
            return
        kind = data[offset + 18]
        size = int.from_bytes(data[offset + 20:offset + 23], 'little')
        header = 24
        if data[offset + 19] & 0x01:
            size = struct.unpack_from('<Q', data, offset + 24)[0]
            header = 32
        if size < header or offset + size > length:
            volume.failures.append(f'firmware volume at depth {depth}: FFS file at {offset:#x} has size {size:#x}')
            return
        entry = {'guid': str(uuid.UUID(bytes_le=bytes(name))), 'type': FILE_TYPES.get(kind, hex(kind)), 'depth': depth,
                 'name': None, 'sections': [], 'code': [], 'data': []}
        if kind != 0xF0:
            volume.files.append(entry)
            if entry['type'] == 'RAW':
                entry['data'].append(data[offset + header:offset + size])
            else:
                parse_sections(data[offset + header:offset + size], depth, volume, entry)
        offset = align(offset + size, 8)


def makefile_field(text, key):
    match = re.search(r'^' + key + r' = (.*)$', text, re.M)
    return match.group(1).strip() if match else None


def build_index(build):
    by_guid, by_dir = {}, {}
    for makefile in build.rglob('GNUmakefile'):
        text = makefile.read_text(errors='replace')
        directory, name = makefile_field(text, 'MODULE_DIR'), makefile_field(text, 'MODULE_FILE')
        if not directory or not name:
            continue
        block = text.split('STATIC_LIBRARY_FILES =', 1)[1].split('\n\n', 1)[0] if 'STATIC_LIBRARY_FILES =' in text else ''
        record = {'inf': Path(directory) / name, 'relative': f'{makefile_field(text, "MODULE_RELATIVE_DIR")}/{name}',
                  'libraries': re.findall(r'\$\(BIN_DIR\)/(\S+)\.lib', block)}
        by_dir[str(makefile.parent.relative_to(build))] = record
        guid = makefile_field(text, 'MODULE_GUID')
        if guid:
            by_guid.setdefault(guid.lower(), record)
    return by_guid, by_dir


def landing(files, modules, wanted):
    code = [body for entry in files if (modules.get(entry['guid']) or {}).get('relative', '').endswith(DEAD_MAN)
            for body in entry['code']]
    found = sorted({word for word in LANDINGS for body in code if b'tb321fu-landing=' + word.encode() + b'\0' in body})
    failures = [] if found == [wanted] else [f'the dead man driver lands in {" and ".join(found) or "nothing named"}, '
                                             f'board.toml asks for {wanted}']
    return found[0] if len(found) == 1 else None, failures


def main():
    parser = argparse.ArgumentParser(prog='check-tb321fu-fv.py')
    parser.add_argument('fd', type=Path)
    parser.add_argument('--device', type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument('--uefi', type=Path, required=True)
    parser.add_argument('--tree', type=Path, required=True)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--record', type=Path)
    args = parser.parse_args()

    volume = Volume()
    parse_fv(args.fd.read_bytes(), 0, volume)
    failures = volume.failures
    roots = package_roots(args.device, args.uefi, args.tree)
    upstream = pins(args.device)
    guids = storage_guids(roots)
    fdf = set(fdf_infs(args.uefi / 'Platforms/Lenovo/tb321fuPkg/tb321fu.fdf', roots, failures))
    modules, libraries = build_index(args.build)

    listing = []
    for entry in volume.files:
        for body in entry['data']:
            at = embedded_image(body)
            if at is not None:
                failures.append(f'{entry["guid"]} {entry["name"]}: data at {at:#x} holds an EFI image')
        if entry['type'] == 'FV_IMAGE':
            listing.append({**entry, 'inf': None, 'libraries': []})
            continue
        if entry['type'] in DATA_FILES:
            if CODE_SECTIONS & set(entry['sections']):
                failures.append(f'{entry["guid"]} {entry["name"]}: {entry["type"]} file with code')
            listing.append({**entry, 'inf': None, 'libraries': []})
            continue
        module = modules.get(entry['guid'])
        if module is None or module['relative'] not in fdf:
            failures.append(f'{entry["guid"]} {entry["name"]}: in the FD, not built from the FDF')
            listing.append({**entry, 'inf': None, 'libraries': []})
            continue
        failures += judge(module['relative'], inf_facts(module['inf']), upstream)
        references = sorted(name for name, value in guids.items() if any(value in body for body in entry['code']))
        stray = [name for name in references if name not in STORAGE_USERS.get(module['relative'], ())]
        if stray:
            failures.append(f'{module["relative"]}: its image names {", ".join(stray)}, which its storage list does not allow')
        linked = []
        for library in module['libraries']:
            record = libraries.get(str(Path(library).parent.parent))
            if record is None:
                failures.append(f'{module["relative"]}: library {library} has no build record')
                continue
            failures += judge(record['relative'], inf_facts(record['inf']), upstream)
            linked.append(record['relative'])
        listing.append({**entry, 'inf': module['relative'], 'libraries': linked, 'storage': references})
    present = {item['inf'] for item in listing}
    for inf in REQUIRED:
        if inf not in present:
            failures.append(f'{inf}: not in the FD')
    sec = next((item for item in listing if item['type'] == 'SEC'), None)
    for library in SEC_LIBRARIES:
        if sec is None or library not in sec['libraries']:
            failures.append(f'SEC does not link {library}')

    board = tomllib.loads((args.device / 'board.toml').read_text())
    land = board['firmware']['defines']['DEAD_MAN_LAND_SYSTEM']
    lands, found = landing(volume.files, modules, {'TRUE': 'system', 'FALSE': 'bootloader'}.get(land, land))
    failures = sorted(set(failures + found))
    listing = [{key: value for key, value in item.items() if key not in ('code', 'data')} for item in listing]
    result = {'result': 'FAIL' if failures else 'PASS', 'fd': str(args.fd), 'fd_bytes': args.fd.stat().st_size,
              'landing': lands, 'modules': listing, 'failures': failures}
    if args.record:
        args.record.write_text(json.dumps(result, indent=2) + '\n')
    for item in listing:
        storage = f' storage: {", ".join(item["storage"])}' if item.get('storage') else ''
        print(f'{"  " * item["depth"]}{item["type"]:12} {item["guid"]} {item["name"] or "-"} {item["inf"] or ""}{storage}')
    for failure in failures:
        print(f'fv guard: {failure}', file=sys.stderr)
    libraries_checked = len({lib for item in listing for lib in item['libraries']})
    print(f'fv guard: {result["result"]}, {sum(1 for m in listing if m["inf"])} modules and {libraries_checked} libraries in the FD')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
