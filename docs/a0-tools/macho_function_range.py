#!/usr/bin/env python3
"""Decode LC_FUNCTION_STARTS and report exact containing function ranges."""
import argparse, struct
from pathlib import Path

LC_FUNCTION_STARTS=0x26
LC_SEGMENT_64=0x19

def uleb(buf, pos):
    value=shift=0
    while pos<len(buf):
        b=buf[pos]; pos+=1; value|=(b&0x7f)<<shift
        if not b&0x80: return value,pos
        shift+=7
        if shift>63: raise ValueError("oversized ULEB128")
    raise ValueError("truncated ULEB128")

ap=argparse.ArgumentParser()
ap.add_argument("binary",type=Path)
ap.add_argument("addresses",nargs="+",type=lambda x:int(x,0))
a=ap.parse_args(); d=a.binary.read_bytes()
if d[:4]!=b"\xcf\xfa\xed\xfe": raise SystemExit("expected thin little-endian 64-bit Mach-O")
_,cpu,_,_,ncmds,_,_,_=struct.unpack_from("<IiiIIIII",d,0)
if cpu!=0x0100000c: raise SystemExit("expected arm64")
off=32; dataoff=datasize=None; textvm=None; segments=[]
for _ in range(ncmds):
    cmd,sz=struct.unpack_from("<II",d,off)
    if cmd==LC_FUNCTION_STARTS: dataoff,datasize=struct.unpack_from("<II",d,off+8)
    if cmd==LC_SEGMENT_64:
        name=d[off+8:off+24].split(b"\0",1)[0].decode(errors="replace")
        vm,vs,fo,fs=struct.unpack_from("<QQQQ",d,off+24)
        if name=="__TEXT": textvm=vm
        segments.append((name,vm,vs,fo,fs))
    off+=sz
if dataoff is None or textvm is None: raise SystemExit("missing LC_FUNCTION_STARTS or __TEXT")
buf=d[dataoff:dataoff+datasize]; starts=[]; pos=0; current=textvm
while pos<len(buf):
    delta,pos=uleb(buf,pos)
    if delta==0: break
    current+=delta; starts.append(current)
print(f"function_starts={len(starts)} table_fileoff=0x{dataoff:x} bytes={datasize} image_base=0x{textvm:x}")
for target in a.addresses:
    lo=0; hi=len(starts)
    while lo<hi:
        mid=(lo+hi)//2
        if starts[mid]<=target: lo=mid+1
        else: hi=mid
    idx=lo-1
    if idx<0: print(f"0x{target:x}: before first function"); continue
    start=starts[idx]; end=starts[idx+1] if idx+1<len(starts) else None
    seg=next((s for s in segments if s[1]<=start<s[1]+s[2]),None)
    if seg:
        name,vm,vs,fo,fs=seg
        fileoff=fo+(start-vm) if start-vm<fs else None
    else: fileoff=None
    print(f"0x{target:x}: function=0x{start:x} end={('0x%x'%end) if end else 'unknown'} size={end-start if end else 'unknown'} fileoff={('0x%x'%fileoff) if fileoff is not None else 'non-file-backed'} segment={seg[0] if seg else 'unknown'}")
