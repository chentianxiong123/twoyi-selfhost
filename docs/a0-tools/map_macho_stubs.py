#!/usr/bin/env python3
"""Map arm64 Mach-O __stubs addresses to their indirect-symbol names."""
import argparse
import struct
from pathlib import Path

LC_SEGMENT_64 = 0x19
LC_SYMTAB = 0x2
LC_DYSYMTAB = 0xB
S_SYMBOL_STUBS = 0x8

ap = argparse.ArgumentParser()
ap.add_argument("binary", type=Path)
ap.add_argument("addresses", nargs="*", type=lambda x: int(x, 0), help="optional stub VAs")
a = ap.parse_args()
d = a.binary.read_bytes()
if d[:4] != b"\xcf\xfa\xed\xfe":
    raise SystemExit("expected thin little-endian 64-bit Mach-O")
ncmds = struct.unpack_from("<I", d, 16)[0]
off = 32
sections = []
symtab = None
dysym = None
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", d, off)
    if cmd == LC_SEGMENT_64:
        nsects = struct.unpack_from("<I", d, off + 64)[0]
        p = off + 72
        for __ in range(nsects):
            sect = d[p:p + 16].split(b"\0", 1)[0].decode(errors="replace")
            seg = d[p + 16:p + 32].split(b"\0", 1)[0].decode(errors="replace")
            addr, secsize, fileoff = struct.unpack_from("<QQI", d, p + 32)
            flags, reserved1, reserved2 = struct.unpack_from("<III", d, p + 64)
            if flags & 0xff == S_SYMBOL_STUBS and reserved2:
                sections.append((seg + "," + sect, addr, secsize, fileoff, reserved1, reserved2))
            p += 80
    elif cmd == LC_SYMTAB:
        symtab = struct.unpack_from("<IIII", d, off + 8)
    elif cmd == LC_DYSYMTAB:
        dysym = struct.unpack_from("<18I", d, off + 8)
    off += size
if not symtab or not dysym:
    raise SystemExit("missing symbol metadata")
symoff, nsyms, stroff, strsize = symtab
indoff, nind = dysym[12], dysym[13]
strings = d[stroff:stroff + strsize]
names = []
for i in range(nsyms):
    strx = struct.unpack_from("<I", d, symoff + i * 16)[0]
    if strx >= len(strings):
        names.append("")
        continue
    end = strings.find(b"\0", strx)
    names.append(strings[strx:end if end >= 0 else len(strings)].decode(errors="replace"))
indirect = [struct.unpack_from("<I", d, indoff + i * 4)[0] for i in range(nind)]
wanted = set(a.addresses)
for name, addr, size, fileoff, first, stride in sections:
    for i in range(size // stride):
        va = addr + i * stride
        if wanted and va not in wanted:
            continue
        ix = first + i
        if ix >= len(indirect):
            symbol = "<indirect index out of range>"
        else:
            si = indirect[ix] & 0x3fffffff
            symbol = names[si] if si < len(names) else "<symbol index out of range>"
        print(f"{name} 0x{va:x} {symbol}")
