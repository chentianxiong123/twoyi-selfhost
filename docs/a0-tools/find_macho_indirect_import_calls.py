#!/usr/bin/env python3
"""Find arm64 ADRP+LDR references to Mach-O imported function pointers."""
import argparse, struct
from pathlib import Path
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM

LC_SEGMENT_64, LC_SYMTAB, LC_DYSYMTAB = 0x19, 0x2, 0xB
S_NON_LAZY_SYMBOL_POINTERS, S_LAZY_SYMBOL_POINTERS = 0x6, 0x7

def sx(v, bits):
    s=1 << (bits-1); return (v ^ s)-s

ap=argparse.ArgumentParser()
ap.add_argument("binary", type=Path)
ap.add_argument("symbols", nargs="+", help="import names without leading underscore")
a=ap.parse_args(); d=a.binary.read_bytes()
if d[:4] != b"\xcf\xfa\xed\xfe": raise SystemExit("expected thin little-endian 64-bit Mach-O")
_,cpu,_,_,ncmds,_,_,_=struct.unpack_from("<IiiIIIII",d,0)
if cpu != 0x0100000c: raise SystemExit("expected arm64")
segments=[]; symtab=None; dysym=None; off=32
for _ in range(ncmds):
    cmd,sz=struct.unpack_from("<II",d,off)
    if cmd==LC_SEGMENT_64:
        name=d[off+8:off+24].split(b"\0",1)[0].decode(errors="replace")
        prot=struct.unpack_from("<I",d,off+60)[0]; ns=struct.unpack_from("<I",d,off+64)[0]
        p=off+72; secs=[]
        for __ in range(ns):
            sn=d[p:p+16].split(b"\0",1)[0].decode(errors="replace")
            sg=d[p+16:p+32].split(b"\0",1)[0].decode(errors="replace")
            addr,size,fo=struct.unpack_from("<QQI",d,p+32); flags=struct.unpack_from("<I",d,p+64)[0]
            r1,r2=struct.unpack_from("<II",d,p+68)
            secs.append(dict(name=sg+","+sn,addr=addr,size=size,off=fo,flags=flags,r1=r1,r2=r2,exec=bool(prot&4)))
            p+=80
        segments.append(secs)
    elif cmd==LC_SYMTAB: symtab=struct.unpack_from("<IIII",d,off+8)
    elif cmd==LC_DYSYMTAB: dysym=struct.unpack_from("<18I",d,off+8)
    off+=sz
if not symtab or not dysym: raise SystemExit("missing symbol metadata")
symoff,nsyms,stroff,strsize=symtab; indoff,nind=dysym[12],dysym[13]
strings=d[stroff:stroff+strsize]; names=[]
for i in range(nsyms):
    strx=struct.unpack_from("<I",d,symoff+i*16)[0]
    if strx>=len(strings): names.append(""); continue
    end=strings.find(b"\0",strx); names.append(strings[strx:end if end>=0 else len(strings)].decode(errors="replace"))
ind=[struct.unpack_from("<I",d,indoff+i*4)[0] for i in range(nind)]
want={"_"+x for x in a.symbols}; pointers={}
execsecs=[]
for group in segments:
    for sec in group:
        stype=sec["flags"]&0xff
        if sec["exec"]: execsecs.append(sec)
        if stype not in (S_NON_LAZY_SYMBOL_POINTERS,S_LAZY_SYMBOL_POINTERS): continue
        for i in range(sec["size"]//8):
            idx=sec["r1"]+i
            if idx>=len(ind): continue
            si=ind[idx]&0x3fffffff
            if si<len(names) and names[si] in want: pointers[sec["addr"]+i*8]=names[si]
print("IMPORTED_POINTERS")
for va,n in sorted(pointers.items()): print(f"{n} 0x{va:x}")
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
for sec in execsecs:
    start,end=sec["off"],sec["off"]+sec["size"]
    if end>len(d): continue
    buf=d[start:end]; ins=list(md.disasm(buf,sec["addr"]))
    for i,x in enumerate(ins):
        w=struct.unpack_from("<I",x.bytes)[0]
        if w&0x9f000000 != 0x90000000: continue
        imm=((w>>29)&3)|(((w>>5)&0x7ffff)<<2)
        page=(x.address&~0xfff)+(sx(imm,21)<<12); rd=w&31
        for j in range(i+1,min(i+5,len(ins))):
            y=ins[j]; q=struct.unpack_from("<I",y.bytes)[0]
            if q&0xffc00000 != 0xf9400000: continue
            rn=(q>>5)&31; rt=q&31; target=page+(((q>>10)&0xfff)*8)
            if rn!=rd or target not in pointers: continue
            call=None
            for z in ins[j+1:min(j+9,len(ins))]:
                if z.mnemonic in ("blr","blraa","blrab","blraaz","blrabz"):
                    call=z; break
            print(f"REF {pointers[target]} ptr=0x{target:x} adrp=0x{x.address:x} ldr=0x{y.address:x} loaded=x{rt} call={('0x%x %s %s' % (call.address,call.mnemonic,call.op_str)) if call else 'not-in-next-8-insns'}")
            if call:
                lo=max(0,j-2); hi=min(len(ins),ins.index(call)+2)
                for z in ins[lo:hi]: print(f"  {z.address:016x}: {z.mnemonic:<8} {z.op_str}")
