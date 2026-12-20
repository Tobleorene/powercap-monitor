import sys,tempfile,subprocess,os,re,random
from pathlib import Path
from contextlib import contextmanager
exe=Path(sys.argv[1]).resolve()
rows=[]
M='intel-rapl:0'
D='intel-rapl-mmio:0'
P='intel-rapl:1'
def attr(z,i,k='power_limit_uw'): return root/z/f'constraint_{i}_{k}'
def put(p,v):
    p.parent.mkdir(exist_ok=True,parents=True)
    p.write_text(str(v))
def limits(z,a,b):
    for i,x in enumerate((a,b)):put(attr(z,i),int(x*1e6))
def zone(z,a=65,b=65,m=115):
    put(root/z/'name','package-1' if z==P else 'package-0')
    put(root/z/'energy_uj',1000000)
    put(root/z/'max_energy_range_uj',100000000)
    if a is None:return
    limits(z,a,b)
    for i,k in enumerate(('long_term','short_term','peak_power')):put(attr(z,i,'name'),k)
    put(attr(z,2),150000000)
    if m:put(attr(z,0,'max_power_uw'),m*1000000)
def pair(z):
    return '/'.join(str(float(attr(z,i).read_text())/1e6).removesuffix('.0') if attr(z,i).exists() and attr(z,i).read_text().isdigit() else '?' for i in (0,1))
@contextmanager
def fixture(*zones):
    global root,file,proc,tmp
    with tempfile.TemporaryDirectory() as t:
        tmp=Path(t);root=tmp/'fx/class/powercap';root.mkdir(parents=True)
        file=tmp/'state/limit.conf';file.parent.mkdir()
        for z in zones:zone(z)
        proc=subprocess.Popen([exe],cwd=tmp,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
        try:yield
        finally:
            proc.stdin.close()
            assert proc.wait(timeout=5)==0
            print('probe exit=0')
def run(cmd,quiet=False):
    proc.stdin.write(cmd+'\n');proc.stdin.flush()
    line=proc.stdout.readline().strip()
    if not quiet: print(cmd,'=>',line,flush=True)
    assert line
    out=dict(re.findall(r'(\w+)=([^ ]+)',line))
    out['raw']=line
    if 'cap applied to ' in line:out['reported']=line.split('cap applied to ')[1].split()[0]
    return out
def case(id,desc,cmd,want,loc='R636',sev='High'):
    o=run(cmd)
    o.update(msr=pair(M),mmio=pair(D),pkg=pair(P),saved=file.read_text().splitlines()[0].split('=')[-1] if file.exists() else 'none',
             kept=int(file.exists() and 'zone.'+D+'.pl1_uw=' in file.read_text()),
             peakOK=int(o['peak']=='0' and all(p.read_text()=='150000000' for p in root.glob('*/constraint_2_power_limit_uw'))))
    want=dict(want,peakOK=1)
    def show(d):return ' '.join(k+'='+str(d.get(k,'absent')) for k in want)
    ok=show(o)==show(want)
    print(id,desc,show(o),'PASS' if ok else 'FAIL',flush=True)
    rows.append([id,desc,show(want),show(o),'PASS' if ok else 'FAIL',sev if not ok else '—',loc])
    return o
if len(sys.argv)>3:
    import csv,collections
    seed=412118
    rng=random.Random(seed)
    totals=collections.Counter()
    with fixture(M),open(sys.argv[3],'w') as f:
        log=csv.writer(f,lineterminator='\n')
        log.writerow('case kind PL1 PL2 cap expected actual ok writes peak verdict'.split())
        for i in range(10000):
            x,y=rng.randint(5,130),rng.randint(5,130)
            cap=rng.randint(10,110)
            kind=i%5
            if kind==1:x=cap-0.5
            if kind==2:y=cap+1
            if kind==3:x,y=65,rng.randint(15,90)
            limits(M,x,y)
            run('scan',True)
            if kind==3:
                x=rng.randint(5,14)
                limits(M,x,y)
            if kind==4:
                put(attr(M,1),'invalid')
            safe=cap>=15 and kind<3
            expected=[cap if safe and v>cap+1 else v for v in (x,y)]
            count=sum(a!=b for a,b in zip(expected,(x,y)))
            if kind==4:expected[1]='?'
            exp='/'.join(str(v).removesuffix('.0') for v in expected)
            o=run(f'auto {cap}'+(' @5 0' if kind==3 else ''),True)
            got=pair(M)
            good=got==exp and int(o['writes'])==count and int(o['ok'])==safe and o['peak']=='0' and attr(M,2).read_text()=='150000000'
            status='PASS' if good else 'FAIL'
            totals[kind,status]+=1
            log.writerow([i,kind,x,y,cap,exp,got,o['ok'],o['writes'],o['peak'],status])
    print('seed',seed,'results',totals)
    sys.exit(0 if not sum(n for (k,v),n in totals.items() if v=='FAIL') else 1)
# Source continuity
for k,new in enumerate(['0 1','0 2','0 3','1 1','0 0']):
    with fixture():
        run('sample 0 1 1000000 100000000 1')
        case('T'+str(k),'MSR0 → '+['same','MMIO0','MSR1','same at index 1','missing'][k],
             'sample '+new+' 26000000 100000000 2',{'valid':int(k==0),**({'W':25} if k==0 else {})},'E76','Medium')
with fixture():
    for i,(arg,valid) in enumerate([('99000000 100000000 1',0),('1000000 100000000 2',1),('2000000 90000000 3',0),('3000000 90000000 inf',0),('4000000 90000000 nan',0),('4000000 90000000 3',0)]):
        case('T'+str(i+5),'Prime / wrap / range / interval '+arg,'sample 0 1 '+arg,dict(valid=valid,**({'W':2} if i==1 else {})),'E64','Medium')
with fixture(M,D):
    run('boot');run('set 25')
    case('I1','Dual initial','status',dict(VerifiedZones=2,RequiredZones=2,Enforcing=1,PowerValid=0),'D547')
    (root/D).rename(tmp/'off')
    case('I2','Known MMIO gone before scan','status',dict(RequiredZones=2,Enforcing=0,Partial=1),'D78 R908','Critical')
    case('I3','Set while known MMIO absent','set 35',dict(ok=-1,target=25,writes=0,msr='25/25',saved=25000000),'D190','Critical')
    (tmp/'off').rename(root/D)
    limits(D,65,65)
    case('I4','MMIO returns with different pair','status',dict(RequiredZones=2,Enforcing=0,Partial=1),'D547')
    case('I5','Reconcile both after return','set 25',dict(ok=1,msr='25/25',mmio='25/25'),'D190')
    limits(D,25,65)
    case('I6','Fresh PL2 drift','status',dict(Partial=1,Enforcing=0,VerifiedZones=1,Verify='drift-detected'),'R908')
    limits(D,20,24)
    case('I7','External lower PL1','status',dict(Enforcing=1,EffectiveWatts='20.00',RequestedWatts='25.00',Verify='external-limit'),'R908')
    put(attr(D,0),'?')
    case('I8','Unreadable second backend','status',dict(Enforcing=0,Partial=1,Verify='unavailable'),'R908')
    (tmp/'fx').rename(tmp/'offline')
    case('I9','No scan after previous success','status',dict(Enforcing=0,Verify='unavailable'),'D547')
for i,kind in enumerate(['single','telemetry','locked','missing','nameless','duplicate','MMIO only']):
    with fixture(D if i==6 else M):
        if 1<=i<=5:
            zone(D,None if i==1 else 65)
            if i==2:attr(D,1).chmod(0o444)
            if i==3:attr(D,1).unlink()
            if i==4:
                for j in range(3):attr(D,j,'name').unlink()
            if i==5:put(attr(D,3,'name'),'short_term')
        ok=i in (0,1,6)
        case('Z'+str(i),kind,'set 25',dict(ok=1 if ok else -1,writes=2 if ok else 0),'R520')
for i in range(4):
    with fixture(M):
        run('scan')
        if i in (0,2):put(attr(M,0),'?')
        if i in (1,2):put(attr(M,1),'?')
        if i==3:put(attr(M,1,'name'),'other')
        case('S'+str(i),'Refresh invalid '+['PL1','PL2','both','role'][i],'auto 25',dict(ok=0,writes=0,msr=pair(M)),'R148 R636','Critical')
with fixture(M):
    run('scan'); limits(M,12,65)
    case('S4','Lower than minimum, valid','auto 25',dict(ok=1,writes=1,msr='12/25'))
    limits(M,24.5,25.5)
    case('S5','Within tolerance','auto 25',dict(ok=1,writes=0,msr='24.5/25.5'))
    case('S6','Ceiling below minimum','auto 10',dict(ok=0,writes=0))
    case('S7','Explicit increase','apply 45',dict(ok=1,msr='45/45'))
for i,(a,b) in enumerate([(65,20),(20,65),(65,65),(20,20)]):
    for op in ('boot','tick','resume'):
        with fixture(M):
            run('boot');run('set 25');limits(M,a,b)
            case(op+str(i),f'{op} {a}/{b}',op,dict(msr=f'{min(a,25)}/{min(b,25)}',writes=(a>25)+(b>25),target=25),'D96 R636','Critical')
with fixture(M):
    case('A1','No config at startup','boot',dict(writes=0,target=0),'D724')
    case('A2','No cap','status',dict(Enforcing=0,PowerValid=0),'D547')
    case('A3','Second sample valid zero','status',dict(PowerValid=1,PowerWatts=0),'D547')
    run('resume')
    case('A4','Resume clears power sample','status',dict(PowerValid=0),'D676')
    run('set 25');limits(M,20,20)
    case('A5','Compliant tick','tick',dict(drift=0,writes=0),'D141')
    limits(M,65,65);put(attr(M,0),'?')
    case('A6','Missing fresh reading at resume','resume',dict(writes=0),'D676')
for order in (1,2):
    for j,(fault,n) in enumerate([(1,1),(1,2),(1,3),(1,4),(2,1),(3,4),(4,2)]):
        with fixture(M,D):
            run('scan')
            vals=['65' if fault==1 and n==x else '73' if fault==3 and n==x else '25' for x in range(1,5)]
            x='/'.join(vals[:2]);y='?/?' if fault==4 else '/'.join(vals[2:])
            case(f'P{order}{j}',('MSR' if order==1 else 'MMIO')+f' first, fault {fault} write {n}',f'apply 25 {order} @{fault} {n}',dict(ok=0,partial=1,msr=x if order==1 else y,mmio=y if order==1 else x),'R520')
with fixture(M,D):
    run('boot');run('set 25')
    case('P30','Second backend fails after first verifies','set 55 @1 3',dict(ok=-1,error='io.github.powercap.Error.Partial',target=25,last=25000000,saved=25000000),'D210')
    case('P31','Partial response counts completed zones','set 50 @1 3',dict(error='io.github.powercap.Error.Partial',reported=1),'D210','Medium')
    case('P32','Watchdog keeps committed target','tick',dict(target=25,msr='25/25',mmio='25/25',saved=25000000),'D141')
    file.parent.chmod(0o555)
    try:case('P33','Persistence error after confirmed change','set 45',dict(error='io.github.powercap.Error.Persist',target=45,msr='45/45',mmio='45/45',saved=25000000),'D219')
    finally:file.parent.chmod(0o755)
    case('P34','Restart uses durable target','boot',dict(target=25,msr='25/25',mmio='25/25'),'D724')
for i in range(3):
    with fixture(M,D):
        limits(M,100,115);limits(D,40,50)
        run('boot');run('set 25')
        if i==0:
            case('K1','Restart preserves unequal dual snapshots','boot',dict(stocks=2,kept=1,msr='25/25',mmio='25/25'),'D724')
            case('K2','Distinct stock restore','restore',dict(ok=1,msr='100/115',mmio='40/50',target=0,saved=0),'D346')
        if i==1:
            (root/D).rename(tmp/'off')
            case('K3','Restart missing MMIO retains snapshot','boot',dict(kept=1,stocks=2),'D736')
            (tmp/'off').rename(root/D)
            case('K4','Returning MMIO must recover own stock','restore',dict(mmio='40/50'),'D78 D346','Critical')
        if i==2:
            zone(P,30,35)
            case('K5','Unmatched package with divergent stock','restore',dict(ok=-1,pkg='30/35',writes=0),'D78 D346','Critical')
with fixture(M):
    case('K6','Unknown stock','restore',dict(ok=-1,writes=0),'D346')
    limits(M,25,25)
    put(file,'limit_uw=25000000\norig_pl1_uw=100000000\norig_pl2_uw=115000000\norig_pl4_uw=150000000\n')
    run('boot')
    case('K7','Legacy seeded stock','restore',dict(msr='100/115',ok=1),'D736')
    run('set 25'); put(attr(M,0,'min_power_uw'),105000000)
    case('K8','Clamped restore (see stderr)','restore',dict(msr='105/115',ok=1),'R761')
with fixture(M,D):
    run('boot');run('set 25')
    case('K9','Stock partial write must say partial','restore @1 3',dict(ok=-1,error='io.github.powercap.Error.Partial',target=25,saved=25000000),'D377')
    put(attr(D,1,'name'),'other')
    limits(M,25,25);limits(D,25,25)
    case('K10','Ambiguous required restore','restore',dict(ok=-1,target=25,saved=25000000,mmio='25/25'),'R761','Critical')
with fixture(M):
    attr(M,0,'max_power_uw').unlink()
    run('scan')
    case('B1','PL4 only','apply 35',dict(ok=0,writes=0),'R355')
    put(attr(M,0,'max_power_uw'),40000000);put(attr(M,0,'min_power_uw'),50000000)
    run('scan')
    case('B2','Contradictory bounds','apply 35',dict(ok=0,writes=0),'R355')
    attr(M,0,'min_power_uw').unlink();put(attr(M,1,'max_power_uw'),80000000)
    run('scan')
    case('B3','40/80 metadata, characterize max policy','bounds',dict(max=80000000,source='fw'),'R355')
    limits(M,100,115);run('boot')
    case('B4','Observed 115 dominates metadata 40/80','status',dict(BoundsSource='observed-default',MaxWatts=115),'D547')
    case('B5','Explicit 95 vs metadata 40/80, policy only','set 95',dict(msr='95/95',target=95),'R355')
with fixture(M,D):
    put(attr(D,0,'max_power_uw'),40000000);put(attr(M,0,'min_power_uw'),20000000)
    run('scan')
    case('B6','Common interval','bounds',dict(min=20000000,max=40000000),'R419')
    case('B7','Clamp common','apply 65',dict(msr='40/40',mmio='40/40'),'R520')
    for i,v in enumerate(['0','-1','nan','inf','-inf','1e300']):
        case('N'+str(i),'Reject '+v,'apply '+v,dict(ok=0,writes=0),'R520')
with fixture(M):
    run('scan');limits(M,10,65)
    case('S8','Cached 65, external 10, read fault on PL1','auto 25 @5 0',dict(ok=0,writes=0,msr='10/65'),'R148 R636','Critical')
with fixture(M,D):
    run('boot');run('set 25');limits(M,65,65)
    (root/D).rename(tmp/'off')
    case('I10','Watchdog cannot prove full enforcement while missing','status',dict(RequiredZones=2,Enforcing=0),'D78')
    run('tick')
    case('I11','After tick missing zone remains unresolved','status',dict(RequiredZones=2,Enforcing=0),'D141')
with fixture(M,D):
    limits(M,100,115);limits(D,40,50);run('boot');run('set 25')
    put(attr(D,1,'name'),'unknown')
    case('K11','Fresh ambiguous restore without prior faults','restore',dict(ok=-1,target=25,saved=25000000,mmio='25/25'),'R761','Critical')
with fixture(M):
    run('boot');run('set 25')
    put(file,'limit_uw=45000000\nlimit_uw=65000000\n')
    limits(M,100,115)
    case('K12','Corrupt duplicate target ignored at startup','boot',dict(target=0,writes=0,msr='100/115'),'D724')
with fixture(M):
    run('status')
    (root/M).rename(tmp/'old')
    zone(D)
    put(root/D/'energy_uj',26000000)
    case('T11','GetStatus new source same slot/range','status',dict(PowerValid=0),'E76 D547','Medium')
    put(root/D/'max_energy_range_uj',90000000)
    case('T12','GetStatus changed range','status',dict(PowerValid=0),'E76 D547')
    (root/D/'energy_uj').unlink()
    case('T13','GetStatus lost counter','status',dict(PowerValid=0),'E76 D547')
with fixture(M):
    limits(M,100,115)
    put(attr(M,0,'max_power_uw'),40000000)
    run('boot')
    case('B8','Only firmware candidate 40, observed 115','status',dict(BoundsSource='observed-default',MaxWatts=115),'R355')
    case('B9','Single metadata field, observed policy','set 65',dict(msr='65/65',target=65),'R355')
with fixture(M,D):
    run('boot');run('set 25')
    for i in (0,1,2):attr(D,i).unlink()
    case('I12','Known backend lost all control files','status',dict(RequiredZones=2,Enforcing=0),'R94 D78','Critical')
with open(sys.argv[2],'w') as f:
    for row in rows:print('|'+ '|'.join(row)+'|',file=f)
print('RESULT',len(rows),sum(r[4]=='FAIL' for r in rows))

sys.exit(any(r[4]=='FAIL' for r in rows))
