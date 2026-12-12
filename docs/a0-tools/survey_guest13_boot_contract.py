#!/usr/bin/env python3
"""Extract declared RC graph and ELF dependencies. Never execute guest."""
from pathlib import Path
import hashlib
import json
import os
import posixpath
import shlex
import subprocess

work = Path.home() / 'twoyi-work'
root = work / 'extract/ios/erofs_out'
out = work / 'a0/evidence'
newline = chr(10)

def resolve_guest(path):
    pending = posixpath.normpath(path).split('/')
    done = []
    links = 0
    while pending:
        part = pending.pop(0)
        if part in ('', '.'):
            continue
        if part == '..':
            if done:
                done.pop()
            continue
        candidate = root.joinpath(*done, part)
        if candidate.is_symlink():
            links += 1
            if links > 40:
                raise ValueError('guest symlink loop: ' + path)
            target = os.readlink(candidate)
            if target.startswith('/'):
                done = []
            pending = target.split('/') + pending
        else:
            done.append(part)
    return root.joinpath(*done)

def inspect_elf(guest):
    p = resolve_guest(guest)
    row = dict(guest=guest, resolved=str(p.relative_to(root)), exists=p.is_file())
    if not p.is_file():
        return row
    b = p.read_bytes()
    row.update(size=len(b), sha256=hashlib.sha256(b).hexdigest())
    if b[:4] != bytes([127, 69, 76, 70]):
        row['format'] = 'non-ELF'
        return row
    row['format'] = 'ELF'
    ph = subprocess.check_output(['readelf', '-lW', str(p)], text=True)
    dyn = subprocess.check_output(['readelf', '-dW', str(p)], text=True)
    row['interpreter'] = [s.split('interpreter: ', 1)[1].split(']')[0] for s in ph.splitlines() if 'Requesting program interpreter:' in s]
    row['needed'] = [s.split('[', 1)[1].split(']')[0] for s in dyn.splitlines() if '(NEEDED)' in s]
    notes = subprocess.check_output(['readelf', '-nW', str(p)], text=True)
    row['build_id'] = [s.split('Build ID:', 1)[1].strip() for s in notes.splitlines() if 'Build ID:' in s]
    return row

services, actions, files, imports = [], [], [], []
seen = set()
def parse_rc(guest):
    if guest in seen:
        return
    seen.add(guest)
    p = resolve_guest(guest)
    if not p.is_file():
        imports.append(dict(path=guest, exists=False))
        return
    files.append(dict(path=guest, sha256=hashlib.sha256(p.read_bytes()).hexdigest()))
    lines = p.read_text().replace(chr(92) + newline, '').splitlines()
    current = None
    for line_no, line in enumerate(lines, 1):
        stripped = line.strip()
        if not stripped or stripped.startswith('#'):
            continue
        if not line[0].isspace() and stripped.split()[0] in ('service', 'on', 'import'):
            words = shlex.split(stripped, comments=True)
            if words[0] == 'import':
                imports.append(dict(path=words[1], declared_by=guest))
                parse_rc(words[1])
                current = None
            elif words[0] == 'service':
                current = dict(name=words[1], argv=words[2:], file=guest, line=line_no, options=[])
                services.append(current)
            else:
                current = dict(trigger=stripped[3:], file=guest, line=line_no, commands=[])
                actions.append(current)
        elif current is not None:
            current['options' if 'name' in current else 'commands'].append(stripped)

parse_rc('/system/etc/init/hw/init.twoyi.rc')
for service in services:
    service['executable'] = inspect_elf(service['argv'][0])
selected = ['/system/bin/init', '/system/bin/bootstrap/linker64',
    '/system/lib64/libbinder.so', '/apex/com.android.vndk.v33/lib64/libbinder.so',
    '/vendor/lib64/hw/hwcomposer.twoyi.so', '/vendor/lib64/hw/vulkan.twoyi.so',
    '/vendor/lib64/egl/libEGL_emulation.so', '/vendor/lib64/libandroidemu.so']
report = dict(scope='Declared graph rooted at init.twoyi.rc and literal imports only; additional directory scans and runtime behavior unverified.',
    target_execution=False, files=files, imports=imports, services=services, actions=actions, selected=[inspect_elf(p) for p in selected])
(out / 'guest13-boot-contract.json').write_text(json.dumps(report, indent=2, ensure_ascii=False) + newline)
text = ['# Android 13 declared init graph', '', report['scope'], '']
for action in actions:
    commands = [c for c in action['commands'] if c.split()[0] in ('start', 'exec_start', 'trigger', 'wait_for_prop', 'load_exports', 'load_persist_props')]
    if commands:
        text.append('on ' + action['trigger'])
        text.extend('  ' + c for c in commands)
for service in services:
    text.extend(['', 'service ' + service['name'] + ' ' + ' '.join(service['argv']), '  ELF ' + json.dumps(service['executable'], ensure_ascii=False)])
(out / 'guest13-boot-contract-selected.txt').write_text(newline.join(text) + newline)
assert len({s['name'] for s in services}) == len(services), 'duplicate service declaration'
missing = [s['name'] for s in services if not s['executable']['exists']]
print('Declared services:', len(services), 'actions:', len(actions), 'parsed RC:', len(files), 'missing executables:', missing)
print('Static extraction only; no guest execution')
