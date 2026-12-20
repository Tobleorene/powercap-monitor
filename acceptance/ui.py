import re,sys
from pathlib import Path
window=Path('src/gui/window.c').read_text()
tele=Path('src/gui/telemetry.h').read_text()
with (Path(sys.argv[1])/'ui.inc').open('w') as f:
    print(re.search(r'typedef struct \{.*?\} PowercapTelemetry;',tele,re.S)[0],file=f)
    for sym in ['powercap_window_apply_status_variant','powercap_window_on_telemetry']:
        print(re.search(r'^void '+sym+r'\([^;]*?\)\s*\{.*?^\}',window,re.M|re.S)[0],file=f)
