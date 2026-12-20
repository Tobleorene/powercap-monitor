"""Copy functions by symbol, fail loudly on incompatible format changes."""
from pathlib import Path
import re,sys
s=Path('src/daemon/powercapd.c').read_text()
def fn(name):
    return re.search(r'^static [\w *]+ '+name+r'\([^;{]*\)\s*\{.*?^\}',s,re.S|re.M)[0]
with (Path(sys.argv[1])/'callbacks.inc').open('w') as out:
    print(re.search(r'^#define PC_WATCHDOG_INTERVAL_US .*?^\} app_state;',s,re.S|re.M)[0],file=out)
    for name in ('monotonic_now update_power_sample system_has_control_zone sane_uw scan_with_stock inventory_missing reapply_limit watchdog_cb reply_set_limit reply_restore_stock append_str_prop append_double_prop append_bool_prop method_get_status sleep_signal_cb').split():
        print(fn(name),file=out)
    boot=fn('run_daemon')
    print('static app_state boot(pc_paths p){ app_state st={.paths=p}; pc_power_sample_init(&st.power);',file=out)
    print(boot[boot.index('int64_t limit_uw ='):boot.index('uint64_t now =')],file=out)
    print('return st;}',file=out)
