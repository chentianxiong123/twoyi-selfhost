#!/usr/bin/env python3
"""Compare bounded exact byte markers; absence is not a compatibility verdict."""
from pathlib import Path
import hashlib
import json
import mmap
import struct

work = Path.home() / 'twoyi-work'
out = work / 'a0/evidence'
contract = json.loads((out / 'vulkan13-handshake-contract.json').read_text())
markers = {'request_magic_raw': b'TWYIGFXQ', 'response_magic_raw': b'TWYIGFXA',
    'fingerprint32a_raw': bytes.fromhex(contract['fingerprint_32a']),
    'fingerprint32b_raw': bytes.fromhex(contract['fingerprint_32b'])}
samples = [out / 'libtwoyi.so', work / 'a0/ios151/Twoyi']
rows = []
for p in samples:
    row = dict(sample=str(p), exact_raw={}, mov_magic_candidates=[])
    with p.open('rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as b:
        row['sha256'] = hashlib.sha256(b).hexdigest()
        for name, pattern in markers.items():
            at, hits = 0, []
            while True:
                at = b.find(pattern, at)
                if at < 0:
                    break
                hits.append(hex(at))
                at += 1
            row['exact_raw'][name] = hits
        # Locate MOVZ Xt,#0x5754 then three matching MOVK within the next 31 words.
        # Candidate only: this deliberately does not prove reaching definitions.
        for reg in range(31):
            at = 0
            pattern = struct.pack('<I', 0xd28aea80 | reg)
            while True:
                at = b.find(pattern, at)
                if at < 0:
                    break
                if at % 4 == 0:
                    words = struct.unpack_from('<32I', b, at)
                    middle1 = 0xf2a92b20 | reg
                    middle2 = 0xf2c8c8e0 | reg
                    for name, last in [('request', 0xf2ea2b00 | reg), ('response', 0xf2e82b00 | reg)]:
                        if middle1 in words and middle2 in words and last in words:
                            row['mov_magic_candidates'].append(dict(offset=hex(at), reg=reg, kind=name))
                at += 1
    rows.append(row)
report = dict(scope='Exact markers and bounded MOV sequence candidates only; no complete search of optimized encodings, decoded constants, register liveness or protocol handlers.', samples=rows)
(out / 'gfxstream13-host-marker-comparison.json').write_text(json.dumps(report, indent=2) + chr(10))
print(json.dumps(report, indent=2))
