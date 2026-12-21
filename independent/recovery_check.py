# Additive final-round check (does NOT modify independent/verify.py assertions):
# hard assertions for the F2 recovery outcomes that verify.py only prints —
# after both backends and the normal 115 W bound return and the daemon
# restarts, the persisted target stays limit_uw=65000000 and the fresh
# GetStatus reports RequestedWatts=65.00 in all four paths (resume, tick,
# boot, CLI); the constrained CLI must also log a DEGRADED/incomplete
# outcome while preserving its existing tested zero-exit convention.
import tempfile,sys,subprocess,os,re
from pathlib import Path
from fixture import zone
bin=Path(sys.argv[1]).resolve()
M='intel-rapl:0'
D='intel-rapl-mmio:0'
def launch(t,name,*args,stdin=''):
    env=dict(os.environ,POWERCAP_SYSFS_ROOT=str(t/'fx'),POWERCAP_STATE_DIR=str(t/'state'))
    p=subprocess.run([bin/name,*args],cwd=t,env=env,text=True,input=stdin,capture_output=True,timeout=10)
    print(name,args,'exit',p.returncode,p.stdout.strip(),p.stderr.strip())
    return p
def line(t):return (t/'state/limit.conf').read_text().splitlines()[0]
fails=0
for mode in ('resume','tick','boot','cli'):
    for constrained in (False,True):
        with tempfile.TemporaryDirectory() as d:
            t=Path(d)
            m=zone(t,M,30,40);mmio=zone(t,D,80,90)
            print('RECOVERY-CHECK',mode,'constrained' if constrained else 'unconstrained')
            proc=subprocess.Popen([bin/'probe'],cwd=t,text=True,stdin=subprocess.PIPE,stdout=subprocess.PIPE)
            def run(s):
                proc.stdin.write(s+'\n');proc.stdin.flush()
                val=proc.stdout.readline().strip();print('>',s,'=>',val);assert val;return val
            assert 'ok=1' in run('boot')
            assert 'ok=1' in run('set 65')
            assert line(t)=='limit_uw=65000000'
            mmio.rename(t/'offline')
            if constrained:(m/'constraint_0_max_power_uw').write_text('40000000')
            for n in (0,1):(m/f'constraint_{n}_power_limit_uw').write_text('30000000' if mode=='boot' else '90000000')
            cli_err=''
            if mode=='cli':
                p=launch(t,'powercapd','--reapply');cli_err=p.stderr
                assert p.returncode==0,'CLI must keep its zero-exit convention'
            else:run(mode)
            stat=run('status')
            ok=('RequiredZones=2' in stat and 'Partial=1' in stat and 'Enforcing=0' in stat
                and line(t)=='limit_uw=65000000')
            if mode=='cli' and constrained:
                degraded='DEGRADED' in cli_err
                assert degraded,'constrained CLI must log DEGRADED/incomplete'
                ok=ok and degraded
            (t/'offline').rename(mmio)
            (m/'constraint_0_max_power_uw').write_text('115000000')
            proc.stdin.close();assert proc.wait(timeout=5)==0
            r=launch(t,'probe',stdin='boot\nstatus\n')
            assert r.returncode==0
            req=re.search(r'RequestedWatts=([0-9.]+)',r.stdout)
            rec_ok=line(t)=='limit_uw=65000000' and req is not None and req.group(1)=='65.00'
            verdict='PASS' if (ok and rec_ok) else 'FAIL'
            if verdict=='FAIL':fails+=1
            print('RESULT',mode,constrained,'saved',line(t),'requested',req.group(1) if req else None,
                  'cli-degraded' if 'DEGRADED' in cli_err else 'cli-full',verdict)
print('recovery-check fails',fails)
sys.exit(1 if fails else 0)
