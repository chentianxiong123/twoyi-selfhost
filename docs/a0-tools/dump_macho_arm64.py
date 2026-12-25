#!/usr/bin/env python3
"""Dump a bounded arm64 Mach-O virtual-address range with Capstone."""
import argparse, struct
from pathlib import Path
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
ap = argparse.ArgumentParser()
ap.add_argument("binary", type=Path)
ap.add_argument("va", type=lambda x: int(x, 0))
ap.add_argument("--before", type=lambda x: int(x, 0), default=0x40)
ap.add_argument("--after", type=lambda x: int(x, 0), default=0x80)
a = ap.parse_args()
d = a.binary.read_bytes()
if d[:4] != b"\xcf\xfa\xed\xfe": raise SystemExit("expected thin little-endian 64-bit Mach-O")
ncmds = struct.unpack_from("<I", d, 16)[0]
off = 32; sections = []
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", d, off)
    if cmd == 0x19:
        initprot = struct.unpack_from("<I", d, off + 60)[0]
        nsects = struct.unpack_from("<I", d, off + 64)[0]
        p = off + 72
        for __ in range(nsects):
            sect = d[p:p+16].split(b"\0",1)[0].decode(errors="replace")
            seg = d[p+16:p+32].split(b"\0",1)[0].decode(errors="replace")
            addr, secsize, fileoff = struct.unpack_from("<QQI", d, p+32)
            sections.append((addr, secsize, fileoff, bool(initprot & 4), seg+","+sect))
            p += 80
    off += size
hit = next((s for s in sections if s[0] <= a.va < s[0]+s[1] and s[3]), None)
if not hit: raise SystemExit(f"VA 0x{a.va:x} is not in an executable section")
addr, size, fileoff, _, name = hit
lo = max(addr, a.va-a.before); hi = min(addr+size, a.va+a.after)
start = fileoff+(lo-addr); blob=d[start:start+(hi-lo)]
print(f"section={name} VA=0x{lo:x}..0x{hi:x} fileoff=0x{start:x}")
md=Cs(CS_ARCH_ARM64, CS_MODE_ARM); md.detail=True
for ins in md.disasm(blob, lo): print(f"{ins.address:016x}: {ins.bytes.hex():<16} {ins.mnemonic:<8} {ins.op_str}")
