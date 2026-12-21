"""One fresh working directory per probe. No paths from host discovery."""
import os, sys, subprocess, tempfile
from pathlib import Path
exe, mode = sys.argv[1:]
stock=Path('qa/fixtures/stock').read_text()
rows=[]
def put(p,s):
    p.parent.mkdir(parents=True,exist_ok=True)
    p.write_text(str(s))
def run(key,desc,args,want,zones=(),cfg=None,gpus=(),temps=()):
    with tempfile.TemporaryDirectory() as d:
        root=Path(d)/'fixture'
        state=Path(d)/'state'
        state.mkdir()
        file=state/'limit.conf'
        if cfg is not None: put(file,cfg)
        names=['long_term','short_term','peak_power']
        peak=2
        paths=[]
        for i,z in enumerate(zones):
            folder=root/'class/powercap'/('intel-rapl-mmio:0' if 'M' in z else 'intel-rapl:'+str(i))
            put(folder/'name','package-'+str(i if 'P' in z else 0))
            ns=names[:]
            if 'R' in z: ns=ns[::-1]
            if 'D' in z: ns+=['long_term']
            if 'U' in z: ns[1]='unknown'
            peak=ns.index('peak_power')
            if 'M' not in z:
                put(folder/'energy_uj',1)
                put(folder/'max_energy_range_uj',100000000)
            for j,n in enumerate(ns):
                base=folder/f'constraint_{j}_power_limit_uw'
                if 'N' not in z: put(folder/f'constraint_{j}_name',n)
                if 'X' in z and j==1: continue
                val=150 if j==peak else 40 if 'L' in z else 100 if n=='long_term' else 115
                if 'C' in z and j!=peak: val=25
                put(base,val*1000000)
                if 'K' in z or ('S' in z and j==1): base.chmod(0o444)
                paths.append(base)
        for i,(vendor,status) in enumerate(gpus):
            g=root/'bus/pci/devices'/str(i)
            put(g/'vendor',vendor);put(g/'class','0x030000')
            if status: put(g/'power/runtime_status',status)
            put(g/'hwmon/hwmon0/power1_input',12500000)
        for i,t in enumerate(temps):
            h=root/f'class/hwmon/hwmon{i}'
            put(h/'name','nvme');put(h/'temp1_input',t)
        if key=='F12': state.chmod(0o555)
        try:
            proc=subprocess.run([exe,*args.split()],cwd=d,env=dict(os.environ,PEAK=f'constraint_{peak}_'),
                                text=True,capture_output=True,timeout=30)
        finally: state.chmod(0o755)
        out=proc.stdout.strip()
        vals=[p.read_text() if p.exists() else '-' for p in paths]
        saved=file.read_text() if file.exists() else ''
        print(key,args,'exit',proc.returncode,out,vals,repr(saved),proc.stderr.strip() or "no-stderr",flush=True)
        actual=out
        if paths and not args.startswith('scan'):
            ok,a,w,h,cur,drift=out.split()
            actual=f'rc {ok}, target {a}, writes {w}, peak attempts {h}, cache {cur}, drift {drift}, files '+','.join(vals)
            if key in ['F12','F13','W04']: actual+=', saved '+str(bool(saved))
        if key=='F11': actual+=' prior intact='+str(saved==stock.replace('25000000','35000000'))
        if key in ('F10','F14'): actual+=' stock intact='+str(set(saved.splitlines())==set(stock.splitlines()))
        if 'runtime error:' in proc.stderr: actual+=' UB'
        passed=proc.returncode==0 and actual==want
        rows.append((key,desc,args,want,actual,'PASS' if passed else 'FAIL'))
for i,(p,c,r,t,w) in enumerate([
 (0,25000000,100000000,1,25),(10000000,22500000,100000000,.5,25),
 (100000000,100000000,100000000,1,0),(0,1000000,100000000,2,.5),
 (99000000,1000000,100000000,1,2),(1,2,3,0,-1),(1,2,3,-1,-1),
 (1,2,3,'nan',-1),(1,2,3,'inf',-1),(0,2000000,1000000,1,-1),
 (2000000,0,1000000,1,-1),(1,0,0,1,-1),(0,1,2,.000001,1),
 (0,1000000,2000000,10000,.0001)],1):
    run(f'E{i:02}','Interval power in W, invalid = -1',f'energy {p} {c} {r} {t} {10000 if i==1 else 1}',str(w))
for i,(z,w) in enumerate([((), '0 0'),(['A'],'1 1'),(['M'],'1 1'),(['A','M'],'2 1'),
 (['A','P'],'2 1'),(['U'],'1 0'),(['D'],'1 0'),(['N'],'1 0'),(['K'],'1 0'),(['S'],'1 0'),(['X'],'1 0')],1):
    run(f'D{i:02}','Package count and unambiguous writable pair '+str(z),'scan',w,z)
def result(rc,a,w,v,cache=0,drift=0):
    return f'rc {rc}, target {a}, writes {w}, peak attempts 0, cache {cache:.6f}, drift {drift}, files '+','.join(str(round(x*1e6)) if x!='-' else '-' for x in v)
orig=[100,115,150]
cap=[25,25,150]
for i,(z,v,f,w,a,vals) in enumerate([
 (['A','M'],25,0,4,1,cap*2),(['A','MK'],25,0,2,0,cap+orig),
 (['K','M'],25,0,2,0,orig+cap),(['S'],25,0,2,0,[25,115,150]),
 (['X'],25,0,2,0,[25,150]),(['A'],25,1,2,0,orig),
 (['A'],25,2,2,0,['-','-',150]),(['A'],25,3,2,0,[70,70,150]),
 (['R'],25,0,2,1,cap[::-1]),(['RN'],25,0,0,0,orig[::-1]),
 (['A','ML'],65,0,4,1,[40,40,150]*2)],1):
    run(f'R{i:02}','Common verified limit, peak untouched '+str(z),f'apply {v} {f} 1',result(a,40000000 if i==11 else v*1000000,w,vals),z)
for i,v in enumerate([15,115,14.999999,115.000001,25.125,25.0000009,0,-1,'nan','inf','-inf','1e300'],1):
    valid=i<=6
    u=min(115000000,max(15000000,int(v*1e6))) if valid else 0
    run(f'B{i:02}','Clamp positive, truncate sub-microW, reject invalid',f'apply {v} 0 1',
        result(int(valid),u,2 if valid else 0,[u/1e6,u/1e6,150] if valid else orig),['A'])
run('R12','1000 alternating writes per constraint','apply 25 0 1000',result(1000,26000000,4000,[26,26,150]*2),['A','M'])
for i,s in enumerate([None,'','broken','limit_uw=9x','limit_uw=-1','limit_uw=99999999999999999999999','limit_uw=1\nlimit_uw=2','foo=4\nlimit_uw=25000000'],1):
    run(f'F{i:02}','Parse '+repr(s),'load','0 0 0 0 0' if i!=8 else '1 25000000 0 0 0',cfg=s)
run('F09','1000 complete round trips','save','1000 25000000 150000000 100000000 115000000')
run('F10','Restart with saved originals','boot',result(1,0,2,cap,25)+' stock intact=True',['A'],stock)
run('F11','fsync ENOSPC preserves prior bytes','full','0 0 0 0 0 prior intact=True',cfg=stock.replace('25000000','35000000'))
run('F12','Surface read-only persistence failure','allow',result(-1,0,2,cap,25)+', saved False',['A'])
run('F13','No implicit boot change without saved cap','boot',result(0,0,0,orig)+', saved False',['A'])
run('W01','Drift then second tick and 15s rearm','watch',result(1,0,4,cap,25,1),['A'])
run('W02','Idle timer leaves hardware alone','idle',result(1,0,0,orig),['A'])
run('W03','Failed 65 W request must retain prior 25 W','retry',result(-1,0,6,cap,25),['A'])
run('W04','Resume without active target','resume',result(0,0,0,orig)+', saved False',['A'])
run('A01','Authorization denial','deny',result(-1,0,0,orig),['A'])
run('A02','Authorized set','allow',result(1,0,2,cap,25),['A'])
for i,(g,w) in enumerate([([], '0 unknown -1'),([('8086','active')],'0 unknown -1'),
 ([('10de','active')],'1 active 12.5'),([('1002','active')],'1 active 12.5'),
 ([('10de',None)],'1 unknown -1'),([('10de','suspending')],'1 unknown -1'),
 ([('10de','suspended')],'1 unknown -1'),([('8086','active'),('10de','active')],'1 active 12.5'),
 ([('1002','active'),('10de','active')],'2 active 12.5')],1):
    run(f'G{i:02}','GPU count, substantiated state and W '+str(g),'gpu',w,gpus=g)
run('T01','1000 NVMe maximum polls in C','poll','1000 62',temps=[42000,62000])
run('T02','Missing sensor stays absent','poll','0 -1')
run('F14','Restart from capped pair with saved originals','boot',result(1,0,2,cap,25)+' stock intact=True',['C'],stock)
run('W05','Recover after zone disappears and returns','recover',result(1,0,2,cap,25),['A'])
for i,v in enumerate(['nan','inf','-inf','0','-1','1001','missing','offline','25'],3):
    run(f'A{i:02}','SetLimitWatts validation and non-root auth setup',f'method {v}',result(1,0,2,cap,25) if v=='25' else result(-1,0,0,orig),['A'])
run('R13','Authorized partial dual apply must report failure','allow',result(-1,0,2,cap+orig,25),['A','MK'])
with open(f'qa/logs/{mode}.md','w') as f:
    print('|ID|Requirement and fixture|Probe input|Expected|Actual|Status|\n|---|---|---|---|---|---|',file=f)
    for r in rows: print('|'+ '|'.join(r)+'|',file=f)
print('cases',len(rows),'failed',sum(r[-1]=='FAIL' for r in rows))
sys.exit(any(r[-1]=='FAIL' for r in rows))
