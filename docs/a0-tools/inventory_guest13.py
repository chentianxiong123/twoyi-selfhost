#!/usr/bin/env python3
"""Read-only inventory; resolve absolute links inside the supplied guest root."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import re
import struct


def resolve_guest(root, rel):
    pending = list(PurePosixPath('/' + rel.lstrip('/')).parts[1:])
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
                raise ValueError('symlink loop: ' + rel)
            target = os.readlink(candidate)
            if target.startswith('/'):
                done = []
            pending = list(PurePosixPath(target).parts) + pending
            pending = [p for p in pending if p != '/']
        else:
            done.append(part)
    return root.joinpath(*done)


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def elf_info(path):
    data = path.read_bytes()
    if data[:6] != b'\x7fELF\x02\x01':
        return {'elf64_le': False}
    eh = struct.unpack_from('<16sHHIQQQIHHHHHH', data)
    result = {'machine': eh[2], 'type': eh[1], 'entry': hex(eh[4])}
    segments = []
    dynamic = None
    for i in range(eh[10]):
        ph = struct.unpack_from('<IIQQQQQQ', data, eh[5] + i * eh[9])
        if ph[0] == 1:
            segments.append(ph)
        elif ph[0] == 2:
            dynamic = ph
        elif ph[0] == 3:
            result['interpreter'] = data[ph[2]:ph[2] + ph[5]].rstrip(b'\0').decode()
    if dynamic:
        tags = {}
        for offset in range(dynamic[2], dynamic[2] + dynamic[5], 16):
            tag, value = struct.unpack_from('<qQ', data, offset)
            if tag == 0:
                break
            tags.setdefault(tag, []).append(value)
        if 5 in tags:
            address = tags[5][0]
            for ph in segments:
                if ph[3] <= address < ph[3] + ph[5]:
                    start = ph[2] + address - ph[3]
                    def string_at(index):
                        pos = start + index
                        return data[pos:data.index(b'\0', pos)].decode(errors='replace')
                    result['needed'] = [string_at(v) for v in tags.get(1, [])]
                    result['runpath'] = [string_at(v) for v in tags.get(29, [])]
                    break
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    root = args.root.absolute()
    paths = []
    for base, dirs, files in os.walk(root, followlinks=False):
        for name in files:
            p = Path(base) / name
            if not p.is_symlink() and p.is_file():
                paths.append(p.relative_to(root).as_posix())
    paths.sort()
    def record(rel, elf=False, hashed=False):
        p = resolve_guest(root, rel)
        item = {'requested': rel, 'resolved': p.relative_to(root).as_posix(), 'exists': p.is_file()}
        if p.is_file():
            item['size'] = p.stat().st_size
            if hashed:
                item['sha256'] = digest(p)
            if elf:
                item['elf'] = elf_info(p)
        return item
    properties = {}
    for rel in paths:
        if rel.endswith('.prop') and not rel.startswith('data/'):
            p = root / rel
            if p.stat().st_size < 200000:
                properties[rel] = {'sha256': digest(p), 'text': p.read_text(errors='replace')}
    art = []
    for rel in paths:
        if rel.endswith(('.art', '.oat', '.odex', '.vdex', '.prof', '.bprof')):
            item = record(rel, hashed=True)
            item['magic_hex'] = (root / rel).open('rb').read(16).hex()
            art.append(item)
    classpaths = {}
    for rel in paths:
        if '/classpaths/' in rel and rel.endswith('.pb'):
            p = root / rel
            classpaths[rel] = {'size': p.stat().st_size, 'sha256': digest(p),
                              'printable_runs': [s.decode() for s in re.findall(rb'[ -~]{4,}', p.read_bytes())]}
    selected = ['system/bin/init', 'system/bin/bootstrap/linker64',
                'system/lib64/bootstrap/libc.so', 'system/bin/linker64',
                'apex/com.android.runtime/bin/linker64',
                'apex/com.android.runtime/lib64/bionic/libc.so',
                'apex/com.android.art/bin/dalvikvm64', 'system/bin/app_process64',
                'system/bin/toybox', 'system/bin/servicemanager',
                'system/bin/surfaceflinger', 'system/lib64/libbinder.so']
    graphics = [p for p in paths if any(t in p.lower() for t in
                 ['hwcomposer', 'gralloc', 'vulkan', 'angle', 'gfxstream'])
                and p.endswith('.so')]
    configs = {}
    for rel in paths:
        if ('/vintf/' in rel and rel.endswith('.xml')) or (
                '/init/' in rel and rel.endswith('.rc') and any(t in rel for t in
                ['zygote', 'composer', 'surfaceflinger', 'twoyi', 'hw/init.rc'])):
            p = root / rel
            if p.stat().st_size < 150000:
                configs[rel] = {'sha256': digest(p), 'text': p.read_text(errors='replace')}
    result = {'scope': 'Static Twoyi iOS 1.5.1 Android13 fixture; not Waydroid OTA or boot evidence',
              'timestamp': datetime.datetime.now(datetime.timezone.utc).isoformat(),
              'host': platform.node(), 'host_arch': platform.machine(), 'root': str(root),
              'regular_files_no_follow': len(paths),
              'root_links': {p.name: os.readlink(p) for p in root.iterdir() if p.is_symlink()},
              'properties': properties, 'classpaths': classpaths, 'art': art,
              'selected_elf': [record(p, elf=True, hashed=True) for p in selected],
              'graphics_elf': [record(p, elf=True, hashed=True) for p in graphics],
              'configs': configs}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n')
    print(json.dumps({'output': str(args.output), 'files': len(paths),
                      'art_files': len(art), 'art_bytes': sum(p.get('size', 0) for p in art),
                      'graphics_libraries': len(graphics), 'configs': len(configs)}, ensure_ascii=False))


if __name__ == '__main__':
    main()
