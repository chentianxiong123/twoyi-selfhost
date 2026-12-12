#!/usr/bin/env python3
"""Bounded static comparison: 13 startup functions and libc entry points."""
from pathlib import Path
import subprocess,re,json,hashlib
ROOT=Path(__file__).resolve().parents[1]
WORK=ROOT.parent;OUT=ROOT/'evidence'
paths={'8.1 libc':WORK/'extract/075/rootfs/system/lib64/libc.so','13 libc':WORK/'extract/ios/erofs_out/apex/com.android.runtime/lib64/bionic/libc.so','8.1 linker':WORK/'extract/075/rootfs/system/bin/linker64','13 linker':WORK/'extract/ios/erofs_out/apex/com.android.runtime/bin/linker64'}
def dis(path,a,size):return subprocess.check_output(['aarch64-linux-gnu-objdump','-d',f'--start-address={a:#x}',f'--stop-address={a+size:#x}',str(path)],text=True)
rows=[];parts=[]
for sample,path in paths.items():
 s=subprocess.check_output(['readelf','-sW',str(path)],text=True)
 want={'malloc','calloc','pthread_create','fork','___libc_init','__dl_calloc','__dl___linker_init'};seen=set()
 for m in re.finditer(r'^\s*\d+: ([0-9a-f]+)\s+(\d+) FUNC\s+\S+\s+\S+\s+\S+\s+(\S+)\s*$',s,re.M):
  name=m[3].split('@')[0];a=int(m[1],16);size=int(m[2])
  if name not in want or (a,name) in seen:continue
  seen.add((a,name));rows.append(dict(sample=sample,name=name,elf_va=hex(a),size=size))
  parts.append(sample+'\n'+dis(path,a,min(size,128)))
(OUT/'loader075-vs-linker13-entry-survey.json').write_text(json.dumps(rows,indent=2)+'\n')
(OUT/'loader075-vs-linker13-entry-survey.dis').write_text('\n'.join(parts))
auxcalls=[]
for filename,a,size in [('linker13-init.dis',0xb3010,892),('linker13-post-relocation.dis',0xb338c,4760)]:
 d=dis(paths['13 linker'],a,size);(OUT/filename).write_text(d)
 ls=d.splitlines()
 for i,l in enumerate(ls):
  if not re.search(r'\bbl\s+fc190',l):continue
  m=re.search(r'mov\s+w0, #(0x[0-9a-f]+)',ls[i-1]);assert m,ls[i-1]
  auxcalls.append(dict(file=filename,tag=int(m[1],16),instructions=ls[i-1:i+1]))
assert len(auxcalls)==10,len(auxcalls)
report=dict(scope='Only direct getauxval calls in the two named Android 13 startup functions; no whole-callgraph absence claim',direct_auxv_calls=auxcalls,tag8_in_these_direct_calls=any(x['tag']==8 for x in auxcalls),target_execution=False,sample_hashes={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in paths.values()})
(OUT/'linker13-entry-preview-checks.json').write_text(json.dumps(report,indent=2)+'\n')
print('13 startup preview: 10 direct getauxval calls; no tag 8 among these; target not executed')
