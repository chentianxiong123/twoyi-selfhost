#!/usr/bin/env python3
"""Find direct arm64 ADR/ADRP+ADD references to strings in a 64-bit Mach-O.

This intentionally handles only thin, little-endian ARM64 Mach-O images. It is
an address-finding aid, not a complete disassembler or proof of call behavior.
"""
from __future__ import annotations

import argparse
import hashlib
import struct
from pathlib import Path

LC_SEGMENT_64 = 0x19


def read_macho(path: Path):
    data = path.read_bytes()
    if len(data) < 32 or data[:4] != b"\xcf\xfa\xed\xfe":
        raise SystemExit("expected thin little-endian 64-bit Mach-O")
    magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, reserved = struct.unpack_from("<IiiIIIII", data)
    if cputype != 0x0100000C:
        raise SystemExit(f"expected arm64 Mach-O cputype, got 0x{cputype:x}")
    segments = []
    off = 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<II", data, off)
        if cmdsize < 8 or off + cmdsize > len(data):
            raise SystemExit("invalid Mach-O load command bounds")
        if cmd == LC_SEGMENT_64:
            segname = data[off + 8:off + 24].split(b"\0", 1)[0].decode(errors="replace")
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<QQQQ", data, off + 24)
            maxprot, initprot, nsects, segflags = struct.unpack_from("<IIII", data, off + 56)
            sections = []
            sec_off = off + 72
            for _ in range(nsects):
                sectname = data[sec_off:sec_off + 16].split(b"\0", 1)[0].decode(errors="replace")
                secseg = data[sec_off + 16:sec_off + 32].split(b"\0", 1)[0].decode(errors="replace")
                addr, size, file_offset, align, reloff, nreloc, secflags = struct.unpack_from("<QQIIII I", data, sec_off + 32)
                sections.append({"name": f"{secseg},{sectname}", "addr": addr, "size": size, "offset": file_offset, "flags": secflags})
                sec_off += 80
            segments.append({"name": segname, "vmaddr": vmaddr, "vmsize": vmsize, "fileoff": fileoff, "filesize": filesize, "initprot": initprot, "sections": sections})
        off += cmdsize
    return data, segments


def sign_extend(value: int, bits: int) -> int:
    sign = 1 << (bits - 1)
    return (value ^ sign) - sign


def find_refs(data: bytes, sections, targets):
    target_by_page = {}
    target_by_va = {}
    for target in targets:
        target_by_va.setdefault(target["va"], []).append(target["value"])
        target_by_page.setdefault(target["va"] & ~0xFFF, set()).add(target["va"])
    refs = []
    for sec in sections:
        if not sec.get("exec") or sec["offset"] + sec["size"] > len(data):
            continue
        start, end = sec["offset"], sec["offset"] + sec["size"]
        first = (start + 3) & ~3
        last = end - 3
        for pos in range(first, last, 4):
            insn = struct.unpack_from("<I", data, pos)[0]
            pc = sec["addr"] + (pos - start)
            # ADR xD, target: PC-relative signed 21-bit byte offset.
            if insn & 0x9F000000 == 0x10000000:
                imm = ((insn >> 29) & 3) | (((insn >> 5) & 0x7FFFF) << 2)
                dest = pc + sign_extend(imm, 21)
                if dest in target_by_va:
                    for value in target_by_va[dest]:
                        refs.append({"value": value, "pc": pc, "kind": "ADR", "detail": f"target=0x{dest:x}"})
            # ADRP xD, target page; search the next 16 instructions for ADD xN,xD,#lo12.
            if insn & 0x9F000000 != 0x90000000:
                continue
            imm = ((insn >> 29) & 3) | (((insn >> 5) & 0x7FFFF) << 2)
            page = (pc & ~0xFFF) + (sign_extend(imm, 21) << 12)
            possible = target_by_page.get(page)
            if not possible:
                continue
            base_reg = insn & 31
            for ahead in range(1, 17):
                p2 = pos + ahead * 4
                if p2 + 4 > end:
                    break
                add = struct.unpack_from("<I", data, p2)[0]
                # ADD (immediate), W/Xn, W/Xm, #imm12{, LSL #12}.
                if add & 0x7F000000 != 0x11000000:
                    continue
                rn = (add >> 5) & 31
                if rn != base_reg:
                    continue
                amount = (add >> 10) & 0xFFF
                if (add >> 22) & 1:
                    amount <<= 12
                dest = page + amount
                if dest in possible:
                    for target in targets:
                        if target["va"] == dest:
                            refs.append({"value": target["value"], "pc": pc, "kind": "ADRP+ADD", "detail": f"adrp=0x{pc:x}, add=0x{sec['addr'] + p2 - start:x}, target=0x{dest:x}, rd={add & 31}"})
    unique = {}
    for ref in refs:
        key = (ref["value"], ref["pc"], ref["kind"], ref["detail"])
        unique[key] = ref
    return sorted(unique.values(), key=lambda x: (x["value"], x["pc"]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("binary", type=Path)
    ap.add_argument("strings", nargs="+", help="exact ASCII strings to locate and cross-reference")
    args = ap.parse_args()
    data, segments = read_macho(args.binary)
    sections = []
    for seg in segments:
        for sec in seg["sections"]:
            sections.append({**sec, "exec": bool(seg["initprot"] & 4)})
    targets = []
    for value in args.strings:
        needle = value.encode("ascii") + b"\0"
        offset = data.find(needle)
        if offset < 0:
            print(f"STRING {value!r}: not found")
            continue
        sec = next((s for s in sections if s["offset"] <= offset < s["offset"] + s["size"]), None)
        if sec is None:
            print(f"STRING {value!r}: fileoff=0x{offset:x}, no section mapping")
            continue
        va = sec["addr"] + offset - sec["offset"]
        targets.append({"value": value, "offset": offset, "va": va})
        print(f"STRING {value!r}: section={sec['name']} fileoff=0x{offset:x} va=0x{va:x}")
    print(f"MACHO sha256={hashlib.sha256(data).hexdigest()} bytes={len(data)} sections={len(sections)}")
    for ref in find_refs(data, sections, targets):
        print(f"REF {ref['value']!r}: pc=0x{ref['pc']:x} kind={ref['kind']} {ref['detail']}")


if __name__ == "__main__":
    main()
