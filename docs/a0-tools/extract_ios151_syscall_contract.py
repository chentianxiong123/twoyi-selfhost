#!/usr/bin/env python3
"""Reproduce bounded iOS syscall/TLS instruction evidence; never execute guest."""
from pathlib import Path
import hashlib
import json
import mmap
import struct
import subprocess

WORK = Path.home()/'twoyi-work'
OUT = WORK/'a0/evidence'
SAMPLE = WORK/'a0/ios151/Twoyi'

def main():
    survey = json.loads((OUT/'ios151-runtime-survey.json').read_text())
    sections = survey['sections']
    def fileoff(va):
        for s in sections:
            if s['va'] <= va < s['va']+s['size']:
                return s['offset']+va-s['va']
        raise ValueError(hex(va))
    with SAMPLE.open('rb') as f, mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as mm:
        assert hashlib.sha256(mm).hexdigest() == 'fd35abf5d3f6046124a5d65fa7e90c66d58f07d46dbf53e8b3428e2875a597f0'
        def word(va):
            return struct.unpack_from('<I',mm,fileoff(va))[0]
        expected = {
            0x10083d238:0x120b3c6b, # mask instruction with ffe0001f
            0x10083d24c:0x5280002c, # low half of d4000001 SVC opcode
            0x10083d250:0x72ba800c,
            0x10083d254:0x6b0c017f, # compare masked instruction
            0x10083d25c:0xf9008419, # PC += 4
            0x10083d26c:0x52800020, # return event 1
            0x10065c0d4:0x910242a0, # state = task + 144
            0x10065c0d8:0x940783e4, # call step wrapper
            0x10065c170:0x7100041f, # event == 1
            0x10065c178:0xf9406aba, # read task +208 = state.x8
            0x10065c404:0x97ffe426, # call syscall dispatcher
            0x100655558:0xf9411bfc, # syscall nr from saved state.x8
            0x10065555c:0xd1001789, # nr - 5
            0x100655564:0xf106d13f, # compare with 436
            0x100655580:0x7869794c, # table unsigned halfword
            0x100655584:0x8b0c096b, # base + 4*entry
            0x100655588:0xd61f0160, # branch case
            0x1006574a0:0xf9400a68, # getpid from guest process object
            0x1006574a4:0xb9803108,
            0x100656898:0xf9401268, # gettid from guest thread object
            0x10065689c:0xb9804908,
            0x10083d5b8:0x529a0809, # MSR TPIDR_EL0 encoding d51bd040
            0x10083d5bc:0x72baa369,
            0x10083d5cc:0xf9019008, # guest TLS stored at state +800
            0x10083d67c:0x529a0808, # MRS TPIDR_EL0 encoding d53bd040
            0x10083d680:0x72baa768,
            0x10083d688:0x540004a0,
            0x10083d71c:0xf9419008, # guest TLS read from state +800
        }
        for a,w in expected.items():
            assert word(a)==w,(hex(a),hex(word(a)),hex(w))
        # Exact ranges below are bounded excerpts, not claims of complete functions.
        ranges=[(0x10083d1d8,0x10083d750,'ios151-svc-decoder-selected'),
                (0x10065c0c8,0x10065c1d0,'ios151-svc-runloop-selected'),
                (0x10065549c,0x1006555c0,'ios151-syscall-dispatch-entry'),
                (0x100657504,0x10065751c,'ios151-syscall-default'),
                (0x10065c3e4,0x10065c41c,'ios151-runloop-dispatch-call')]
        dumpfiles=[]
        def dump(a,end,name):
            q=OUT/(name+'.bin');off=fileoff(a);q.write_bytes(mm[off:off+end-a])
            d=subprocess.check_output(['aarch64-linux-gnu-objdump','-D','-b','binary','-m','aarch64','--adjust-vma='+hex(a),str(q)],text=True)
            q.with_suffix('.dis').write_text(d);dumpfiles.append(q.with_suffix('.dis').name)
            return d
        for a,end,name in ranges:
            dump(a,end,name)
        tableaddr=0x1182fe328;casebase=0x10065558c
        table=struct.unpack_from('<437H',mm,fileoff(tableaddr))
        rows=[dict(syscall=i+5,case=hex(casebase+4*v),halfword=v) for i,v in enumerate(table)]
        assert all(0x10065549c<=casebase+4*v<0x10065accc for v in table)
        (OUT/'ios151-syscall-dispatch-table.json').write_text(json.dumps(rows,indent=2)+'\n')
        names={56:'openat',57:'close',63:'read',64:'write',93:'exit',94:'exit_group',98:'futex',129:'kill',134:'rt_sigaction',172:'getpid',178:'gettid',220:'clone',221:'execve',222:'mmap'}
        selected=[];parts=[]
        for nr,name in names.items():
            a=int(rows[nr-5]['case'],16)
            selected.append(dict(number=nr,name=name,case=hex(a)))
            d=dump(a,min(a+160,0x10065accc),'ios151-case-'+str(nr))
            parts.append('SYSCALL %d %s CASE %#x\n%s' % (nr,name,a,d))
        (OUT/'ios151-syscall-dispatch-selected.dis').write_text('\n'.join(parts))
        nrheader=Path('/usr/include/asm-generic/unistd.h').read_text()
        for nr,name in names.items():
            if name=='mmap':
                continue
            assert ('#define __NR_'+name+' '+str(nr)) in nrheader,(nr,name)
        checks=dict(sample_sha256=survey['sha256'],instruction_checks=len(expected),table_va=hex(tableaddr),case_base=hex(casebase),entries=437,number_range=[5,441],selected=selected,dumps=dumpfiles,target_execution=False,scope='Static SVC event and syscall table chain. Entries are cases, not a count of implemented syscalls. Shared file-operation helper and full device semantics not recovered.')
        (OUT/'ios151-syscall-contract-checks.json').write_text(json.dumps(checks,indent=2)+'\n')
        print('PASS: %d exact instructions; 437 case entries; Linux numbers; target not executed' % len(expected))

if __name__=='__main__':
    main()
