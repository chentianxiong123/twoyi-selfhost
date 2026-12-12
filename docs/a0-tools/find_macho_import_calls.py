#!/usr/bin/env python3
"""Map arm64 Mach-O direct BL calls to imported symbols through branch islands."""
import argparse, bisect, struct
from pathlib import Path

LC_SEGMENT_64, LC_SYMTAB, LC_DYSYMTAB = 0x19, 0x2, 0xB
S_SYMBOL_STUBS = 0x8

def sx(x, bits):
    sign=1 << (bits-1); return (x ^ sign)-sign

ap=argparse.ArgumentParser()
ap.add_argument("binary", type=Path)
ap.add_argument("symbols", nargs="+", help="imported names without leading underscore")
ap.add_argument("--max-hops", type=int, default=12, help="maximum unconditional B hops to follow")
a=ap.parse_args(); d=a.binary.read_bytes()
if d[:4] != b"\xcf\xfa\xed\xfe": raise SystemExit("expected thin little-endian 64-bit Mach-O")
_,cpu,_,_,ncmds,_,_,_=struct.unpack_from("<IiiIIIII",d,0)
if cpu != 0x0100000c: raise SystemExit("expected arm64")
segments=[]; symtab=None; dysym=None; off=32
for _ in range(ncmds):
    cmd,sz=struct.unpack_from("<II",d,off)
    if cmd==LC_SEGMENT_64:
        name=d[off+8:off+24].split(b"\0",1)[0].decode(errors="replace")
        vm,vs,fo,fs=struct.unpack_from("<QQQQ",d,off+24)
        prot=struct.unpack_from("<I",d,off+60)[0]; ns=struct.unpack_from("<I",d,off+64)[0]
        p=off+72; secs=[]
        for __ in range(ns):
            sn=d[p:p+16].split(b"\0",1)[0].decode(errors="replace")
            sseg=d[p+16:p+32].split(b"\0",1)[0].decode(errors="replace")
            addr,size,foff=struct.unpack_from("<QQI",d,p+32); flags=struct.unpack_from("<I",d,p+64)[0]
            r1,r2=struct.unpack_from("<II",d,p+68)
            secs.append(dict(name=sseg+","+sn,addr=addr,size=size,off=foff,flags=flags,r1=r1,r2=r2,exec=bool(prot&4)))
            p+=80
        segments.append(dict(name=name,vm=vm,vs=vs,fo=fo,fs=fs,secs=secs))
    elif cmd==LC_SYMTAB: symtab=struct.unpack_from("<IIII",d,off+8)
    elif cmd==LC_DYSYMTAB: dysym=struct.unpack_from("<18I",d,off+8)
    off+=sz
if not symtab or not dysym: raise SystemExit("missing symbol table or dynamic symbol table")
symoff,nsyms,stroff,strsize=symtab
indoff,nind=dysym[12],dysym[13]
strings=d[stroff:stroff+strsize]
names=[]
for i in range(nsyms):
    strx,typ,sect,desc,val=struct.unpack_from("<IBBHQ",d,symoff+i*16)
    if strx>=len(strings): names.append(""); continue
    end=strings.find(b"\0",strx); names.append(strings[strx:end if end>=0 else len(strings)].decode(errors="replace"))
ind=[struct.unpack_from("<I",d,indoff+i*4)[0] for i in range(nind)]
want={"_"+x for x in a.symbols}; stubs={}
for seg in segments:
    for sec in seg["secs"]:
        if sec["flags"]&0xff != S_SYMBOL_STUBS or not sec["r2"]: continue
        count=sec["size"]//sec["r2"]
        for i in range(count):
            ix=sec["r1"]+i
            if ix>=len(ind): continue
            si=ind[ix]&0x3fffffff
            if si<len(names) and names[si] in want: stubs[names[si]]=sec["addr"]+i*sec["r2"]
print("STUBS")
for n,v in sorted(stubs.items()): print(f"{n} 0x{v:x}")
targets={v:n for n,v in stubs.items()}
execsecs=sorted((sec for seg in segments for sec in seg["secs"] if sec["exec"] and sec["off"]+sec["size"]<=len(d)), key=lambda s:s["addr"])
starts=[sec["addr"] for sec in execsecs]
def read_insn(va):
    ix=bisect.bisect_right(starts, va)-1
    if ix < 0: return None
    sec=execsecs[ix]
    delta=va-sec["addr"]
    if delta < 0 or delta+4 > sec["size"]: return None
    return struct.unpack_from("<I", d, sec["off"]+delta)[0]
def resolve(va):
    path=[]
    seen=set()
    for _ in range(a.max_hops+1):
        if va in targets: return targets[va], path+[va]
        if va in seen: return None, path+[va]
        seen.add(va)
        ins=read_insn(va)
        if ins is None or ins&0xfc000000 != 0x14000000: return None, path+[va]
        path.append(va)
        va += sx(ins&0x03ffffff,26)<<2
    return None, path
refs=[]
for seg in segments:
    for sec in seg["secs"]:
        if not sec["exec"] or sec["off"]+sec["size"]>len(d): continue
        for p in range((sec["off"]+3)&~3, sec["off"]+sec["size"]-3,4):
            ins=struct.unpack_from("<I",d,p)[0]
            if ins&0xfc000000 != 0x94000000: continue
            pc=sec["addr"]+p-sec["off"]; dest=pc+(sx(ins&0x03ffffff,26)<<2)
            name,path=resolve(dest)
            if name in want: refs.append((name,pc,dest,path))
for n,pc,first,path in sorted(refs,key=lambda x:(x[0],x[1])):
    chain=" -> ".join(f"0x{x:x}" for x in path)
    print(f"CALL {n} 0x{pc:x} first=0x{first:x} chain={chain}")
