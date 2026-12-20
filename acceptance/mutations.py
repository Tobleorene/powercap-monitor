import sys,subprocess,tempfile
from pathlib import Path
def call(cmd,out=None):
    print('+',' '.join(str(x).replace(str(t),'BUILD') for x in cmd),flush=True)
    r=subprocess.run(cmd,stdout=out,stderr=subprocess.STDOUT)
    print('exit',r.returncode)
    return r.returncode
def passed(path):
    return {r.split('|')[1] for r in path.read_text().splitlines() if '|PASS|' in r}
good=passed(Path('acceptance/logs/release.md'))
assert len(good)>0
with tempfile.TemporaryDirectory() as d:
    t=Path(d)
    assert call(['python3','acceptance/extract.py',d])==0
    for i,(unit,old,new) in enumerate([
        ('rapl','if (ceiling_uw < gb.min_uw)','if (false)'),
        ('rapl','return any_applied && !any_failed;', 'return any_applied;'),
        ('rapl','out->verified == out->required;', 'out->verified > 0;'),
        ('energy','s->range_uj != z->max_energy_range_uj','false'),
        ('rapl','cur[a] > v + PC_READBACK_TOLERANCE_UW','cur[a] < v + PC_READBACK_TOLERANCE_UW')],1):
        src=Path('src/core/pc_'+unit+'.c')
        text=src.read_text()
        if old not in text:
            print(i,'NOT RUN',old);continue
        copy=t/src.name
        copy.write_text(text.replace(old,new,1))
        print('M',i,old,'=>',new)
        cmd=['gcc','-std=c11','-O1','-Isrc/core','-I'+d,*[copy if x==src else x for x in sorted(src.parent.glob('*.c'))],'acceptance/probe.c','-Wl,--wrap=pc_write_text,--wrap=pc_read_i64','-l:libsystemd.so.0','-o',t/'mut']
        assert call(cmd)==0
        with (t/'output').open('w') as out:
            assert call(['python3','acceptance/suite.py',t/'mut',t/'rows'],out) in (0,1)
        assert len((t/'rows').read_text().splitlines())==len(Path('acceptance/logs/release.md').read_text().splitlines())
        lost=good-passed(t/'rows')
        print(i,'KILLED' if lost else 'SURVIVED',sorted(lost))
