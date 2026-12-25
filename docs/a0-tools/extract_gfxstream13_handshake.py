#!/usr/bin/env python3
"""Recover bounded TwoyiSocketStream handshake constants, no guest execution."""
from pathlib import Path
import hashlib
import json
import struct
import subprocess

work = Path.home() / 'twoyi-work'
out = work / 'a0/evidence'
p = work / 'extract/ios/erofs_out/system/vendor/lib64/hw/vulkan.twoyi.so'
b = p.read_bytes()
assert hashlib.sha256(b).hexdigest() == '7b7daaa5d251fe22e57e5c71557df910f2fb3db502160b1e9f19204699ee2ad4'
phoff = struct.unpack_from('<Q', b, 32)[0]
psz, pnum = struct.unpack_from('<HH', b, 54)
segs = [struct.unpack_from('<IIQQQQQQ', b, phoff + i*psz) for i in range(pnum)]
def data(va, size):
    for kind, flags, offset, vaddr, paddr, filesz, memsz, align in segs:
        if kind == 1 and vaddr <= va and va + size <= vaddr + filesz:
            return b[offset + va-vaddr:offset + va-vaddr+size]
    raise ValueError(hex(va))
expected = {0x2de54:0x52800e02, 0x2dfb0:0x52800c02,
    0x2de30:0xd28aea88, 0x2de38:0xf2a92b28, 0x2de40:0xf2c8c8e8, 0x2de48:0xf2ea2b08,
    0x2e020:0xd28aea8e, 0x2e028:0xf2a92b2e, 0x2e02c:0xf2c8c8ee, 0x2e034:0xf2e82b0e,
    0x2e070:0x7101819f, 0x2e078:0x7100057f, 0x2e080:0x7100193f,
    0x2e0f4:0x7100055f, 0x2e1e4:0x35fff6e3, 0x2e20c:0x52800469,
    0x2de64:0x52800468, 0x2de3c:0x52800c6a,
    0x2df1c:0x94000111, 0x2dfc0:0x9400011b}
for a, word in expected.items():
    assert struct.unpack('<I', data(a, 4))[0] == word, hex(a)
header = data(0xa2f0, 8)
assert header == bytes.fromhex('0100060070000140')
fingerprints = data(0xa520, 64)
compared = struct.pack('<8Q', 0x6d142695512171c1, 0x780e651a8a07c592,
    0x317beb52db4b2299, 0xd82dee84cd39dd2c, 0x003b73258e22ee2e,
    0xaf72ab4ae21ee265, 0x33c42cb6c1abd519, 0x0c5465fdcc163f22)
assert fingerprints == compared
request = bytearray(112)
request[:8] = b'TWYIGFXQ'
request[8:16] = header
request[23] = 1
struct.pack_into('<Q', request, 24, 0x23)
request[48:] = fingerprints
assert request[:8] == struct.pack('<Q', 0x5158464749595754)
# Bytes 32..39 (PUID) and 40..47 (atomic sequence) intentionally stay zero here.
# This is a format template, not an accepted live connection request.
(out / 'vulkan13-handshake-request-template.hex').write_text(request.hex() + chr(10))
report = dict(sample_sha256=hashlib.sha256(b).hexdigest(), instruction_checks=len(expected),
    request_size=112, response_size=96, request_magic='TWYIGFXQ', response_magic='TWYIGFXA',
    request_header_hex=header.hex(), major=1, request_minor=6, accepted_response_minor_max=6,
    requested_features_default='0x23', requested_features_direct_shared='0x63', required_response_features='0x23',
    fingerprint_32a=fingerprints[:32].hex(), fingerprint_32b=fingerprints[32:].hex(),
    response_checked_fields={'0':'magic[8]', '8':'u16 major=1', '10':'u16 minor<=6', '12':'u16 size=96',
        '14':'u8=1', '15':'u8 status=0', '20':'u32 in [4096,67108864]; field semantic unverified',
        '24':'u64 features must contain 0x23', '32':'fingerprint32a', '64':'fingerprint32b'},
    request_variable_fields={'32':'u64 getPuid() nonzero; identity generation not fully recovered',
        '40':'u64 old value of atomic fetch_add(1); initial state not recovered'},
    target_execution=False, scope='Client connect and exact I/O only. Host acceptance, feature bit semantics, frame/FD protocol and renderer compatibility unverified.')
(out / 'vulkan13-handshake-contract.json').write_text(json.dumps(report, indent=2) + chr(10))
dis = subprocess.check_output(['aarch64-linux-gnu-objdump', '-d', '--start-address=0x2dcbc', '--stop-address=0x2e500', str(p)], text=True)
(out / 'vulkan13-handshake-selected.dis').write_text(dis)
print('PASS:', len(expected), 'instructions; 112/96 B handshake; request and response fingerprints agree; target not executed')
print(json.dumps(report, indent=2))
