# SPDX-License-Identifier: GPL-2.0-or-later
import os
import re
import tomllib
import uuid
from pathlib import Path

REQUIRED = [
    'UniXNUPkg/Application/UniXNU/UniXNU.inf',
    'UniXNUPkg/Driver/UniXNUDxe/UniXNUDxe.inf',
    'UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf',
    'DarwinBootPkg/Driver/DarwinBoot.inf',
    'MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf',
    'MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf',
    'FatPkg/EnhancedFatDxe/Fat.inf',
    'MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf',
    'SiliciumPkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf',
    'tb321fuPkg/Drivers/Tb321fuDeadManDxe/Tb321fuDeadManDxe.inf',
]
DENIED = {
    'UFSDxe', 'SdccDxe', 'UsbMassStorageDxe', 'UsbMsdDxe', 'NvmExpressDxe', 'AtaBusDxe', 'AtaAtapiPassThruDxe',
    'ScsiBus', 'ScsiDisk', 'SdDxe', 'EmmcDxe', 'SdMmcPciHcDxe', 'UfsPassThruDxe', 'RamDiskDxe', 'MassStorage',
    'UFPLoader', 'ufpdevicefw', 'RamManagerDxe', 'DisplayDxe',
}
LAYERED = {
    'UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf': 'unixnu',
    'UniXNUPkg/Library/UniXNULib/UniXNULib.inf': 'unixnu',
    'MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf': 'uefi',
}
READ_AT = {'unixnu': '0c1bac3d51a3009dca1708b15a5198f4b43d057a', 'uefi': '66421cb7bb5694843aec8de1ca3d1de4c20cca38'}
STORAGE = {
    'gEfiBlockIoProtocolGuid', 'gEfiBlockIo2ProtocolGuid', 'gEfiBlockIoCryptoProtocolGuid', 'gEfiEraseBlockProtocolGuid',
    'gEfiStorageSecurityCommandProtocolGuid', 'gEfiScsiIoProtocolGuid', 'gEfiExtScsiPassThruProtocolGuid',
    'gEfiScsiPassThruProtocolGuid', 'gEfiNvmExpressPassThruProtocolGuid', 'gEfiSdMmcPassThruProtocolGuid',
    'gEfiAtaPassThruProtocolGuid', 'gEdkiiUfsHostControllerProtocolGuid', 'gEfiUfsDeviceConfigProtocolGuid',
}
PRODUCING = {'PRODUCES', 'SOMETIMES_PRODUCES', 'BY_START', 'UNDEFINED'}
GUID_DECS = ['MdePkg/MdePkg.dec', 'MdeModulePkg/MdeModulePkg.dec']
RETIRED = {'gEfiScsiPassThruProtocolGuid': uuid.UUID('a59e8fcf-bda0-43bb-90b1-d3732ecaa877')}
BLOCK_IO = {'gEfiBlockIoProtocolGuid'}
BLOCK_IO_BOTH = {'gEfiBlockIoProtocolGuid', 'gEfiBlockIo2ProtocolGuid'}
BOOT_MANAGER = {'gEfiBlockIoProtocolGuid', 'gEfiNvmExpressPassThruProtocolGuid'}
SEC_LIBRARIES = [
    'tb321fuPkg/Library/PlatformSecLib/PlatformSecLib.inf',
    'tb321fuPkg/Library/PlatformPeiLib/PlatformPeiLib.inf',
    'tb321fuPkg/Library/DeadManLib/DeadManLib.inf',
]
STORAGE_USERS = {
    'UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf': BLOCK_IO,
    'UniXNUPkg/Application/UniXNU/UniXNU.inf': BLOCK_IO,
    'MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf': BLOCK_IO_BOTH,
    'MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf': BLOCK_IO_BOTH,
    'FatPkg/EnhancedFatDxe/Fat.inf': BLOCK_IO,
    'DarwinBootPkg/Driver/DarwinBoot.inf': BLOCK_IO,
    'PcBdsPkg/MsBootPolicy/MsBootPolicy.inf': BLOCK_IO,
    'MdeModulePkg/Universal/BdsDxe/BdsDxe.inf': BOOT_MANAGER,
    'MdeModulePkg/Application/BootManagerMenuApp/BootManagerMenuApp.inf': BOOT_MANAGER,
}
INF_LINE = re.compile(r'\s*INF\s+((?:[\w.]+\s*=\s*\S+\s+)*)(\S+\.inf)\b')
INCLUDE_LINE = re.compile(r'\s*!include\s+(\S+)')
GUID_LINE = re.compile(r'^\s*(\w+)\s*=\s*\{\s*(0x[0-9A-Fa-f]+)\s*,\s*(0x[0-9A-Fa-f]+)\s*,\s*(0x[0-9A-Fa-f]+)\s*,\s*\{([^}]*)\}\s*\}', re.M)


def package_roots(device, uefi, tree):
    board = tomllib.loads((device / 'board.toml').read_text())
    edk2 = Path(os.environ.get('TB321FU_EDK2') or uefi / 'Mu_Basecore')
    fields = {'uefi': str(uefi), 'tree': str(tree), 'edk2': str(edk2)}
    return [Path(item.format(**fields)) for item in board['firmware']['packages']]


def pins(device):
    return tomllib.loads((device / 'upstream.toml').read_text())


def storage_guids(roots):
    found = {}
    for dec in GUID_DECS:
        path = resolve(dec, roots)
        if path is None:
            raise SystemExit(f'{dec} not found in the package paths')
        for name, data1, data2, data3, rest in GUID_LINE.findall(path.read_text(errors='replace')):
            if name in STORAGE:
                tail = bytes(int(byte, 16) for byte in rest.split(','))
                fields = (int(data1, 16), int(data2, 16), int(data3, 16), tail[0], tail[1], int.from_bytes(tail[2:], 'big'))
                found[name] = uuid.UUID(fields=fields).bytes_le
    for name, value in RETIRED.items():
        found.setdefault(name, value.bytes_le)
    missing = STORAGE - set(found)
    if missing:
        raise SystemExit(f'no GUID value for {", ".join(sorted(missing))} in {", ".join(GUID_DECS)}')
    return found


def resolve(relative, roots, base=None):
    candidates = ([base] if base else []) + roots
    return next((root / relative for root in candidates if (root / relative).is_file()), None)


def sections(text):
    result = {}
    current = None
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith('#'):
            continue
        header = re.fullmatch(r'\[([^\]]+)\]', line)
        if header:
            current = header.group(1).split(',')[0].strip().split('.')[0]
            result.setdefault(current, [])
            continue
        if current:
            result[current].append(raw)
    return result


def inf_facts(path):
    text = path.read_text(errors='replace')
    parts = sections(text)
    name = re.search(r'^\s*BASE_NAME\s*=\s*(\S+)', text, re.M)
    guid = re.search(r'^\s*FILE_GUID\s*=\s*([0-9A-Fa-f-]{36})', text, re.M)
    produced = set()
    for line in parts.get('Protocols', []):
        protocol, _, usage = line.partition('##')
        protocol = protocol.strip().split('|')[0].strip()
        tags = set(re.findall(r'[A-Z_]+', usage))
        if protocol in STORAGE and (not tags or tags & PRODUCING):
            produced.add(protocol)
    return {'name': name.group(1) if name else path.stem, 'guid': guid.group(1).lower() if guid else None,
            'binary': 'Binaries' in parts, 'produces': sorted(produced)}


def fdf_infs(fdf, roots, failures):
    found = []
    for raw in fdf.read_text().splitlines():
        include = INCLUDE_LINE.match(raw)
        if include:
            path = resolve(include.group(1), roots, fdf.parent)
            if path is None:
                failures.append(f'{fdf.name}: include {include.group(1)} does not resolve')
            else:
                found += fdf_infs(path, roots, failures)
            continue
        match = INF_LINE.match(raw)
        if match:
            found.append(match.group(2))
        elif re.match(r'\s*INF\b', raw):
            failures.append(f'{fdf.name}: unparsed INF line: {raw.strip()}')
    return found


def judge(inf, facts, upstream):
    failures = []
    if 'Binaries/' in inf or facts['binary']:
        failures.append(f'{inf}: binary module')
    if facts['name'] in DENIED:
        failures.append(f'{inf}: hardware storage or vendor module {facts["name"]}')
    if facts['produces']:
        source = LAYERED.get(inf)
        if source is None:
            failures.append(f'{inf}: produces {", ".join(facts["produces"])}')
        elif upstream[source]['commit'] != READ_AT[source]:
            failures.append(f'{inf}: allowed as layered at {source} {READ_AT[source][:8]}, the pin is now '
                            f'{upstream[source]["commit"][:8]}: read it again')
    return failures
