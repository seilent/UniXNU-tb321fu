# SPDX-License-Identifier: GPL-2.0-or-later
import concurrent.futures
import hashlib
import http.client
import re
import shutil
import subprocess
import time
import urllib.request
from pathlib import Path

RAW = 'https://raw.githubusercontent.com'
PREFIXES, FRAME_MOST = ('_qwzk_', '_wifi'), 2048
ALLOWED = {'___stack_chk_fail', '___stack_chk_guard', '_bzero', '_memcmp', '_memcpy', '_memmove', '_memset'}
PAIRED = ('-I', '-D', '-U', '-isystem', '-idirafter', '-iquote', '-include', '-imacros', '-o', '-MF', '-MT', '-MQ',
          '-MJ')
JOINED = ('-I', '-D', '-U', '-W', '-std=', '-isystem', '-idirafter', '-iquote', '-fsanitize', '-fno-sanitize')
PLAIN = ('-MD', '-MMD', '-MP', '-nostdinc', '-nostdlibinc')
FLAGS = ('-std=gnu11', '-nostdinc', '-ffreestanding', '-fno-builtin', '-fno-common', '-fno-strict-aliasing',
         '-fsigned-bitfields', '-fmerge-all-constants', '-ftrivial-auto-var-init=zero', '-mgeneral-regs-only',
         '-fstack-usage', '-D_KERNEL', '-DINET6', '-DWIFI_BSD_SIDE', '-Wall', '-Wno-unused', '-Wno-unknown-attributes',
         '-Wno-ignored-attributes', '-Wno-pointer-sign', '-Werror=implicit-function-declaration',
         '-Werror=int-conversion',
         '-Werror=incompatible-pointer-types', '-Werror=return-type', '-Werror=implicit-int')

CALL = re.compile(r'(?<![\w.>])(v?printf|uprintf|addlog|log|panic|snprintf)\s*\(')
CONVERSION = re.compile(r'%[-+ #0]*(\*|\d+)?(?:\.(\*|\d+)?)?(?:hh|h|ll|l|z|j|t)?([A-Za-z%])')
LITERAL = r'"(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)*\''
CHOICE = rf'[^"\'?:]*(?:\?\s*\(*(?:{LITERAL})\s*:\s*\(*[^"\'?:]*)+(?:{LITERAL})\)*'
TEXTS = re.compile(r'[\w.>-]*\b(?:dv_xname|if_xname|sc_bus_str|bdf_ext)|sc->hw_params\.(?:name|fw\.dir)|__func__|'
                   r'ATH12K_\w+|amss_path|filename|path|variant|intrstr|subtype_name|'
                   r'ether_sprintf\((?:\(\w+ \*\))?[\w>.-]+\)|'
                   r'(?:ieee80211_(?:state|phymode)|qmi_data_type)_name\[[\w>.-]+\]|'
                   rf'qwz_\w+_(?:str|print|name)\([\w>.-]+\)|{LITERAL}|{CHOICE}|'
                   r'ic->ic_uapsd_ac != 0 \? \(\(ni->ni_flags & IEEE80211_NODE_UAPSD\) .*')
PRIVATE = re.compile(r'ssid|nwid|addr|[ds]host|mac(?!hine)|key|nonce|ptk|gtk|pmk|psk|\bk[ce]k\b|pass|secret|\*|\[',
                     re.I)
NUMBERS = {'install_key_compl.status', 'install_key_compl.vdev_id', 'sizeof(*hdr)', 'sizeof(*tlv)',
           'payload_len + sizeof(*hdr)', 'wmi_tlv_policies[tlv_tag].min_len', 'dma_caps[i].module_id'}
DEBUG = re.compile(r'^[ \t]*#[ \t]*define[ \t]+(?!IFF_DEBUG\b|ETHERTYPE_UBDEBUG\b)\w*DEBUG\b', re.M)
SILENT, SPEAKING = ('_qwzk_ether_sprintf', '_qwzk_ieee80211_print_essid'), '_qwzk_ieee80211_ifattach'
QUIET = {'adrp', 'adr', 'add', 'nop', 'hint', 'bti', 'ret'}


def licenses(text):
    flat = re.sub(r'[\s*]+', ' ', text.lower())
    found = []
    if 'subject to the limitations in the disclaimer' in flat:
        found.append('BSD-3-Clause-Clear')
    elif 'redistribution and use in source and binary forms' in flat:
        found.append('BSD')
    if 'permission to use, copy, modify, and' in flat:
        found.append('ISC')
    if 'permission is hereby granted, free of charge' in flat:
        found.append('MIT')
    if 'public domain' in flat:
        found.append('PublicDomain')
    return '+'.join(found)


def refusal(data, sha256, license):
    text = data.decode('utf-8', 'replace')
    if hashlib.sha256(data).hexdigest() != sha256:
        return 'sha256 differs from the pin'
    if 'advertising materials' in re.sub(r'[\s*]+', ' ', text.lower()):
        return 'carries the advertising clause'
    found = licenses(text)
    return None if found and found == license else f'names {found or "no license"}, the pin says {license}'


def download(url):
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=60) as reply:
                return reply.read()
        except (OSError, http.client.HTTPException) as error:
            last = error
            time.sleep(5 * attempt + 1)
    raise SystemExit(f'{url}: {last}')


def fetch(pin, rows, target):
    base = f'{RAW}/{pin["git"].removeprefix("https://github.com/").removesuffix(".git")}/{pin["commit"]}/{pin["root"]}'

    def one(row):
        name, sha256, license = row
        path = target / name
        data = path.read_bytes() if path.is_file() else b''
        if hashlib.sha256(data).hexdigest() != sha256:
            data = download(f'{base}/{name}')
        why = refusal(data, sha256, license)
        if why:
            path.unlink(missing_ok=True)
            return f'{name}: {why}'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return None

    with concurrent.futures.ThreadPoolExecutor(8) as pool:
        failures = [why for why in pool.map(one, rows) if why]
    if failures:
        raise SystemExit('OpenBSD files refused:\n' + '\n'.join(failures))


def recipe(record):
    kept, arguments, index = [], record['arguments'], 0
    while index < len(arguments):
        value = arguments[index]
        if value in PAIRED:
            index += 1
        elif value == '-Xclang' and arguments[index + 1].startswith('-W'):
            index += 1
        elif value not in (record['file'], '-c', *PLAIN) and not value.startswith(JOINED):
            kept.append(value)
        index += 1
    return kept


def name_failures(defined, imports):
    found = [f'{name} is defined without a prefix of {", ".join(PREFIXES)}' for name in sorted(defined)
             if not name.startswith(PREFIXES)]
    return found + [f'{name} is imported and neither defined here nor allowed'
                    for name in sorted(imports - defined - ALLOWED) if not name.startswith(PREFIXES[1])]


def frame_failures(text):
    rows = [line.rsplit('\t', 2) for line in text.splitlines()]
    return [f'{where.rsplit(":", 1)[-1]} has a frame of {size} bytes, {kind}' for where, size, kind in rows
            if kind != 'static' or int(size) > FRAME_MOST]


def compiled(text):
    text = re.sub(r'/\*.*?\*/', lambda comment: re.sub(r'[^\n]', ' ', comment[0]), text, flags=re.S)
    kept, stack = [], []
    for line in text.split('\n'):
        word = re.match(r'\s*#\s*(ifdef|ifndef|if|else|elif|endif)\b\s*(.*)', line)
        if word and word[1] in ('if', 'ifdef', 'ifndef'):
            debug = 'DEBUG' in word[2] and word[1] != 'if'
            off = debug and word[1] == 'ifdef' or word[1] == 'if' and word[2].strip() == '0'
            stack.append([off, off or debug])
        elif word and word[1] == 'endif':
            stack.pop()
        elif word and stack[-1][1]:
            stack[-1][0] = not stack[-1][0]
        kept.append('' if word or any(off for off, _ in stack) else line)
    return '\n'.join(kept)


def arguments(text, at):
    parts, depth = [''], 1
    while True:
        literal = re.compile(LITERAL).match(text, at)
        piece = literal[0] if literal else text[at]
        depth += (piece in '([{') - (piece in ')]}') if len(piece) == 1 else 0
        if not depth:
            return [' '.join(part.split()) for part in parts]
        if piece == ',' and depth == 1:
            parts.append('')
        else:
            parts[-1] += piece
        at += len(piece)


def printed_failures(name, text):
    found, text = [], compiled(text)
    for call in CALL.finditer(text):
        where = f'{name}:{text.count(chr(10), 0, call.start()) + 1}'
        values = arguments(text, call.end())[{'log': 1, 'snprintf': 2}.get(call[1], 0):]
        text_format = values.pop(0)
        pieces = re.findall(r'"((?:[^"\\]|\\.)*)"', text_format)
        if not re.fullmatch(rf'(?:(?:{LITERAL})\s*)+', text_format):
            found.append(f'{where}: {call[1]} takes a format that is no literal')
            continue
        for width, precision, kind in CONVERSION.findall(''.join(pieces)):
            wanted = 0 if kind == '%' else 1 + [width, precision].count('*')
            taken, values = values[:wanted], values[wanted:]
            if len(taken) < wanted:
                found.append(f'{where}: a format asks for more arguments than it gets')
            for index, value in enumerate(taken, 1):
                text_wanted = kind in 'scpS' and index == wanted
                if not (TEXTS.fullmatch(value) if text_wanted else value in NUMBERS or not PRIVATE.search(value)):
                    found.append(f'{where}: prints {value}')
        found += [f'{where}: {value} belongs to no part of the format' for value in values]
    return found


def spoken_failures(disassembly, name):
    body = [line.split()[1] for line in disassembly.splitlines() if re.match(r'\s*[0-9a-f]+:\s+\S', line)]
    if not body:
        return [f'{name} has no instruction']
    return [f'{name} holds {word}, more than a fixed answer' for word in sorted(set(body) - QUIET)]


def self_test():
    good = b'/* Permission to use, copy, modify, and distribute this software */'
    clause, plain = good + b'\n/* All advertising\n * materials mentioning features */', b'int x;'
    sha = [hashlib.sha256(data).hexdigest() for data in (good, clause, plain)]
    cases = [(refusal(good, sha[0], 'ISC'), None), (refusal(good, sha[1], 'ISC'), 'sha256 differs from the pin'),
             (refusal(clause, sha[1], 'ISC'), 'carries the advertising clause'),
             (refusal(plain, sha[2], 'ISC'), 'names no license, the pin says ISC'),
             (refusal(good, sha[0], 'MIT'), 'names ISC, the pin says MIT')]
    record = {'file': 'a.c', 'arguments': ['clang', '-I.', '-I', 'x', '-DA=1', '-include', 'b.h', '-isysroot', 'sdk',
                                           '-target', 't', '-Xclang', '-Wx', '-Xclang', '-y', '-Wall', '-std=gnu99',
                                           '-fsanitize-minimal-runtime', '-fsanitize-ignorelist=l',
                                           '-fsanitize=signed-integer-overflow', '-fno-sanitize=vptr', '-mkernel',
                                           '-c', 'a.c', '-MD', '-MF', 'a.d', '-o', 'a.o']}
    cases += [(recipe(record), ['clang', '-isysroot', 'sdk', '-target', 't', '-Xclang', '-y', '-mkernel']),
              (name_failures({'_qwzk_a'}, {'_memcpy', '_qwzk_a'}), []), (len(name_failures({'_m_free'}, set())), 1),
              (len(name_failures({'_qwzk_a'}, {'_tsleep', '_qwzk_b'})), 2),
              (name_failures({'_wifiStart'}, {'_wifiLock'}), []),
              (frame_failures('a.c:1:2:f\t2048\tstatic\n'), []), (len(frame_failures('a.c:1:2:f\t2064\tstatic\n')), 1),
              (len(frame_failures('a.c:1:2:f\t16\tdynamic\n')), 1),
              (spoken_failures('_f:\n   0:\tadrp\tx0\n   4: \tret\n', 'f'), []),
              (len(spoken_failures('_f:\n', 'f')), 1),
              (len(spoken_failures('   0:\tldrb\tw1, [x0]\n   4: \tret\n', 'f')), 1)]
    for text, wanted in (
            ('printf("%s: %d\\n", sc->sc_dev.dv_xname, error);', 0),
            ('printf("%s", ether_sprintf(ni->ni_macaddr));', 0),
            ('printf("%s", on ? "none" : ssid);', 1), ('printf("%s (%s)", __func__, on ? "a, b" : "c");', 0),
            ('printf("%s", on ? "none" : len ? ssid : "zero");', 1), ('printf("%02x", p[i]);', 1),
            ('printf("%s", ether_sprintf(a) ? essid : f(b));', 1), ('printf("%d", a, essid);', 1),
            ('printf("%" PRIx64, a);', 1), ('printf("%s", ni->ni_essid);', 1),
            ('log(LOG_ERR, "%.*s", len, essid);', 1), ('printf("%02x", ni->ni_macaddr[0]);', 1),
            ('printf("%c", *p);', 1), ('printf("%x", *p);', 1), ('printf("%s", on ? ssid : "none");', 1),
            ('snprintf(buf, sizeof(buf), "%s", k->k_key);', 1), ('printf(text);', 1), ('panic("%d %d", a);', 1),
            ('#ifdef X_DEBUG\nprintf("%s", essid);\n#else\nprintf("%s", ssid);\n#endif', 1),
            ('#if 0\nprintf("%s", essid);\n#endif\n/* printf("%s", essid); */ DPRINTF(("%s", essid));', 0)):
        cases.append((len(printed_failures('a.c', text)), wanted))
    for text, wanted in (('#define IEEE80211_DEBUG 1', True),
                         ('#define IFF_DEBUG 4\n#define A_DEBUG_B\n#ifdef QWZ_DEBUG', False)):
        cases.append((bool(DEBUG.search(text)), wanted))
    for got, wanted in cases:
        if got != wanted:
            raise SystemExit(f'wifi_bsd: self test: got {got!r}, wanted {wanted!r}')
    return len(cases)


def names(nm, path):
    defined, imports = set(), set()
    for line in subprocess.check_output([str(nm), '-g', '-P', str(path)], text=True).splitlines():
        words = line.split()
        if len(words) > 1:
            (imports if words[1] in 'Uu' else defined).add(words[0])
    return defined, imports


def host_case(main, names, units, includes, out):
    out.mkdir()
    checks = ['xcrun', 'clang', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    flags = [flag for flag in FLAGS if flag not in ('-mgeneral-regs-only', '-fstack-usage')]
    objects = []
    for source in (*units, *(main.with_name(f'{name}Cases.c') for name in names)):
        objects.append(out / f'{source.stem}.o')
        subprocess.run([*checks, *flags, *includes, '-c', str(source), '-o', str(objects[-1])], check=True)
    program = out / main.stem
    subprocess.run([*checks, '-std=c11', '-Wall', '-Wextra', '-Werror', str(main), *map(str, objects),
                    '-o', str(program)], check=True)
    said = subprocess.run([str(program)], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    passed = [line for line in said.stdout.splitlines() if line.startswith('PASS: ')]
    if said.returncode or len(passed) != len(units):
        raise SystemExit(f'the cases of the Wi-Fi files:\n{said.stdout[-4000:]}')
    return '\n  '.join(passed)


def build(record, target, nm, objdump, pin, bsd, patches, cache, out, cases):
    tests = self_test()
    rows = [line.split() for line in (bsd / 'pins.txt').read_text().splitlines()]
    fetch(pin, rows, cache)
    out.mkdir(parents=True)
    source = out / 'source'
    for name, *_ in rows:
        (source / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(cache / name, source / name)
    subprocess.run(['git', 'init', '-q', str(source)], check=True)
    series = [line for line in (patches / 'series').read_text().split('\n') if line and not line.startswith('#')]
    for patch in series:
        subprocess.run(['git', '-C', str(source), 'apply', str(patches / patch)], check=True)
    held = {str(path.relative_to(source)) for path in source.rglob('*') if path.is_file() and
            '.git' not in path.relative_to(source).parts}
    if held != {name for name, *_ in rows}:
        raise SystemExit(f'patches/qwz adds or removes a file: {sorted(held ^ {name for name, *_ in rows})}')
    texts = {name: (source / name).read_text() for name, *_ in rows}
    told = [why for name, text in texts.items() for why in printed_failures(name, text)]
    told += [why for name in ('Net.c', 'Scan.c', 'Frames.c', 'Join.c')
             for why in printed_failures(name, (bsd / name).read_text())]
    texts |= {path.name: path.read_text() for path in sorted(bsd.rglob('*.[ch]'))}
    told += [f'{name}: {on[0].strip()} turns debug messages on' for name, text in texts.items()
             for on in DEBUG.finditer(text)]
    if told:
        raise SystemExit('the Wi-Fi files print a name, an address or a key:\n' + '\n'.join(told))
    units = {f'wifi-{name[:-2].replace("/", "-")}': source / name for name, *_ in rows if name.endswith('.c')}
    units |= {f'wifi-shim-{path.stem}': path for path in sorted(bsd.glob('*.c'))}
    kept = recipe(record)
    includes = ['-I', str(bsd), '-I', str(bsd / 'include'), '-I', str(source), '-include',
                str(bsd / 'include/shim/prefix.h')]
    buffers = '\n  '.join((
        host_case(cases / 'HostCases.c', ('Mbuf', 'Scan', 'Frame'),
                  (bsd / 'Mbuf.c', bsd / 'Scan.c', bsd / 'Frames.c'), includes, out / 'cases'),
        host_case(cases / 'JoinHost.c', ('Join',), (bsd / 'Join.c',), includes, out / 'join-cases')))

    def one(item):
        name, path = item
        output = out / f'{name}.o'
        result = subprocess.run([*kept, *FLAGS, *includes, '-c', str(path), '-o', str(output)],
                                cwd=record['directory'], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        output.with_suffix('.log').write_text(result.stdout)
        return output, result

    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        results = list(pool.map(one, units.items()))
    failed = [f'{output.stem}:\n{result.stdout[-2000:]}' for output, result in results if result.returncode]
    if failed:
        raise SystemExit(f'{len(failed)} of {len(units)} Wi-Fi files do not compile:\n' + '\n'.join(failed[:6]))
    defined, imports, failures, largest = set(), set(), [], 0
    for output, _ in results:
        target.check_object(output.read_bytes(), output.name)
        mine, wanted = names(nm, output)
        failures += [f'{name} is defined twice' for name in sorted(mine & defined)]
        defined |= mine
        imports |= wanted
        usage = output.with_suffix('.su').read_text()
        failures += frame_failures(usage)
        largest = max([largest, *(int(line.rsplit('\t', 2)[1]) for line in usage.splitlines())])
    failures += name_failures(defined, imports)

    def spoken(symbol):
        holder = next((output for output, _ in results if symbol in names(nm, output)[0]), None)
        if holder is None:
            return ['no object defines ' + symbol]
        command = [str(objdump), '-d', '--no-show-raw-insn', f'--disassemble-symbols={symbol}', str(holder)]
        return spoken_failures(subprocess.check_output(command, text=True), symbol)

    failures += [why for symbol in SILENT for why in spoken(symbol)]
    if not spoken(SPEAKING):
        failures.append(f'the check of a fixed answer takes {SPEAKING}')
    if failures:
        raise SystemExit('the Wi-Fi objects:\n' + '\n'.join(failures))
    text = (f'wifi: {len(rows)} files of {pin["git"]} at {pin["commit"][:8]}, each with its sha256 and license, '
            f'{len(series)} patches, no name, address or key in the arguments of their messages and ' +
            ' and '.join(SILENT) + ' with a fixed answer or none, '
            f'{len(units)} units with the kernel C recipe less its headers and definitions, {len(defined)} names all '
            f'with a prefix of {", ".join(PREFIXES)}, imports {", ".join(sorted(imports - defined))}, largest frame '
            f'{largest} bytes, {tests} self tests\n  {buffers}')
    return [output for output, _ in results], imports - defined, text
