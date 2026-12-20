from pathlib import Path
def zone(root,name='intel-rapl:0',a=100,b=115,maximum=115):
    p=Path(root)/'fx/class/powercap'/name
    p.mkdir(parents=True)
    (Path(root)/'state').mkdir(exist_ok=True)
    (p/'name').write_text('package-0')
    for i,(role,value) in enumerate(zip(('long_term','short_term','peak_power'),(a,b,150))):
        (p/f'constraint_{i}_name').write_text(role)
        (p/f'constraint_{i}_power_limit_uw').write_text(str(value*1000000))
    (p/'constraint_0_max_power_uw').write_text(str(maximum*1000000))
    return p
if __name__=='__main__':
    import sys
    zone(sys.argv[1])
