#!/usr/bin/env python3
"""Extract and normalize the single embedded DEX from a VDEX 010 file.

This helper is scoped to the services.vdex samples in this project. It leaves
VDEX untouched. Recomputing DEX SHA-1/Adler-32 lets offline readers accept the
embedded bytes; it does not dequicken code items.
"""

from __future__ import annotations
import argparse
import hashlib
import struct
import zlib
from pathlib import Path

VDEX_MAGIC = b"vdex010\0"
DEX_OFFSET = 0x1C
DEX_MAGIC_PREFIX = b"dex\n"


def extract(source: Path, destination: Path) -> tuple[int, int, int, int]:
    vdex = source.read_bytes()
    if not vdex.startswith(VDEX_MAGIC):
        raise ValueError(f"expected VDEX 010 magic, got {vdex[:8]!r}")
    if len(vdex) < DEX_OFFSET + 0x24:
        raise ValueError("VDEX is too short to contain a DEX header")
    dex_view = vdex[DEX_OFFSET:]
    if not dex_view.startswith(DEX_MAGIC_PREFIX):
        raise ValueError(f"no DEX magic at VDEX offset 0x{DEX_OFFSET:x}")
    dex_size = struct.unpack_from("<I", dex_view, 0x20)[0]
    if dex_size < 0x70 or dex_size > len(dex_view):
        raise ValueError(f"invalid DEX file_size 0x{dex_size:x}")
    dex = bytearray(dex_view[:dex_size])
    original_checksum = struct.unpack_from("<I", dex, 8)[0]
    computed_checksum = zlib.adler32(dex[12:]) & 0xFFFFFFFF
    dex[12:32] = hashlib.sha1(dex[32:]).digest()
    struct.pack_into("<I", dex, 8, zlib.adler32(dex[12:]) & 0xFFFFFFFF)
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(dex)
    return DEX_OFFSET, dex_size, original_checksum, computed_checksum


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("vdex", type=Path)
    parser.add_argument("dex", type=Path)
    args = parser.parse_args()
    offset, size, stored, computed = extract(args.vdex, args.dex)
    print(f"DEX offset: 0x{offset:x}")
    print(f"DEX size: {size} bytes")
    print(f"stored Adler-32: 0x{stored:08x}")
    print(f"pre-normalization Adler-32: 0x{computed:08x}")
    print(f"normalized output: {args.dex}")
    print("Note: checksum normalization does not dequicken DEX instructions.")


if __name__ == "__main__":
    main()
