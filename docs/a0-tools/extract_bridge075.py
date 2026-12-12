#!/usr/bin/env python3
"""Extract bridge consumers from original disassembly; no target execution."""
from pathlib import Path
import json,re,subprocess
ROOT=Path(__file__).resolve().parents[1]
WORK=ROOT.parent
OUT=ROOT/'evidence'
loader=ROOT/'apk-res/resources/lib/arm64-v8a/libloader.so'
linker=WORK/'extract/075/rootfs/system/bin/linker64'
libc=WORK/'extract/075/rootfs/system/lib64/libc.so'
def run(*args): return subprocess.check_output(args,text=True)
def dis(path,lo,hi):
 return run('aarch64-linux-gnu-objdump','-d',f'--start-address={lo:#x}',f'--stop-address={hi:#x}',str(path))
symbol_text=run('readelf','-sW',str(linker))
(OUT/'linker075-symbols.txt').write_text(symbol_text)
symbols={int(m[1],16):m[2] for m in re.finditer(r'^\s*\d+: ([0-9a-f]+)\s+8 OBJECT.*?\s(\S+)\s*$',symbol_text,re.M)}
d=dis(linker,0xbb2d4,0xbb4cc)
c=dis(libc,0x82aa0,0x82c98)
(OUT/'linker075-libc-bridge.dis').write_text(d)
(OUT/'libc075-bridge.dis').write_text(c)
pat=r'([0-9a-f]+):[^\n]+ldr\s+x(?:9|8), \[x8, #(\d+)\]\n[^\n]+adrp[^\n]+1b9000[^\n]*\n[^\n]+str\s+x(?:9|8), \[x(?:10|9), #(\d+)\]'
rows=[]
for m in re.finditer(pat,d):
 pc,off,dest=int(m[1],16),int(m[2]),0x1b9000+int(m[3])
 rows.append(dict(read_elf_va=hex(pc),table_offset=hex(off),loader_slot_elf_va=hex(0x2fa40+off),linker_destination=hex(dest),consumer_symbol=symbols[dest]))
assert len(rows)==38,len(rows)
assert [int(x['table_offset'],16) for x in rows]==[int(x) for x in re.findall(r'ldr\s+x(?:9|8), \[x8, #(\d+)\]',c)]
(OUT/'loader075-bridge-consumers.json').write_text(json.dumps(rows,indent=2)+'\n')
survey=(OUT/'loader075-survey.c').read_text()
assign={}
for m in re.finditer(r'\bDAT_([0-9a-f]+)\s*=(?!=)\s*([^;]+);',survey):
 a=int(m[1],16)-0x100000
 if 0x2fa40<=a<0x2fc58:
  assign.setdefault(a,[])
  expr=' '.join(m[2].split())
  if expr not in assign[a]:assign[a].append(expr)
extra={0x108:'pthread_exit',0x110:'pthread_kill',0x118:'pthread_join',0x120:'pthread_detach',0x1e8:'loader ELF 0x23fcc wrapper',0x1f0:'0'}
table=[]
for off in range(0,0x218,8):
 table.append(dict(offset=hex(off),loader_elf_va=hex(0x2fa40+off),decompiler_assignments=assign.get(0x2fa40+off,[]),assembly_annotation=extra.get(off),consumer=[x['consumer_symbol'] for x in rows if int(x['table_offset'],16)==off]))
(OUT/'loader075-bridge-table.json').write_text(json.dumps(table,indent=2)+'\n')
sections=[('LOADER new stack',loader,0x15a44,0x15f70),('LOADER final transfer',loader,0x10748,0x10808),('LOADER trampoline',loader,0x25840,0x25850),('LOADER table helper',loader,0x25764,0x257ac),('GUEST entry',linker,0x237d0,0x237dc),('GUEST linker calls libc init',linker,0x1c4a8,0x1c4b8)]
(OUT/'loader075-handoff.dis').write_text('\n'.join(title+'\n'+dis(path,lo,hi) for title,path,lo,hi in sections))
old=json.loads((OUT/'loader075-decoded-all.json').read_text())
new=json.loads((OUT/'loader075-decoded-round2.json').read_text())
def byte_map(groups):
 return {int(x['ghidra_address'],16)+i:v for x in groups for i,v in enumerate(bytes.fromhex(x['hex']))}
a,b=byte_map(old),byte_map(new)
assert all(b.get(k)==v for k,v in a.items())
report=dict(decoded_groups=len(new),new_decoded_bytes=len(b)-len(a),round1_decoded_bytes_preserved=True,consumer_count=len(rows),linker_libc_offsets_equal=True,table_span_bytes=0x218,table_span_slots=67,table_complete_semantics_verified=False,execution_performed=False)
(OUT/'loader075-round2-checks.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report))
for x in rows:print(x['table_offset'],x['consumer_symbol'])
