#!/usr/bin/env python3
"""Round 2: recover DAT_, bRam and cRam byte expressions; no target execution."""
import ast
import argparse
import json
import operator
from pathlib import Path
import re
import struct

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("elf", type=Path)
parser.add_argument("decompiled", type=Path)
parser.add_argument("--image-base", type=lambda s: int(s, 0), default=0x100000)
args = parser.parse_args()
blob = args.elf.read_bytes()
if blob[:6] != b"\x7fELF\x02\x01":
    parser.error("requires ELF64 little-endian")
phoff = struct.unpack_from("<Q", blob, 32)[0]
entry_size, count = struct.unpack_from("<HH", blob, 54)
segments = [struct.unpack_from("<IIQQQQQQ", blob, phoff + i * entry_size)
            for i in range(count)]

def original_byte(address):
    va = address - args.image_base
    for kind, flags, offset, vaddr, paddr, filesz, memsz, align in segments:
        if kind == 1 and vaddr <= va < vaddr + memsz:
            return blob[offset + va - vaddr] if va - vaddr < filesz else 0
    raise ValueError(f"no PT_LOAD for Ghidra address {address:#x}")

binary = {ast.Add: operator.add, ast.Sub: operator.sub, ast.Mult: operator.mul,
          ast.BitAnd: operator.and_, ast.BitOr: operator.or_, ast.BitXor: operator.xor}
unary = {ast.Invert: operator.invert, ast.USub: operator.neg, ast.UAdd: operator.pos}

def constant_expression(node):
    if isinstance(node, ast.Constant):
        if isinstance(node.value, int):
            return node.value
        if isinstance(node.value, str) and len(node.value) == 1:
            return ord(node.value)
    if isinstance(node, ast.Name):
        match = re.fullmatch(r"(?:DAT_|[bc]Ram)([0-9a-f]+)", node.id)
        if match:
            return original_byte(int(match.group(1), 16))
    if isinstance(node, ast.BinOp) and type(node.op) in binary:
        return binary[type(node.op)](constant_expression(node.left), constant_expression(node.right))
    if isinstance(node, ast.UnaryOp) and type(node.op) in unary:
        return unary[type(node.op)](constant_expression(node.operand))
    raise ValueError("not a supported byte expression")

decoded = {}
pattern = r"\b(?:DAT_|[bc]Ram)([0-9a-f]+)\s*=(?!=)\s*([^;]+);"
for dest, expression in re.findall(pattern, args.decompiled.read_text()):
    if not re.search(r"\b(?:DAT_|[bc]Ram)[0-9a-f]+\b", expression):
        continue
    try:
        value = constant_expression(ast.parse(" ".join(expression.split()), mode="eval").body) & 255
    except (SyntaxError, ValueError):
        continue
    address = int(dest, 16)
    if address in decoded and decoded[address] != value:
        raise ValueError(f"conflicting assignments at {address:#x}")
    decoded[address] = value
groups = []
for address in sorted(decoded):
    if not groups or address != groups[-1][-1] + 1:
        groups.append([])
    groups[-1].append(address)
result = []
for group in groups:
    raw = bytes(decoded[address] for address in group)
    result.append(dict(ghidra_address=hex(group[0]),
                       elf_va=hex(group[0] - args.image_base),
                       size=len(raw),
                       decoded=raw.decode("ascii", errors="backslashreplace"),
                       hex=raw.hex()))
print(json.dumps(result, indent=2, ensure_ascii=False))
