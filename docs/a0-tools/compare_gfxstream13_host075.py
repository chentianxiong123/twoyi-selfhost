#!/usr/bin/env python3
"""Prove specific static client/server handshake mismatches; no guest execution."""
from pathlib import Path
import hashlib
import json
import struct
import subprocess

work = Path.home() / 'twoyi-work'
out = work / 'a0/evidence'
p = out / 'libtwoyi.so'
b = p.read_bytes()
assert hashlib.sha256(b).hexdigest() == '5169a972d6741ace5a9445bde5b3fb4c2f8c06cc4fb1c0cada9f46371c349c72'
expected = {0x5d3698:0x52800e16, 0x5d37a4:0x7100151f, 0x5d37a8:0x54001be9,
    0x5d37ac:0x52800096, 0x5d37b0:0x14000032, 0x5d38dc:0x39029ff6,
    0x5d3920:0x52800c02, 0x5d3924:0x9400014a, 0x5d392c:0x35000b16,
    0x5d3794:0x7101c19f, 0x5d379c:0x7100055f}
for a, word in expected.items():
    # All selected VAs are in first PT_LOAD: VA equals file offset.
    assert struct.unpack_from('<I', b, a)[0] == word, hex(a)
host_a = b[0x7ed6d:0x7ed8d]
host_b = b[0x7ed8d:0x7edad]
assert host_a == struct.pack('<4Q', 0xfff8cb4c32b23930, 0x2e395e4326315e7b, 0x6ab76b6963f7d5ac, 0x7450d7fcb918a2ed)
guest = json.loads((out / 'vulkan13-handshake-contract.json').read_text())
assert host_b.hex() == guest['fingerprint_32b']
assert host_a.hex() != guest['fingerprint_32a']
major, minor = struct.unpack_from('<HH', b, 0x7be70)
assert major == 1 and minor == 5
request_minor = guest['request_minor']
# Reproduce the observed unsigned cmp #5 / b.ls branch, not a host execution.
status = 0 if request_minor <= 5 else 4
assert request_minor == 6 and status == 4
phoff = struct.unpack_from('<Q', b, 32)[0]
psz, count = struct.unpack_from('<HH', b, 54)
calls = []
for i in range(count):
    kind, flags, offset, va, pa, filesz, memsz, align = struct.unpack_from('<IIQQQQQQ', b, phoff+i*psz)
    if kind != 1 or not flags & 1:
        continue
    for delta in range(0, filesz-3, 4):
        ins = struct.unpack_from('<I', b, offset+delta)[0]
        if ins & 0xfc000000 != 0x94000000:
            continue
        disp = ins & 0x3ffffff
        if disp & 0x2000000:
            disp -= 0x4000000
        caller = va + delta
        if caller + disp*4 == 0x5d3604:
            calls.append(hex(caller))
report = dict(host_sha256=hashlib.sha256(b).hexdigest(), host_handler='0x5d3604',
    host_minor_max=5, host_response_minor=minor, guest_request_minor=request_minor,
    simulated_branch_status=status, host_fingerprint32a=host_a.hex(), guest_fingerprint32a=guest['fingerprint_32a'],
    fingerprint32a_equal=False, fingerprint32b_equal=True, instruction_checks=len(expected),
    direct_callers=calls, target_execution=False,
    scope='Static rejection by this observed host handler for unmodified 13 request. Endpoint dispatch and any alternative handlers not exhaustively proven. Does not prove whole project impossible or patching version sufficient.')
(out / 'gfxstream13-vs-host075-contract.json').write_text(json.dumps(report, indent=2) + chr(10))
dis = subprocess.check_output(['aarch64-linux-gnu-objdump', '-d', '--start-address=0x5d3604', '--stop-address=0x5d3e50', str(p)], text=True)
(out / 'libtwoyi075-gfx-handshake-candidate.dis').write_text(dis)
print('PASS:', len(expected), 'instructions; static status=4 for minor6 versus host max5; fingerprint A differs; no target execution')
print(json.dumps(report, indent=2))
