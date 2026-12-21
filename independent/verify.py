import tempfile,sys,subprocess,os,re
from pathlib import Path
from fixture import zone
bin=Path(sys.argv[1]).resolve()
M='intel-rapl:0'
D='intel-rapl-mmio:0'
def pair(z):
    return tuple(int((z/f'constraint_{i}_power_limit_uw').read_text()) for i in range(3))
def launch(t,name,*args,stdin=''):
    env=dict(os.environ,POWERCAP_SYSFS_ROOT=str(t/'fx'),POWERCAP_STATE_DIR=str(t/'state'))
    p=subprocess.run([bin/name,*args],cwd=t,env=env,text=True,input=stdin,capture_output=True,timeout=10)
    print(name,args,'exit',p.returncode,p.stdout.strip(),p.stderr.strip())
    return p
L='limit_uw=25000000\n'
G='orig_pl4_uw=150000000\norig_pl1_uw=100000000\norig_pl2_uw=115000000\n'
A=f'zone.{M}.pl1_uw=100000000\n'
B=f'zone.{M}.pl2_uw=115000000\n'
F=L+G+A+B
cases=[
 ('valid modern',F,True),('valid legacy',L+G,True),
 ('duplicate numeric target',F+L,False),
 ('duplicate valid zone field',F+B,False),
 ('duplicate zero then positive',L+G+A.replace('100000000','0')+A+B,False),
 ('duplicate invalid target',F+'limit_uw=oops\n',False),
 ('malformed PL2',F.replace('pl2_uw=115000000\n','pl2_uw=oops\n'),False),
 ('missing zone PL2',L+G+A,False),
 ('missing zone PL1',L+G+B,False),
 ('empty zone id',F.replace(M,''),False),
 ('unrecognized zone suffix',F.replace('.pl1_uw=','.pl1_uw.extra='),False),
 ('duplicate global PL1',F+'orig_pl1_uw=45000000\n',False),
 ('zone PL2 out of range',L+G+A+B.replace('115000000','999999999'),False),
 ('malformed target',F.replace(L,'limit_uw=oops\n'),False),
 ('missing target',G+A+B,False),
 ('zone value empty',L+G+A+B.replace('115000000',''),False),
 ('malformed legacy PL1',L+G.replace('100000000','oops'),False),
 ('duplicate peak',F+'orig_pl4_uw=150000000\n',False),
 ('malformed zone PL1 alone',L+G+A.replace('100000000','oops')+B,False)]
out=[]
for i,(label,record,valid) in enumerate(cases,1):
    print('S',i,label,repr(record))
    observations=[]
    for mode in ('probe','cli'):
        with tempfile.TemporaryDirectory() as d:
            t=Path(d);z=zone(t);file=t/'state/limit.conf';file.write_text(record)
            if mode=='probe':
                load=launch(t,'loader')
                assert load.returncode==0
                ok=('zones=1 target=25000000' in load.stdout if valid else 'zones=0' in load.stdout and 'cleared=1' in load.stdout)
                if i in (3,6,12,14,15,17,18):ok=ok and 'legacy=0' in load.stdout and 'legacyCleared=1' in load.stdout
                p=launch(t,'probe',stdin='boot\n')
            else:p=launch(t,'powercapd','--reapply')
            values=pair(z)
            print('OBSERVED',mode,values,'state unchanged',record==file.read_text())
            ok &= p.returncode==0 and values==((25000000,25000000,150000000) if valid else (100000000,115000000,150000000))
            if not valid:ok &= record==file.read_text()
            observations.append(str(values[0]//1000000))
    out.append((f'S{i:02}',label,'accept' if valid else 'reject + clear',load.stdout.split(' zones=')[1].split()[0],'/'.join(observations),'PASS' if ok else 'FAIL'))
def line(t):return (t/'state/limit.conf').read_text().splitlines()[0]
inv=[]
for mode in ('resume','tick','boot','cli'):
    for constrained in (False,True):
        with tempfile.TemporaryDirectory() as d:
            t=Path(d)
            m=zone(t,M,30,40);mmio=zone(t,D,80,90)
            print('INVENTORY',mode,constrained)
            proc=subprocess.Popen([bin/'probe'],cwd=t,text=True,stdin=subprocess.PIPE,stdout=subprocess.PIPE)
            def run(s):
                print('>',s);proc.stdin.write(s+'\n');proc.stdin.flush()
                val=proc.stdout.readline().strip();print(val);assert val;return val
            run('boot');assert 'ok=1' in run('set 65')
            assert line(t)=='limit_uw=65000000'
            mmio.rename(t/'offline')
            if constrained:(m/'constraint_0_max_power_uw').write_text('40000000')
            for n in (0,1):(m/f'constraint_{n}_power_limit_uw').write_text('30000000' if mode=='boot' else '90000000')
            if mode=='cli':
                p=launch(t,'powercapd','--reapply');assert p.returncode==0
            else:run(mode)
            stat=run('status')
            observed=pair(m);saved=line(t)
            print('OBSERVED',observed,'saved',saved)
            known='RequiredZones=2' in stat and 'Partial=1' in stat and 'Enforcing=0' in stat
            ok=known and saved=='limit_uw=65000000'
            inv.append((mode,40 if constrained else 115,observed[0]//1000000,saved.split('=')[1],known,'PASS' if ok else 'FAIL'))
            proc.stdin.close();assert proc.wait(timeout=5)==0
            if constrained:
                (t/'offline').rename(mmio)
                (m/'constraint_0_max_power_uw').write_text('115000000')
                restarted=launch(t,'probe',stdin='boot\nstatus\n')
                assert restarted.returncode==0
                print('RECOVERY',mode,'after return and restart',line(t),'requested',re.search(r'RequestedWatts=([0-9.]+)',restarted.stdout)[1])
print('STATE MATRIX | expected loader result | observed zones return | final PL1 W boot/CLI')
for r in out:print('|'.join(map(str,r)))
print('INVENTORY MATRIX | max | PL1 | saved uW | status partial | verdict')
for r in inv:print('|'.join(map(str,r)))
sys.exit(int(any(r[-1]=='FAIL' for r in out+inv)))
