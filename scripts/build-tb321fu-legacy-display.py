#!/usr/bin/env python3
# Copyright (c) 2026, UniXNU contributors. All rights reserved.
# SPDX-License-Identifier: BSD-2-Clause-Patent
import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import struct
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = '26C5035r'
FIXTURE = f'legacy-display-{BUILD}.json'
INIT = '__GLOBAL__sub_I_NativeLegacyDisplay.cpp'
DATA = {'__ZN25IOMobileFramebufferLegacy10gMetaClassE', '__ZTV25IOMobileFramebufferLegacy'}
DRIVER = ('NativeLegacyDisplay.cpp', 'NativeLegacyRequest.h', 'NativeGpuTrace.h', 'NativeGOPWire.h',
          'NativeHalfCodes.h')
BOARD = ('_native_', '_sheng_')
OFF_STATE = ('_native_adreno_fences', '_native_adreno_fences_detail', '_native_gpu_trace_enabled',
             '_native_gpu_trace_record')
DEFINED = ('_native_legacy_display_probe', '_native_legacy_display_late_probe', '_native_legacy_display_allocate',
           '_native_legacy_backend_guard', '_native_legacy_gop_mapping_observed', INIT)


def helper(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def tool(name):
    found = shutil.which(name) or f'/opt/homebrew/opt/llvm/bin/{name}'
    if not Path(found).is_file():
        raise SystemExit(f'{name} not found')
    return found


def run(command, **kwargs):
    return subprocess.run([str(part) for part in command], check=True, text=True, stdout=subprocess.PIPE,
                          timeout=300, **kwargs).stdout


def require(value, why):
    if not value:
        raise SystemExit(why)


def discriminator(name):
    mask = (1 << 64) - 1

    def rotl(value, bits):
        return ((value << bits) | (value >> (64 - bits))) & mask

    key = bytes([0xb5, 0xd4, 0xc9, 0xeb, 0x79, 0x10, 0x4a, 0x79, 0x6f, 0xec, 0x8b, 0x1b, 0x42, 0x87, 0x81, 0xd4])
    k0, k1 = struct.unpack('<2Q', key)
    v = [0x736f6d6570736575 ^ k0, 0x646f72616e646f6d ^ k1, 0x6c7967656e657261 ^ k0, 0x7465646279746573 ^ k1]

    def rounds(count):
        for _ in range(count):
            v[0] = (v[0] + v[1]) & mask
            v[1] = rotl(v[1], 13) ^ v[0]
            v[0] = rotl(v[0], 32)
            v[2] = (v[2] + v[3]) & mask
            v[3] = rotl(v[3], 16) ^ v[2]
            v[0] = (v[0] + v[3]) & mask
            v[3] = rotl(v[3], 21) ^ v[0]
            v[2] = (v[2] + v[1]) & mask
            v[1] = rotl(v[1], 17) ^ v[2]
            v[2] = rotl(v[2], 32)

    data = name.encode()
    full = len(data) & ~7
    for at in range(0, full, 8):
        word = struct.unpack_from('<Q', data, at)[0]
        v[3] ^= word
        rounds(2)
        v[0] ^= word
    tail = len(data) << 56 & mask
    for index, byte in enumerate(data[full:]):
        tail |= byte << (8 * index)
    v[3] ^= tail
    rounds(2)
    v[0] ^= tail
    v[2] ^= 0xff
    rounds(4)
    return (v[0] ^ v[1] ^ v[2] ^ v[3]) % 0xffff + 1


def header_text(abi, slots, pure):
    display, request, notify = abi['display'], abi['request'], abi.get('notify', {})
    base = abi['base_slots']
    by_slot = {slot: name for name, slot in abi['methods'].items()}
    renames = []
    for opaque, (name, suffix) in abi['names'].items():
        mangled = f'_ZN25IOMobileFramebufferLegacy{len(name)}{name}{suffix}'
        slot = abi['methods'].get(opaque) or int(opaque[len('opaque'):])
        require(discriminator(mangled) == slots[slot][1], f'the name {name} has the diversity of slot {slot}')
        renames.append(f'#define {opaque} {name}\n')
    leaves = ' '.join(f'LEAF({index})' for index in abi['leaves'])
    d, r, n = display, request, notify
    text = f'''#pragma once
#include <IOKit/IOService.h>
#include <libkern/libkern.h>
extern "C" OSObject *native_legacy_default_surface_create(OSObject *,uint32_t,uint32_t);
struct OriginalLegacySwapRequest;
struct OriginalLegacyStateRequest {{uint32_t skipRequested,requested,skipPowered,powered;uint8_t changed;\
uint8_t pad[11];}};
static constexpr unsigned kLegacyVsyncClients={d['vsync_clients']};
static constexpr unsigned kRequestRect0={r['rect0']},kRequestRect1={r['rect1']},kRequestMasks={r['masks']},\
kRequestOptions={r['options']},kRequestDims={r['dims']},kRequestSurfaces={r['surfaces']};
#define NATIVE_LEGACY_LEAVES(LEAF) {leaves}
#define NATIVE_LEGACY_DEFAULT_SURFACE 1
#define NATIVE_LEGACY_CANCEL_SWAPS 1
#define NATIVE_LEGACY_MACOS 1
static constexpr unsigned kLegacyCurrentSwap={d['current']};
static constexpr unsigned kRequestDropReasons={r.get('drop_reasons', 0)},kRequestSwapInfoA={r.get('swap_info_a', 0)},\
kRequestSwapInfoB={r.get('swap_info_b', 0)};
static constexpr unsigned kLegacySwapInfoTime={d.get('swap_info_time', 0)},\
kLegacySwapInfoHeld={d.get('swap_info_held', 0)};
static constexpr unsigned kNotifyAsyncReference={n.get('async_reference', 0)},kNotifyMask={n.get('mask', 0)},\
kNotifyLastTime={n.get('last_time', 0)};
static constexpr unsigned kLegacyDefaultSurface={d['default_surface']};
{''.join(renames)}class IOMobileFramebufferLegacy : public IOService {{
 OSDeclareAbstractStructors(IOMobileFramebufferLegacy)
 unsigned char originalPrivate[{abi['instance_size']}-sizeof(IOService)];
public:
 bool installDefaultSurface(uint32_t width,uint32_t height) {{
  auto self=reinterpret_cast<unsigned char *>(this);
  OSObject *root=nullptr,*surface=nullptr;
  memcpy(&surface,self+kLegacyDefaultSurface,sizeof(surface));
  if(surface)return true;
  memcpy(&root,self+{d['surface_root']},sizeof(root));
  if(!root)return false;
  surface=native_legacy_default_surface_create(root,width,height);
  if(!surface)return false;
  memcpy(self+kLegacyDefaultSurface,&surface,sizeof(surface));
  return true;
 }}
 void installBootDimensions(uint32_t width,uint32_t height) {{
  memcpy(reinterpret_cast<unsigned char *>(this)+{d['width']},&width,4);
  memcpy(reinterpret_cast<unsigned char *>(this)+{d['height']},&height,4);
 }}
 const OriginalLegacySwapRequest *pendingSwapRequest() const {{
  const OriginalLegacySwapRequest *request=nullptr;
  memcpy(&request,reinterpret_cast<const unsigned char *>(this)+{d['head']},sizeof(request));return request;
 }}
 bool activateOnlyPendingSwap(const OriginalLegacySwapRequest *request) {{
  auto self=reinterpret_cast<unsigned char *>(this);
  auto bytes=reinterpret_cast<const unsigned char *>(request);
  const void *current=nullptr,*head=nullptr,*tail=nullptr,*next=nullptr,*previous=nullptr;
  memcpy(&current,self+{d['current']},8);memcpy(&head,self+{d['head']},8);memcpy(&tail,self+{d['tail']},8);
  if(!request || current || head!=request)return false;
  memcpy(&next,bytes+{r['next']},8);memcpy(&previous,bytes+{r['prev']},8);
  if(previous!=self+{d['head']})return false;
  if(next) {{
   const void *link=self+{d['head']};
   memcpy(const_cast<unsigned char *>(reinterpret_cast<const unsigned char *>(next))+{r['prev']},&link,8);
  }} else if(tail!=bytes+{r['next']})return false;
  memcpy(self+{d['current']},&request,8);
  if(next) {{memcpy(self+{d['head']},&next,8);}}
  else {{const void *empty=nullptr,*emptyTail=self+{d['head']};memcpy(self+{d['head']},&empty,8);\
memcpy(self+{d['tail']},&emptyTail,8);}}
  return true;
 }}
 void free() override;
 bool init(OSDictionary *properties=nullptr) override;
 IOReturn setProperties(OSObject *) override;
 void systemWillShutdown(IOOptionBits) override;
 IOService *probe(IOService *,SInt32 *) override;
 bool start(IOService *) override;
 void stop(IOService *) override;
 IOWorkLoop *getWorkLoop() const override;
 IOReturn newUserClient(task_t,void *,UInt32,IOUserClient **) override;
 IOReturn setPowerState(unsigned long,IOService *) override;
'''
    for index in range(base, len(slots)):
        if index in by_slot:
            text += f' virtual {abi["prototypes"][by_slot[index]]};\n'
        elif index in pure:
            text += f' virtual __attribute__((noreturn)) void opaque{index}()=0;\n'
        else:
            text += (' virtual __attribute__((deprecated("Unclassified ABI: never call from source"))) '
                     f'void opaque{index}();\n')
    text += (f'}};\nstatic_assert(sizeof(IOMobileFramebufferLegacy)=={abi["instance_size"]},'
             '"Actual original instance extent");\n')
    return text


def macho(data):
    magic, cpu, _, _, count = struct.unpack_from('<5I', data)
    require(magic == 0xfeedfacf and cpu == 0x100000c, 'NativeLegacyDisplay.o is no arm64 Mach-O object')
    commands, segments, offset = [], [], 32
    for _ in range(count):
        command, size = struct.unpack_from('<2I', data, offset)
        commands.append((command, offset, size))
        if command == 0x19:
            sections = []
            for index in range(struct.unpack_from('<I', data, offset + 64)[0]):
                at = offset + 72 + 80 * index
                address, length, fileoff = struct.unpack_from('<QQI', data, at + 32)
                sections.append({'name': data[at:at + 16].rstrip(b'\0').decode(), 'va': address, 'size': length,
                                 'fileoff': fileoff, 'command_offset': at})
            segments.append(sections)
        offset += size
    return commands, segments


def vtable_plan(raw, abi, slots, pure, slide):
    commands, segments = macho(raw)
    table = next(at for command, at, _ in commands if command == 2)
    symbol_at, count, strings, _ = struct.unpack_from('<4I', raw, table + 8)
    symbols = []
    for index in range(count):
        name_at, kind, _, _, address = struct.unpack_from('<IBBHQ', raw, symbol_at + index * 16)
        symbols.append((raw[strings + name_at:raw.index(b'\0', strings + name_at)].decode(), address, kind))
    vtable = next(address for name, address, _ in symbols if name == '__ZTV19NativeLegacyDisplay')
    entries = {}
    for sections in segments:
        for section in sections:
            if section['va'] <= vtable < section['va'] + section['size']:
                relocations, relocation_count = struct.unpack_from('<2I', raw, section['command_offset'] + 56)
                for index in range(relocation_count):
                    offset, bits = struct.unpack_from('<2I', raw, relocations + index * 8)
                    if bits >> 27 & 1 and bits >> 25 & 3 == 3 and bits >> 28 == 11:
                        word = struct.unpack_from('<Q', raw, section['fileoff'] + offset)[0]
                        entries[section['va'] + offset] = (symbols[bits & 0xffffff][0], word)
    compiled = [entries.get(vtable + 16 + index * 8) for index in range(len(slots))]
    require(all(compiled) and vtable + 16 + len(slots) * 8 not in entries,
            f'the NativeLegacyDisplay vtable is not the {len(slots)} entries of the fixture')
    for index, (name, word) in enumerate(compiled):
        require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == slots[index][1],
                f'slot {index} ({name}) is not signed with IA, address diversity and the diversity '
                f'{slots[index][1]:#x}')
    family = range(*(int(value, 16) for value in abi['family_text']))
    bindings = {name: int(address, 16) + slide for name, address in abi['bindings'].items()}
    owned, native = [], []
    for index, (name, _) in enumerate(compiled):
        if name.startswith(('__ZN19NativeLegacyDisplay', '__ZNK19NativeLegacyDisplay')):
            owned.append(index)
        elif '25IOMobileFramebufferLegacy' in name:
            require(index not in pure, f'slot {index} is an original abstract target')
            require(bindings.get(name, slots[index][0] + slide) == slots[index][0] + slide,
                    f'{name} has two original addresses')
            bindings[name] = slots[index][0] + slide
        else:
            require(index < abi['base_slots'] and slots[index][0] not in family,
                    f'slot {index} ({name}) is no IOService slot the family leaves unchanged')
            native.append(index)
    require(pure <= set(owned), 'an original abstract slot has no owned implementation')
    undefined = {name for name, _, kind in symbols if kind == 1 and 'IOMobileFramebufferLegacy' in name}
    require(undefined <= set(bindings),
            'original class imports not bound: ' + ', '.join(sorted(undefined - set(bindings))))
    return bindings, owned, native


def binding_sources(bindings):
    text, addresses = '.text\n.p2align 2\n', ''
    for name, address in sorted(bindings.items()):
        if name in DATA:
            addresses += f'.globl {name}\n.set {name}, {address:#x}\n'
        else:
            addresses += f'.globl {name}.original\n.set {name}.original, {address:#x}\n'
            text += f'.globl {name}\n{name}:\n bti c\n b {name}.original\n'
    return text, addresses


def symbols(nm, paths):
    defined, wanted = set(), set()
    for path in paths:
        for line in run([nm, '-P', path]).splitlines():
            parts = line.split()
            if len(parts) < 2:
                continue
            if parts[1] in ('U', 'w', 'v'):
                wanted.add(parts[0])
            elif parts[1] in ('T', 't', 'D', 'd', 'S', 's', 'B', 'b', 'C', 'A', 'W', 'V'):
                defined.add(parts[0])
    return defined, wanted


def weak_imports(nm, paths):
    found, signed = set(), set()
    for path in paths:
        imported = symbols(nm, [path])[1]
        for line in run([nm, '-m', path]).splitlines():
            if '(undefined)' in line and ' weak ' in f' {line} ':
                name = line.split()[-1]
                if name.startswith('l_') and name.endswith('.ptrauth'):
                    signed.add(name)
                    target = name[1:-len('.ptrauth')]
                    require(target in imported, f'{name} reads as the signed pointer to {target}, which {path.name} '
                            'does not import')
                    name = target
                found.add(name)
    return found, signed


def hook_failures(nm, objects, storage, drop=()):
    defined, wanted = symbols(nm, objects)
    defined -= set(drop)
    elsewhere = symbols(nm, [storage])[0]
    weak, signed = weak_imports(nm, objects)
    found = [f'{name} is not defined in the archive' for name in DEFINED if name not in defined]
    found += [f'{name} is imported and defined neither in the archive nor in {storage.name}'
              for name in sorted(wanted - defined - elsewhere) if name.startswith(BOARD)]
    found += [f'{name} is a weak import that neither the archive nor {storage.name} defines, which a static kernel '
              'link refuses' for name in sorted(weak - defined - elsewhere)]
    resolved = sorted(name for name in (wanted | weak) - defined if name in elsewhere and
                      (name.startswith(BOARD) or name in weak))
    return found, resolved, signed


def main():
    parser = argparse.ArgumentParser(prog='build-tb321fu-legacy-display.py')
    parser.add_argument('--tree', type=Path, default=ROOT)
    parser.add_argument('--device', type=Path, default=os.environ.get('UNIXNU_DEVICE'))
    args = parser.parse_args()
    if not args.device:
        parser.error('UNIXNU_DEVICE is not set; run through unixnu build kernel')
    tree, device = args.tree.resolve(), Path(args.device).resolve()
    if (os.environ.get('UNIXNU_IPSW_BUILD') != BUILD or os.environ.get('UNIXNU_XNU_ARCH') != 'arm64e' or
            os.environ.get('UNIXNU_XNU_TARGET') != 'macosx'):
        parser.error(f'this archive is for the arm64e kernel of the macOS {BUILD} profile')
    build = helper('display_compile', tree / 'scripts/build-sheng-source-drivers.py')
    target = helper('display_target', tree / 'scripts/kernel_target.py')
    fixture = device / 'scripts' / FIXTURE
    abi = json.loads(fixture.read_text())
    require(abi.get('abi') == 'macos' and abi.get('build') == BUILD, f'{FIXTURE} is not the macOS {BUILD} fixture')
    driver = tree / 'drivers/GopFramebuffer'
    require(all((driver / name).is_file() for name in DRIVER), f'{driver} lacks the NativeLegacyDisplay sources')
    out = tree / 'build/native-legacy-display'
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    checks = []

    def passed(text):
        checks.append(text)
        print(text, flush=True)

    slide = int(abi['collection_slide'], 16)
    slots = [(int(address, 16), int(diversity, 16)) for address, diversity in abi['slots']]
    pure_target = int(abi['pure_target'], 16)
    pure = {index for index, (address, _) in enumerate(slots) if address == pure_target}
    (out / 'OriginalLegacyFramebufferABI.h').write_text(header_text(abi, slots, pure))
    passed(f'header: {len(slots)} slots of the {BUILD} IOMobileFramebufferLegacy, {len(abi["names"])} names with '
           'their slot diversities')
    print(run(['python3', tree / 'scripts/build-arm-driver.py', 'NativeLegacyDisplay'], cwd=tree), end='')
    obj = out / 'NativeLegacyDisplay.o'
    bindings, owned, native = vtable_plan(obj.read_bytes(), abi, slots, pure, slide)
    passed(f'vtable: {len(slots)} entries signed with the original diversities, {len(owned)} owned, {len(native)} '
           f'IOService, {len(bindings)} original bindings at the fixture addresses plus {slide:#x}')
    text, addresses = binding_sources(bindings)
    (out / 'original-bindings.S').write_text(text)
    (out / 'original-addresses.S').write_text(addresses)
    sdk = run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path']).strip()
    for stem in ('original-bindings', 'original-addresses'):
        run(['xcrun', 'clang', '-target', target.TRIPLE, '-isysroot', sdk, '-c', out / f'{stem}.S', '-o',
             out / f'{stem}.o'])
    objcopy, nm = tool('llvm-objcopy'), tool('llvm-nm')
    late = out / 'NativeLegacyDisplay.late.o'
    run([objcopy, '--remove-section=__DATA,__mod_init_func', f'--globalize-symbol={INIT}', obj, late])
    recipe = tree / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json'
    record = json.loads(recipe.read_text().strip().rstrip(','))
    source = device / 'package/Display.cpp'
    display = out / 'Display.o'
    command = build.compile_command(record, source, display, ['-I', str(tree / '.cache/xnu-work/osfmk')], [])
    result = subprocess.run(command, cwd=record['directory'], text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    (out / 'Display.log').write_text(result.stdout)
    if result.returncode:
        raise SystemExit(result.stdout[-6000:])
    target.check_object(display.read_bytes(), source.name)
    objects = [late, out / 'original-bindings.o', out / 'original-addresses.o', display]
    storage = tree / 'build/tb321fu-source-storage/libTb321fuSourceStorage.a'
    require(storage.is_file(), f'{storage} is missing: build-tb321fu-source-storage.py builds it before this recipe')
    failures, resolved, signed = hook_failures(nm, objects, storage)
    red = hook_failures(nm, objects[:-1], storage)[0]
    off = hook_failures(nm, objects, storage, OFF_STATE)[0]
    weak_red = [name for name in OFF_STATE if any(line.startswith(f'{name} is a weak import') for line in off)]
    strong_red = [name for name in OFF_STATE if any(line.startswith(f'{name} is imported and') for line in off)]
    if (failures or not any(f'nor in {storage.name}' in line for line in red) or
            set(weak_red) | set(strong_red) != set(OFF_STATE) or not weak_red):
        raise SystemExit('the display imports:\n' + '\n'.join(
            failures or ['an archive without Display.o or without its four off-state definitions passes']))
    passed('imports: every native_ and sheng_ import and every weak import of the archive is defined in it or, for ' +
           (', '.join(resolved) or 'none') + f', in {storage.name}, with ' +
           (', '.join(sorted(signed)) or 'no signed pointer entry') + ' read as the imports they sign, each an '
           'import of its object; the probes, the guard and the mapping hook are '
           'defined; the archive without Display.o refused, and without the four off-state definitions refused (' +
           ', '.join(weak_red) + ' as weak imports)')
    archive = out / 'libNativeLegacyDisplay.late.a'
    archive.unlink(missing_ok=True)
    run(['xcrun', 'ar', 'rcs', archive, *objects])
    sources = [driver / name for name in DRIVER] + [source, fixture, Path(__file__).resolve()]
    report = dict(source_sha256={str(path): sha(path) for path in sources},
                  generated_abi_sha256=sha(out / 'OriginalLegacyFramebufferABI.h'),
                  kernelcache_sha256=abi['kernelcache_sha256'], compiled_object_sha256=sha(obj),
                  archive_sha256=sha(archive), bindings={name: hex(address) for name, address in bindings.items()},
                  virtual_entries=len(slots), owned_entries=owned, inherited_native_entries=native,
                  target=target.TRIPLE, checks=checks)
    (out / 'build-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(archive)


if __name__ == '__main__':
    main()
