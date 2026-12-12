#!/usr/bin/env python3
"""Inventory named/marker candidates, DEX class definitions, and endpoints; static only."""
from pathlib import Path
import hashlib
import json
import re
import struct
import subprocess
import zipfile

work = Path.home() / 'twoyi-work'
root = work / 'extract/ios/erofs_out'
out = work / 'a0/evidence'

def dex_strings(data):
    assert data[:4] == b'dex\n' and struct.unpack_from('<I', data, 40)[0] == 0x12345678
    count, offset = struct.unpack_from('<II', data, 56)
    result = []
    for i in range(count):
        at = struct.unpack_from('<I', data, offset + i * 4)[0]
        while data[at] & 128:
            at += 1
        at += 1
        result.append(data[at:data.index(0, at)].decode('utf-8', errors='backslashreplace'))
    return result

def dex_definitions(data, strings):
    nt, ot = struct.unpack_from('<II', data, 64)
    types = [struct.unpack_from('<I', data, ot + i * 4)[0] for i in range(nt)]
    nc, oc = struct.unpack_from('<II', data, 96)
    return [strings[types[struct.unpack_from('<I', data, oc + i * 32)[0]]] for i in range(nc)]

def file_row(path):
    b = path.read_bytes()
    return b, dict(path='/' + str(path.relative_to(root)), size=len(b), sha256=hashlib.sha256(b).hexdigest())

jars = []
for path in sorted((root/'system/framework').glob('*.jar')):
    if not zipfile.is_zipfile(path):
        continue
    b, row = file_row(path)
    row['dex'] = []
    with zipfile.ZipFile(path) as z:
        for name in z.namelist():
            if not re.fullmatch(r'classes[0-9]*\.dex', name):
                continue
            data = z.read(name)
            strings = dex_strings(data)
            classes = dex_definitions(data, strings)
            twoyi = [s for s in classes if 'twoyi' in s.lower()]
            markers = [s for s in strings if 'twoyi' in s.lower() or 'TWOYI' in s]
            if twoyi or markers:
                row['dex'].append(dict(name=name, sha256=hashlib.sha256(data).hexdigest(),
                    class_count=len(classes), defined_twoyi_classes=twoyi, matching_strings=markers))
    if row['dex']:
        jars.append(row)

native = []
scanned = 0
for path in sorted((root/'system').rglob('*')):
    if path.is_symlink() or not path.is_file():
        continue
    with path.open('rb') as f:
        if f.read(4) != b'\x7fELF':
            continue
    scanned += 1
    b, row = file_row(path)
    matches = [s.decode('ascii') for s in re.findall(rb'[ -~]{5,}', b)
               if b'twoyi' in s.lower() and len(s) < 512]
    if 'twoyi' not in path.name.lower() and not matches:
        continue
    dyn = subprocess.check_output(['readelf', '-dW', str(path)], text=True)
    row['needed'] = re.findall(r'\(NEEDED\).*\[([^]]+)\]', dyn)
    row['twoyi_strings'] = sorted(set(matches))
    native.append(row)

report = dict(target_execution=False, scope='Framework JAR DEX definitions and strings, plus regular ELF files under system. Marker candidates are not a source diff or proof of every modification.',
    scanned_elf_count=scanned, framework_jars_with_markers=jars, native_marker_candidates=native)
(out/'guest13-custom-boundaries.json').write_text(json.dumps(report, indent=2, ensure_ascii=False)+'\n')
lines = ['STATIC CANDIDATE INVENTORY; NOT A COMPLETE SOURCE MODIFICATION LIST', '']
for row in jars:
    lines.append(row['path'])
    for dex in row['dex']:
        lines.extend('  CLASS '+s for s in dex['defined_twoyi_classes'])
        lines.extend('  STRING '+s for s in dex['matching_strings'] if len(s)<180 and ('/' in s or 'control' in s.lower() or 'socket' in s.lower()))
for row in native:
    lines.extend(['',row['path'], '  NEEDED '+', '.join(row['needed'])])
    lines.extend('  STRING '+s for s in row['twoyi_strings'] if len(s)<180 and (s.startswith('/') or 'socket' in s.lower() or 'control' in s.lower()))
(out/'guest13-custom-boundaries-selected.txt').write_text('\n'.join(lines)+'\n')
print('Scanned ELF:', scanned, 'native marker candidates:', len(native), 'framework JAR with markers:', len(jars))
for row in jars:
    print(row['path'], [c for d in row['dex'] for c in d['defined_twoyi_classes']])
print('Static extraction only; no guest execution')
