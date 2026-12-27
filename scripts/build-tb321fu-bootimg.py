#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import gzip
import hashlib
import json
import re
import struct
import subprocess
import sys
import tempfile
import tomllib
import zlib
from pathlib import Path

DEVICE = Path(__file__).resolve().parents[1]
GATES = [
    (['-t', 's', '/', 'region_country'], 'PRC'),
    (['-t', 'x', '/', 'qcom,msm-id'], '241 20000'),
    (['-t', 'x', '/', 'qcom,board-id'], '0 0'),
    (['-t', 's', '/soc/cache-controller@25000000', 'compatible'], None),
    (['-t', 's', '/__symbols__', 'spmi_bus'], None),
]
SYSTEM_WORDS = b'tb321fu-hold=1', b'title = "MicroOS"'
AVB_FOOTER = b'AVBf'
AVB_TAIL = 65536 + 4096
TABLE_MAGIC = 0xd7b7ab1e
ONE_BOOT = re.compile(rb'(?<![\w-])(?:data-reset|uefi-watchdog-hang|tb321fu-heat-test)(?![\w-])')


def run(command):
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True)
    if result.returncode != 0:
        said = result.stderr.strip() or result.stdout.strip()
        raise SystemExit(f'{" ".join(map(str, command[:2]))} failed ({result.returncode}): {said}')
    return result.stdout


def checked_firmware(record):
    for name in ('build-guard.json', 'memory-map.json', 'fv-modules.json'):
        result = json.loads((record / name).read_text())['result']
        if result != 'PASS':
            raise SystemExit(f'{record / name} says {result}')
    firmware = (record / 'SILICIUM_UEFI.fd').read_bytes()
    if sha256(firmware) != json.loads((record / 'firmware.json').read_text())['fd_sha256']:
        raise SystemExit(f'{record / "SILICIUM_UEFI.fd"} is not the FD firmware.json records')
    return firmware


def landing_failure(ramdisk, landing):
    if not ramdisk:
        return None
    named = next((word for word in SYSTEM_WORDS if word in ramdisk), None)
    if (named is not None) == (landing == 'system'):
        return None
    return (f'the firmware lands in the {landing} and the payload holds ' +
            (repr(named.decode()) if named else 'none of ' + ', '.join(repr(word.decode()) for word in SYSTEM_WORDS)))


def recovery_failures(ramdisk, landing):
    failures = [] if landing == 'system' else [f'the firmware lands in the {landing}']
    return failures + [f'the payload holds {word.decode()}' for word in sorted(set(ONE_BOOT.findall(ramdisk)))]


def overlay_failures(overlay, pin):
    if sha256(overlay) != pin:
        return [f'the overlay table is {sha256(overlay)[:12]}, board.toml pins {pin[:12]}']
    if len(overlay) != 4096 or struct.unpack_from('>I', overlay)[0] != TABLE_MAGIC:
        return ['the overlay is no 4096 byte table']
    total, count = struct.unpack_from('>I', overlay, 4)[0], struct.unpack_from('>I', overlay, 16)[0]
    return [] if count == 1 and total <= len(overlay) else [f'the overlay table holds {count} entries in {total} bytes']


def dtb_gates(dtb):
    failures = []
    for arguments, expected in GATES:
        result = subprocess.run(['fdtget', *arguments[:2], str(dtb), *arguments[2:]], capture_output=True, text=True)
        value = result.stdout.strip()
        if result.returncode != 0 or (expected is not None and value != expected):
            failures.append(f'{" ".join(arguments[2:])}: {value or result.stderr.strip()}')
    return failures


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def unpack_v2(image):
    if image[:8] != b'ANDROID!':
        raise SystemExit('boot image magic missing')
    kernel_size, _, ramdisk_size, _, second_size, _, _, page = struct.unpack_from('<8I', image, 8)
    version = struct.unpack_from('<I', image, 40)[0]
    dtb_size = struct.unpack_from('<I', image, 1648)[0]
    pages = lambda size: -(-size // page) * page
    kernel_at = page
    ramdisk_at = kernel_at + pages(kernel_size)
    second_at = ramdisk_at + pages(ramdisk_size)
    overlay_size, overlay_offset = struct.unpack_from('<IQ', image, 1632)
    overlay_at = second_at + pages(second_size)
    if overlay_offset != (overlay_at if overlay_size else 0):
        raise SystemExit(f'the header puts the overlay at {overlay_offset}, not {overlay_at}')
    dtb_at = overlay_at + pages(overlay_size)
    return {'version': version, 'page': page, 'kernel': image[kernel_at:kernel_at + kernel_size],
            'ramdisk': image[ramdisk_at:ramdisk_at + ramdisk_size], 'dtb': image[dtb_at:dtb_at + dtb_size],
            'overlay': image[overlay_at:overlay_at + overlay_size]}


def main():
    parser = argparse.ArgumentParser(prog='build-tb321fu-bootimg.py')
    parser.add_argument('--unixnu', required=True, type=Path)
    parser.add_argument('--uefi', required=True, type=Path)
    parser.add_argument('--firmware', required=True, type=Path)
    parser.add_argument('--dtb', type=Path)
    parser.add_argument('--ramdisk', required=True)
    parser.add_argument('--avb-key', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    parser.add_argument('--partition', choices=('boot', 'recovery'), default='boot')
    parser.add_argument('--overlay', type=Path)
    args = parser.parse_args()
    for old in (args.out, args.out.with_suffix('.json')):
        old.unlink(missing_ok=True)
    recovery = args.partition == 'recovery'
    if recovery != (args.overlay is not None):
        raise SystemExit('--overlay goes with --partition recovery, and only with it')

    board = tomllib.loads((DEVICE / 'board.toml').read_text())
    config = tomllib.loads((args.uefi / 'Resources/Configs' / f'{board["firmware"]["config"]}.toml').read_text())
    image, fd_config = config['boot_image'], config['uefi_fd']
    avb = board['bootimg']['avb']
    target = board['bootimg']['recovery'] if recovery else {'partition_name': avb['partition_name'],
                                                            'partition_bytes': board['package']['boot_partition_bytes']}
    partition = target['partition_bytes']
    dtb = args.dtb or DEVICE / board['bootimg']['dtb']
    if sha256(dtb.read_bytes()) != board['bootimg']['dtb_sha256']:
        raise SystemExit(f'{dtb} is not the stock device tree board.toml pins ({board["bootimg"]["dtb_sha256"][:12]})')
    stock = dtb.read_bytes()

    firmware = checked_firmware(args.firmware)
    if len(firmware) != fd_config['size']:
        raise SystemExit(f'the FD is {len(firmware):#x} bytes, the config says {fd_config["size"]:#x}')
    ramdisk = b'' if args.ramdisk == 'none' else Path(args.ramdisk).read_bytes()
    landing = json.loads((args.firmware / 'fv-modules.json').read_text())['landing']
    failure = landing_failure(ramdisk, landing)
    if failure:
        raise SystemExit(failure)
    overlay = args.overlay.read_bytes() if recovery else b''
    if recovery:
        failures = recovery_failures(ramdisk, landing) + overlay_failures(overlay, target['overlay_sha256'])
        if failures:
            raise SystemExit('recovery: ' + '; '.join(failures))

    sys.path.insert(0, str(args.unixnu / 'scripts'))
    from unixnu.bootimg import compile_shim, patch_dtb

    with tempfile.TemporaryDirectory(prefix='tb321fu-bootimg-') as scratch_name:
        scratch = Path(scratch_name)
        device_tree = patch_dtb(stock, board['bootimg'].get('dtb_node', []), scratch)
        dtb = scratch / 'image.dtb'
        dtb.write_bytes(device_tree)
        failures = dtb_gates(dtb)
        if failures:
            raise SystemExit('device tree gates: ' + '; '.join(failures))
        shim = compile_shim(DEVICE / 'firmware', fd_config['base'], fd_config['size'], config['boot_shim']['requires_kernel_header'], scratch)
        image_size = struct.unpack_from('<Q', shim, 16)[0]
        ramdisk_pages = -(-len(ramdisk) // image['pagesize']) * image['pagesize']
        margin = board['bootimg']['abl_budget'] - image_size - ramdisk_pages
        if margin <= 0:
            raise SystemExit(f'kernel image_size {image_size} plus ramdisk pages {ramdisk_pages} reach the ABL budget '
                             f'{board["bootimg"]["abl_budget"]}: {-margin} bytes over')
        kernel = gzip.compress(shim + firmware, mtime=0)
        (scratch / 'kernel').write_bytes(kernel)
        (scratch / 'ramdisk').write_bytes(ramdisk)
        unsigned = scratch / 'boot.img'
        run(['mkbootimg', '--header_version', image['header_version'], '--pagesize', image['pagesize'],
             '--base', hex(image['base']), '--kernel_offset', hex(image['kernel_offset']),
             '--ramdisk_offset', hex(image['ramdisk_offset']), '--dtb_offset', hex(image['dtb_offset']),
             '--tags_offset', hex(image['tags_offset']), '--os_version', image['os_version'],
             '--os_patch_level', image['os_patch_level'], '--kernel', scratch / 'kernel', '--ramdisk', scratch / 'ramdisk',
             '--dtb', dtb, '--cmdline', '', '--output', unsigned,
             *(['--recovery_dtbo', args.overlay] if recovery else [])])
        if recovery:
            taken, room = unsigned.stat().st_size, partition - AVB_TAIL
            if taken > room:
                raise SystemExit(f'the image takes {taken} bytes, the partition holds {room}')
            with unsigned.open('r+b') as file:
                file.truncate(room)
        salt = sha256(unsigned.read_bytes())
        run(['avbtool', 'add_hash_footer', '--image', unsigned, '--partition_name', target['partition_name'],
             '--partition_size', partition, '--algorithm', 'SHA256_RSA4096', '--key', args.avb_key,
             '--rollback_index', avb['rollback_index'], '--salt', salt,
             '--prop', f'com.android.build.boot.os_version:{image["os_version"].split(".")[0]}',
             '--prop', f'com.android.build.boot.security_patch:{image["os_patch_level"]}'])
        built = unsigned.read_bytes()
        place = ['--place', partition - AVB_TAIL] if recovery else []
        run([sys.executable, DEVICE / 'scripts/check-tb321fu-avb.py', unsigned, '--partition', target['partition_name'],
             '--bytes', partition, '--key', args.avb_key, *place])

    parts = unpack_v2(built)
    unpacker = zlib.decompressobj(16 + zlib.MAX_WBITS)
    checks = {
        'header_version': parts['version'] == image['header_version'],
        'kernel': unpacker.decompress(parts['kernel']) == shim + firmware and unpacker.eof and not unpacker.unused_data,
        'ramdisk': parts['ramdisk'] == ramdisk,
        'dtb': parts['dtb'] == device_tree,
        'size': len(built) == partition,
        'avb_footer': built[-64:-60] == AVB_FOOTER,
        'overlay': parts['overlay'] == overlay,
    }
    if not all(checks.values()):
        raise SystemExit('boot image checks failed: ' + ', '.join(k for k, v in checks.items() if not v))
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(built)
    report = {'image': str(args.out), 'partition': args.partition, 'image_sha256': sha256(built),
              'image_bytes': len(built), 'avb_block': struct.unpack_from('>2Q', built, len(built) - 44),
              'overlay_sha256': sha256(overlay) if recovery else None, 'landing': landing,
              'fd_sha256': sha256(firmware), 'dtb_sha256': sha256(device_tree), 'stock_dtb_sha256': sha256(stock),
              'shim_sha256': sha256(shim), 'kernel_sha256': sha256(parts['kernel']),
              'shim_bytes': len(shim), 'kernel_image_size': image_size, 'ramdisk_bytes': len(ramdisk),
              'abl_budget': board['bootimg']['abl_budget'], 'abl_margin': margin, 'avb_salt': salt, 'checks': checks,
              'hardware_tested': False}
    args.out.with_suffix('.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps({key: report[key] for key in ('image_sha256', 'image_bytes', 'kernel_image_size', 'ramdisk_bytes', 'abl_margin')}))


if __name__ == '__main__':
    main()
