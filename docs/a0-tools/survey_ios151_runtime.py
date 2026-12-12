#!/usr/bin/env python3
"""Read-only Mach-O metadata and bounded ADRP+ADD string xref survey.

Run on Debian after extracting only Payload/Twoyi.app/Twoyi to a0/ios151/.
Does not load or execute target code. Xrefs are candidates, not a call graph.
"""
from pathlib import Path
import bisect
import hashlib
import json
import mmap
import struct
import subprocess

WORK = Path.home() / 'twoyi-work'
SAMPLE = WORK / 'a0/ios151/Twoyi'
OUT = WORK / 'a0/evidence'
TARGETS = [
    'unsupported syscall',
    'NEO_ABI_MISSING syscall=',
    '[%d:%d] syscall ',
    'NEO_UNSUPPORTED_INSTRUCTION ',
    'NEO_EXEC pid=',
    '--engine requires step or blocks',
]

def cstr(b):
    return b.split(b'\0', 1)[0].decode('utf-8', 'replace')

def uleb_all(data):
    value = shift = 0
    for b in data:
        value |= (b & 127) << shift
        if b & 128:
            shift += 7
        else:
            yield value
            value = shift = 0

def main():
    OUT.mkdir(exist_ok=True)
    with SAMPLE.open('rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as mm:
        hdr = struct.unpack_from('<8I', mm)
        assert hdr[0] == 0xfeedfacf
        sections = []
        commands = []
        symtab = function_cmd = None
        offset = 32
        image_base = None
        encryption = None
        for _ in range(hdr[4]):
            cmd, size = struct.unpack_from('<II', mm, offset)
            assert size >= 8 and offset + size <= 32 + hdr[5]
            commands.append(dict(cmd=hex(cmd), size=size))
            if cmd == 0x19:
                segment = cstr(mm[offset+8:offset+24])
                addr, vsize, fileoff, filesize = struct.unpack_from('<4Q', mm, offset+24)
                if segment == '__TEXT':
                    image_base = addr
                nsect = struct.unpack_from('<I', mm, offset+64)[0]
                for j in range(nsect):
                    pos = offset + 72 + j*80
                    name = cstr(mm[pos:pos+16])
                    address, secsize, secoff = struct.unpack_from('<QQI', mm, pos+32)
                    sections.append(dict(segment=segment, name=name, va=address, size=secsize, offset=secoff))
            elif cmd == 2:
                symtab = struct.unpack_from('<4I', mm, offset+8)
            elif cmd == 0x26:
                function_cmd = struct.unpack_from('<II', mm, offset+8)
            elif cmd == 0x2c:
                encryption = dict(zip(('cryptoff', 'cryptsize', 'cryptid', 'pad'), struct.unpack_from('<4I', mm, offset+8)))
            offset += size
        assert offset == 32 + hdr[5]
        assert image_base is not None and function_cmd and symtab
        starts = []
        address = image_base
        func_off, func_size = function_cmd
        for delta in uleb_all(mm[func_off:func_off+func_size]):
            if delta == 0:
                break
            address += delta
            starts.append(address)
        assert starts == sorted(set(starts))
        strings = next(s for s in sections if s['name'] == '__cstring')
        text = next(s for s in sections if s['name'] == '__text')
        raw = mm[strings['offset']:strings['offset']+strings['size']]
        rows = []
        p = 0
        for part in raw.split(b'\0'):
            if len(part) > 3:
                rows.append((strings['va']+p, part.decode('utf-8', 'replace')))
            p += len(part)+1
        (OUT/'ios151-cstrings.json').write_text(json.dumps([(hex(a), s) for a, s in rows], ensure_ascii=False, indent=2)+'\n')
        selected = {a: s for a, s in rows if any(s.startswith(t) for t in TARGETS)}
        pages = {a & ~4095 for a in selected}
        refs = []
        view = memoryview(mm)[text['offset']:text['offset']+text['size']]
        for i, (insn,) in enumerate(struct.iter_unpack('<I', view)):
            if insn & 0x9f000000 != 0x90000000:
                continue
            pc = text['va']+4*i
            imm = ((insn >> 5) & 0x7ffff) << 2 | ((insn >> 29) & 3)
            if imm & (1 << 20):
                imm -= 1 << 21
            page = (pc & ~4095)+(imm << 12)
            if page not in pages:
                continue
            rd = insn & 31
            for j in range(1, 9):
                if 4*(i+j+1) > len(view):
                    break
                add = struct.unpack_from('<I', view, 4*(i+j))[0]
                if add & 0xff800000 != 0x91000000 or ((add >> 5) & 31) != rd:
                    continue
                value = page + (((add >> 10) & 4095) << (12 if add & (1 << 22) else 0))
                if value not in selected:
                    continue
                k = bisect.bisect_right(starts, pc)-1
                assert k >= 0
                end = starts[k+1] if k+1 < len(starts) else text['va']+text['size']
                refs.append(dict(adrp=hex(pc), add=hex(pc+4*j), target=hex(value), string=selected[value], function_start=hex(starts[k]), function_end=hex(end), gap_instructions=j))
        del view
        dump_ranges = sorted({(int(r['function_start'],16),int(r['function_end'],16)) for r in refs})
        dumps = []
        for start,end in dump_ranges:
            limited = min(end,start+131072)
            off = text['offset']+start-text['va']
            binpath = OUT / ('ios151-fn-%x.bin' % start)
            binpath.write_bytes(mm[off:off+limited-start])
            result = subprocess.check_output(['aarch64-linux-gnu-objdump','-D','-b','binary','-m','aarch64','--adjust-vma='+hex(start),str(binpath)],text=True)
            dispath=binpath.with_suffix('.dis')
            dispath.write_text(result)
            dumps.append(dict(start=hex(start),end=hex(end),dump_end=hex(limited),file=dispath.name))
        sha = hashlib.sha256(mm).hexdigest()
        report = dict(sample=str(SAMPLE),size=len(mm),sha256=sha,crypt=encryption,sections=sections,function_start_count=len(starts),cstring_count=len(rows),targets={hex(a):s for a,s in selected.items()},candidate_xrefs=refs,dumps=dumps,scope='ADRP plus ADD within 8 instructions; no intervening clobber/callgraph proof; function boundaries from LC_FUNCTION_STARTS; target not executed')
        (OUT/'ios151-runtime-survey.json').write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n')
        print(json.dumps({k:report[k] for k in ('sha256','crypt','function_start_count','cstring_count','candidate_xrefs','dumps')},ensure_ascii=False,indent=2))

if __name__ == '__main__':
    main()
