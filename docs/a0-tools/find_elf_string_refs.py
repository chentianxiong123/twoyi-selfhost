#!/usr/bin/env python3
"""Bounded ELF64 AArch64 ADRP+ADD string-reference candidates; static only."""
from pathlib import Path
import argparse
import hashlib
import json
import struct

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument('elf', type=Path)
ap.add_argument('output', type=Path)
ap.add_argument('needles', nargs='+')
args = ap.parse_args()
b = args.elf.read_bytes()
assert b[:6] == bytes([127, 69, 76, 70, 2, 1])
shoff = struct.unpack_from('<Q', b, 40)[0]
size, count, strindex = struct.unpack_from('<HHH', b, 58)
sections = [struct.unpack_from('<IIQQQQIIQQ', b, shoff + i * size) for i in range(count)]
st = sections[strindex]
names = b[st[4]:st[4]+st[5]]
def sname(s):
    return names[s[0]:].split(bytes([0]), 1)[0].decode()
def tova(offset):
    for s in sections:
        if s[1] != 8 and s[4] <= offset < s[4] + s[5]:
            return s[3] + offset - s[4]
    raise ValueError(offset)
strings = []
for needle in args.needles:
    start = 0
    while True:
        at = b.find(needle.encode(), start)
        if at < 0:
            break
        start = at + 1
        text = b[at:b.index(bytes([0]), at)].decode(errors='replace')
        strings.append(dict(needle=needle, va=tova(at), offset=at, text=text, refs=[]))
targets = {s['va']:s for s in strings}
for s in sections:
    if not s[2] & 4:
        continue
    words = struct.unpack_from('<' + 'I' * (s[5] // 4), b, s[4])
    for i, ins in enumerate(words):
        if ins & 0x9f000000 != 0x90000000:
            continue
        reg = ins & 31
        imm = ((ins >> 5) & 0x7ffff) << 2 | ((ins >> 29) & 3)
        if imm & (1 << 20):
            imm -= 1 << 21
        pc = s[3] + i * 4
        page = (pc & ~4095) + (imm << 12)
        for j in range(i+1, min(i+9, len(words))):
            add = words[j]
            if add & 0xff000000 != 0x91000000 or (add >> 5) & 31 != reg:
                continue
            value = page + (((add >> 10) & 4095) << (12 if (add >> 22) & 1 else 0))
            if value in targets:
                targets[value]['refs'].append(dict(adrp=hex(pc), add=hex(s[3]+j*4), register=reg))
report = dict(sample=str(args.elf), sha256=hashlib.sha256(b).hexdigest(),
    scope='Candidate ADRP plus following 8 instructions ADD; register clobber and control flow must be checked in original code.', strings=strings)
args.output.write_text(json.dumps(report, indent=2, ensure_ascii=False) + chr(10))
print(json.dumps(report, indent=2, ensure_ascii=False))
