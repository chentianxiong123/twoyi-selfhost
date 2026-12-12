import struct
import sys

src, dst = sys.argv[1:]
data = bytearray(open(src, 'rb').read())
if data[0:4] != b'\x7fELF':
    raise SystemExit('not ELF')
fields = list(struct.unpack_from('<16sHHIQQQIHHHHHH', data, 0))
phoff, phentsize, phnum = fields[5], fields[9], fields[10]
if phoff != 64 or phentsize != 56 or phnum != 1:
    raise SystemExit('unexpected fixture layout')
load = list(struct.unpack_from('<IIQQQQQQ', data, phoff))
interp_off = 0x200
interp_vaddr = load[3] + interp_off
name = b'/guest/ld-mini\x00'
data[interp_off:interp_off + len(name)] = name
ph = struct.pack('<IIQQQQQQ', 3, 4, interp_off, interp_vaddr, interp_vaddr,
                 len(name), len(name), 1)
data[phoff + phentsize:phoff + 2 * phentsize] = ph
fields[10] = 2
struct.pack_into('<16sHHIQQQIHHHHHH', data, 0, *fields)
open(dst, 'wb').write(data)
