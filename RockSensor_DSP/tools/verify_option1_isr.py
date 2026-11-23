"""Audit the actual linked ISR using a limited C28x integer-path interpreter.

Only instructions on this ISR's paths are supported. This checks data movement,
branch outcomes and FIFO read count, not CPU pipeline/peripheral timing or IRQ
concurrency. Cycle numbers are optimistic floors, not measured durations.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess

DIS = 'C:/ti/ccs2020/ccs/tools/compiler/ti-cgt-c2000_22.6.2.LTS/bin/dis2000.exe'


def load(folder):
    text = subprocess.check_output([DIS,str(folder/'firmware.out')]).decode('utf-8',errors='replace')
    body = text.split('_spiRxFifoIsr:',1)[1]
    body = re.split(r'\n[0-9a-f]{8}\s+_[A-Za-z]',body,1)[0]
    ops = {}
    for line in body.splitlines():
        m = re.match(r'^([0-9a-f]{8})\s+[0-9a-f]{4}\s+([A-Z][A-Z0-9]*)\s*(.*)$',line)
        if m:
            ops[int(m[1],16)] = m[2],m[3].strip()
            if m[2]=='IRET': break
    assert ops and list(ops.values())[-1][0]=='IRET'
    symbols = {}
    for line in (folder/'firmware.map').read_text(encoding='utf-8').splitlines():
        m = re.match(r'^([0-9a-f]{8})\s+.*?\s+(_\w+)\s*$',line)
        if m: symbols[m[2]]=int(m[1],16)
    for name in ('_Offset','_FlagDatRdy','_g_first_frame_pending','_ADS1278_WrPage','_SpiaRegs','_PieCtrlRegs'):
        assert name in symbols,name
    return ops,symbols,body


def execute(ops,sym,offset=0,full=0,first=0,seed=7):
    mem={sym['_Offset']:offset,sym['_FlagDatRdy']:full,sym['_g_first_frame_pending']:first}
    stack={}
    regs={'ACC':0,'XAR4':0,'AR6':0,'DP':0}
    cmp=0
    reads=[];writes=[];events=[];cycles=0;last_write=None
    fifo=[(seed+541*i)&65535 for i in range(12)]
    keys=sorted(ops);following=dict(zip(keys,keys[1:]));pc=keys[0]

    def address(s):
        if s.startswith('@'):return (regs['DP']<<6)+int(s[1:],16)
        m=re.fullmatch(r'\*\+XAR4\[(\d+)\]',s)
        if m:return regs['XAR4']+int(m[1])
        raise AssertionError(('address',s))

    def get(s):
        if s.startswith('#'):return int(s[1:],0)
        if s=='AL':return regs['ACC']&65535
        if s in regs:return regs[s]
        m=re.fullmatch(r'\*-SP\[(\d+)\]',s)
        if m:return stack[int(m[1])]
        addr=address(s)
        if addr==sym['_SpiaRegs']+7:
            assert len(reads)<12,'FIFO overread'
            value=fifo[len(reads)];reads.append(value);return value
        return mem.get(addr,0)

    def put(s,value,long=False):
        if s=='AL':regs['ACC']=(regs['ACC']&0xffff0000)|(value&65535);return
        if s in regs:regs[s]=value&0xffffffff;return
        m=re.fullmatch(r'\*-SP\[(\d+)\]',s)
        if m:stack[int(m[1])]=value;return
        addr=address(s)
        mem[addr]=value&(0xffffffff if long else 65535)
        if s.startswith('*+XAR4'):
            assert sym['_ADS1278_WrPage']<=addr<sym['_ADS1278_WrPage']+6000
            writes.append((addr-sym['_ADS1278_WrPage'],mem[addr]))
            events.append('buffer_write')
        if addr==sym['_Offset']:events.append('offset_publish')

    for _ in range(2000):
        op,arg=ops[pc];parts=[p.strip() for p in arg.split(',')];cost=1;next_pc=following.get(pc)
        if op in ('ASP','PUSH','POP','NASP','CLRC','SETFLG','MOV32'):
            pass
        elif op=='MOVL' and ('*SP++' in arg or '*--SP' in arg):pass
        elif op in ('ADDB','SUBB') and parts[0]=='SP':pass
        elif op in ('MOV','MOVL','MOVW','MOVB','MOVZ'):
            value=get(parts[1]);put(parts[0],value,long=op=='MOVL')
            # The branch immediately after MOV AL tests the loaded flag.
            if parts[0]=='AL':cmp=value
        elif op in ('ADDL','ADDB'):
            put(parts[0],get(parts[0])+get(parts[1]),long=op=='ADDL')
        elif op=='INC':put(parts[0],get(parts[0])+1)
        elif op in ('CMPB','CMPL'):cmp=get(parts[0])-get(parts[1])
        elif op=='OR':put(parts[0],get(parts[0])|get(parts[1]))
        elif op=='SB':
            condition=parts[1]
            take={'EQ':cmp==0,'NEQ':cmp!=0,'LO':cmp<0,'LOS':cmp<=0,
                  'HI':cmp>0,'HIS':cmp>=0,'UNC':True}[condition]
            cost=7 if take and condition!='UNC' else 4
            if take:next_pc=pc+int(parts[0])
        elif op=='IRET':cost=8
        else:raise AssertionError(('unsupported',hex(pc),op,arg))
        cycles+=cost
        if op=='MOV' and parts[0].startswith('*+XAR4'):last_write=cycles
        if op=='IRET':break
        pc=next_pc
    else:raise AssertionError('nontermination')
    assert len(reads)==12
    assert mem[sym['_SpiaRegs']+11]&0x4040==0x4040
    assert mem[sym['_PieCtrlRegs']+1]&0x20
    return dict(offset=mem[sym['_Offset']],full=mem[sym['_FlagDatRdy']],
                first=mem[sym['_g_first_frame_pending']],writes=writes,events=events,
                FIFO_reads=len(reads),cycle_floor=cycles,last_RAM_write_cycle_floor=last_write)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root',type=Path,required=True)
    args=parser.parse_args();root=args.root;out=root/'build/option1_20260917'
    manifest=json.loads((out/'baseline/production_input_sha256.json').read_text())
    changed=[name for name,digest in manifest.items() if hashlib.sha256((root/name).read_bytes()).hexdigest()!=digest]
    assert changed==['src/app/ads1278_capture.c'],changed
    reports={}
    for target in ('RAM','Flash'):
        before=load(out/'baseline'/target);after=load(root/f'build/board_{target}')
        (out/f'{target}_new_ISR_disassembly.txt').write_text(after[2],encoding='utf-8')
        (out/f'{target}_baseline_ISR_disassembly.txt').write_text(before[2],encoding='utf-8')
        count=0
        cases=[(offset,full,first) for offset in range(0,6001,6) for full,first in ((0,0),(1,0),(0,1))]
        cases += [(0xffffffff,0,0),(6006,0,0)]
        for offset,full,first in cases:
            a=execute(*before[:2],offset,full,first,seed=offset+11)
            b=execute(*after[:2],offset,full,first,seed=offset+11)
            for key in ('offset','full','first','writes','FIFO_reads'):assert a[key]==b[key],(target,offset,key)
            if b['writes']:
                assert b['events']==['buffer_write']*6+['offset_publish']
                assert b['writes']==[(offset+i,(offset+11+541*i)&65535) for i in range(6)]
            count+=1
        # Near the end an invalid partial frame must be drained without writing.
        for offset in range(5995,6000):
            b=execute(*after[:2],offset)
            assert b['writes']==[] and b['offset']==offset
        paths={}
        for name,case in {'normal':(0,0,0),'last':(5994,0,0),'first':(0,0,1),'full':(6000,1,0),'insufficient_space':(5995,0,0)}.items():
            b=execute(*after[:2],*case)
            paths[name]={k:v for k,v in b.items() if k not in ('writes','events')}
            paths[name]['RAM_writes']=len(b['writes'])
        normal_before=execute(*before[:2])
        assert normal_before['cycle_floor']==461 and paths['normal']['cycle_floor']==92
        assert paths['normal']['last_RAM_write_cycle_floor']==56
        assert normal_before['last_RAM_write_cycle_floor']==294
        reports[target]=dict(equivalent_reachable_state_cases=count,invalid_partial_tail_cases=5,
                             normal_before_cycles=normal_before['cycle_floor'],paths=paths,
                             out_sha256=hashlib.sha256((root/f'build/board_{target}/firmware.out').read_bytes()).hexdigest())
    report=dict(scope=__doc__,changed_production_inputs=changed,targets=reports)
    (out/'verification.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report,indent=2))


if __name__=='__main__':main()
