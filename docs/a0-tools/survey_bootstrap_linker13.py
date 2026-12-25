#!/usr/bin/env python3
"""Save the actual init interpreter's syscall/TLS startup instructions."""
from pathlib import Path
import hashlib
import json
import re
import subprocess

WORK=Path.home()/'twoyi-work'
OUT=WORK/'a0/evidence'
sample=WORK/'extract/ios/erofs_out/system/bin/bootstrap/linker64'
symbols=subprocess.check_output(['readelf','-sW',str(sample)],text=True)
(OUT/'bootstrap-linker13-symbols.txt').write_text(symbols)
want={'__dl___openat','__dl___set_tls','__dl___libc_init_main_thread_early','__dl___libc_init_main_thread_late','__dl___libc_init_main_thread_final','__dl___linker_init'}
parts=[]
rows=[]
for m in re.finditer(r'^\s*\d+: ([0-9a-f]+)\s+(\d+) FUNC\s+\S+\s+\S+\s+\S+\s+(\S+)\s*$',symbols,re.M):
    name=m[3]
    if name not in want:
        continue
    a=int(m[1],16)
    size=int(m[2])
    d=subprocess.check_output(['aarch64-linux-gnu-objdump','-d',f'--start-address={a:#x}',f'--stop-address={a+size:#x}',str(sample)],text=True)
    if name=='__dl___openat':
        assert 'svc' in d and '#0x38' in d
    if name=='__dl___set_tls':
        assert 'tpidr_el0, x0' in d
    parts.append(d)
    rows.append(dict(name=name,va=hex(a),size=size))
assert len(rows)==len(want)
(OUT/'bootstrap-linker13-startup-selected.dis').write_text('\n'.join(parts))
report=dict(sample=str(sample),sha256=hashlib.sha256(sample.read_bytes()).hexdigest(),symbols=rows,target_execution=False)
(OUT/'bootstrap-linker13-startup-checks.json').write_text(json.dumps(report,indent=2)+'\n')
print('PASS: bootstrap linker six startup functions saved; openat and TLS assertions; target not executed')
