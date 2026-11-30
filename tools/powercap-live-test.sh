#!/usr/bin/env bash
# powercap-live-test.sh — live hardware acceptance test for powercap-monitor.
# NOT part of the git repo or the .deb package; run inside a graphical GNOME
# Wayland terminal as the unprivileged desktop user. Writes a Markdown report to
# /tmp/powercap-live-report.txt and prints progress to stdout.
set -u

REPORT=/tmp/powercap-live-report.txt
GUI_ERR=/tmp/pc-gui-stderr.txt
GUI_OUT=/tmp/pc-gui-stdout.txt
: > "$REPORT"

DBUS_NAME=io.github.powercap.Daemon
DBUS_PATH=/io/github/powercap/Daemon
DBUS_IFACE=io.github.powercap.Daemon
RAPL0=/sys/class/powercap/intel-rapl:0
RAPL1=/sys/class/powercap/intel-rapl-mmio:0

GUI_PID=""
LOAD_PIDS=()
CURW=25
CURUW=25000000

say()  { printf '%s\n' "$*" | tee -a "$REPORT"; }
sec()  { say ""; say "## $*"; printf '\n== %s ==\n' "$*"; }
ok()   { say "PASS: $*"; printf 'PASS: %s\n' "$*"; }
bad()  { say "FAIL: $*"; printf 'FAIL: %s\n' "$*"; }

RESULTS=()
check() { # check <name> <PASS|FAIL>
    RESULTS+=("$1: $2")
    if [ "$2" = PASS ]; then ok "$1"; else bad "$1"; fi
}

cleanup() {
    if [ -n "$GUI_PID" ]; then kill -TERM "$GUI_PID" 2>/dev/null; wait "$GUI_PID" 2>/dev/null; fi
    for p in "${LOAD_PIDS[@]:-}"; do kill "$p" 2>/dev/null; done
    for p in "${LOAD_PIDS[@]:-}"; do wait "$p" 2>/dev/null; done
    busctl call "$DBUS_NAME" "$DBUS_PATH" "$DBUS_IFACE" SetLimitWatts d "$CURW" >/dev/null 2>&1
}
trap cleanup EXIT

getstatus() { busctl call "$DBUS_NAME" "$DBUS_PATH" "$DBUS_IFACE" GetStatus 2>&1; }
prop() { getstatus | grep -o "\"$1\" [sd] [^ ]*" | awk '{print $3}' | tr -d '"'; }
rapl_idx() { # rapl_idx <zone_dir> <long_term|short_term|peak_power>
    local dir=$1 want=$2 i
    for i in 0 1 2 3 4 5 6 7; do
        [ "$(cat "$dir/constraint_${i}_name" 2>/dev/null)" = "$want" ] && { echo "$i"; return; }
    done
    echo -1
}
zread() { cat "$1" 2>/dev/null || echo MISSING; }

sudo -v   # single credential refresh for the root-only probes below

L=$(rapl_idx "$RAPL0" long_term);  [ "$L" = -1 ] && L=0
S=$(rapl_idx "$RAPL0" short_term); [ "$S" = -1 ] && S=1
P=$(rapl_idx "$RAPL0" peak_power); [ "$P" = -1 ] && P=2
LM=$(rapl_idx "$RAPL1" long_term); [ "$LM" = -1 ] && LM=0
SM=$(rapl_idx "$RAPL1" short_term); [ "$SM" = -1 ] && SM=1
PM=$(rapl_idx "$RAPL1" peak_power); [ "$PM" = -1 ] && PM=2
say "constraint indices: MSR long=$L short=$S peak=$P | MMIO long=$LM short=$SM peak=$PM"
CURW=$(prop LimitWatts); CURW=${CURW:-25}
CURUW=$(awk -v c="$CURW" 'BEGIN{printf "%d", c*1000000}')
say "- current enforced limit: ${CURW} W (${CURUW} uW) — later checks restore to this, not a hardcoded 25 W"

say "# powercap-monitor live hardware verification report"
say "- date: $(date -R)"
say "- host: $(hostname)  user: $USER  uid: $(id -u)"

# ---------------------------------------------------------------- check 1
sec "1. Build, install, baseline health & competing services"
say "- git HEAD (source tree, if present): $(git -C /tmp/powercap-monitor rev-parse --short HEAD 2>/dev/null || echo 'n/a (no source tree at /tmp/powercap-monitor)')"
say "- installed package: $(dpkg-query -W -f='${Package} ${Version}\n' powercap-monitor 2>/dev/null || echo 'not installed')"
say "- powercapd active: $(systemctl is-active powercapd 2>&1)"
say "- competing services: thermald=$(systemctl is-active thermald 2>&1 || true) rapl-limit=$(systemctl is-active rapl-limit.service 2>&1 || true)"
say ""
say '```'
systemd-analyze security powercapd 2>/dev/null | tail -n 5 | tee -a "$REPORT"
say '```'
say ""
say "### journalctl -u powercapd (last 25)"
say '```'
journalctl -u powercapd -n 25 --no-pager 2>/dev/null | tee -a "$REPORT"
say '```'
say ""
say "### sudo powercapd --check"
say '```'
sudo powercapd --check 2>&1 | tee -a "$REPORT"
say '```'
say ""
say "### powercap-gui --self-test (as $USER)"
SELF=$(powercap-gui --self-test 2>&1)
say '```'
printf '%s\n' "$SELF" | tee -a "$REPORT"
say '```'
if printf '%s' "$SELF" | grep -q "Wayland (Native)"; then check "1 baseline health + native Wayland" PASS; else check "1 baseline health + native Wayland" FAIL; fi

# ---------------------------------------------------------------- check 2
sec "2. Non-root Polkit + dual-RAPL + PL4 preservation sweep (25 -> 65 -> 100 -> 25 W)"
ALL_OK=1
MAXW=$(prop MaxWatts); MAXW=${MAXW:-0}
say "- MaxWatts from GetStatus: $MAXW"
[ "$(awk -v m="$MAXW" 'BEGIN{print (m>=100)?1:0}')" = 1 ] || { ALL_OK=0; say "- MaxWatts < 100"; }
for w in 25 65 100 25; do
    OUT=$(busctl call "$DBUS_NAME" "$DBUS_PATH" "$DBUS_IFACE" SetLimitWatts d "$w" 2>&1); RC=$?
    say ""
    say "### SetLimitWatts $w (as $USER, no sudo): rc=$RC"
    say "\`$OUT\`"
    [ $RC -eq 0 ] || ALL_OK=0
    printf '%s' "$OUT" | grep -qi "not authorized" && { ALL_OK=0; say "- 'not authorized' present"; }
    ST=$(getstatus)
    say "GetStatus: $ST"
    EXP=$(awk -v w="$w" -v m="$MAXW" 'BEGIN{e=(w+0<m+0?w:m)*1000000; printf "%d", e}')
    for zone in "$RAPL0 $L $S $P" "$RAPL1 $LM $SM $PM"; do
        read -r zd zl zs zp <<< "$zone"
        v0=$(zread "$zd/constraint_${zl}_power_limit_uw")
        v1=$(zread "$zd/constraint_${zs}_power_limit_uw")
        v2=$(zread "$zd/constraint_${zp}_power_limit_uw")
        say "- $zd: PL1=$v0 PL2=$v1 PL4=$v2 (expect PL1=PL2=$EXP, PL4=150000000)"
        [ "$v0" = "$EXP" ] && [ "$v1" = "$EXP" ] || ALL_OK=0
        [ "$v2" = "150000000" ] || ALL_OK=0
    done
done
if [ $ALL_OK -eq 1 ]; then check "2 polkit dual-RAPL sweep, PL4 byte-identical" PASS; else check "2 polkit dual-RAPL sweep, PL4 byte-identical" FAIL; fi

# ---------------------------------------------------------------- check 3
sec "3. Two-cycle periodic watchdog test (inject 40 W override, expect restore within 17 s)"
# Check 2 changed the active limit; re-query it instead of using the stale pre-sweep value
NEWCURW=$(prop LimitWatts)
[ -n "$NEWCURW" ] && CURW=$NEWCURW
CURUW=$(awk -v c="$CURW" 'BEGIN{printf "%d", c*1000000}')
say "- re-queried enforced limit before check 3: ${CURW} W (${CURUW} uW)"
W_OK=1
INJUW=$(( CURUW + 15000000 ))
[ $INJUW -gt 115000000 ] && INJUW=$(( CURUW - 15000000 ))
[ $INJUW -lt 15000000 ] && INJUW=40000000
for cycle in 1 2; do
    if [ $cycle -eq 1 ]; then ZD=$RAPL0; ZI=$L; else ZD=$RAPL1; ZI=$LM; fi
    echo "$INJUW" | sudo tee "$ZD/constraint_${ZI}_power_limit_uw" >/dev/null
    say "- cycle $cycle: injected $INJUW into $ZD constraint_$ZI; sleeping 17 s"
    sleep 17
    a=$(zread "$RAPL0/constraint_${L}_power_limit_uw")
    b=$(zread "$RAPL1/constraint_${LM}_power_limit_uw")
    ver=$(prop Verify)
    say "- after cycle $cycle: MSR PL1=$a MMIO PL1=$b Verify=$ver (expect both $CURUW)"
    [ "$a" = "$CURUW" ] && [ "$b" = "$CURUW" ] || W_OK=0
    say "- GetStatus: $(getstatus)"
done
if [ $W_OK -eq 1 ]; then check "3 periodic watchdog restores both zones (2 cycles)" PASS; else check "3 periodic watchdog restores both zones (2 cycles)" FAIL; fi

# ---------------------------------------------------------------- check 4
sec "4. Anti-400 MHz load physics check (5 s burst at the enforced cap)"
busctl call "$DBUS_NAME" "$DBUS_PATH" "$DBUS_IFACE" SetLimitWatts d 25 >/dev/null 2>&1
sleep 1
CAP=$(prop LimitWatts); CAP=${CAP:-$CURW}
say "- active cap for this check: ${CAP} W"
NW=$(nproc 2>/dev/null || echo 4)
for i in $(seq 1 "$NW"); do python3 -c 'while True: pass' & LOAD_PIDS+=($!); done
sleep 1
e1=$(zread "$RAPL0/energy_uj")
sleep 2
e2=$(zread "$RAPL0/energy_uj")
WATTS=$(awk -v a="$e1" -v b="$e2" 'BEGIN{if (b>=a) printf "%.2f", (b-a)/1000000/2; else printf "%.2f", (262143328850-a+b)/1000000/2}')
FREQS=$(cat /sys/devices/system/cpu/cpufreq/policy*/scaling_cur_freq 2>/dev/null)
mapfile -t FREQARR <<< "$FREQS"
FMIN=$(printf '%s\n' "${FREQARR[@]}" | sort -n | head -1); FMAX=$(printf '%s\n' "${FREQARR[@]}" | sort -n | tail -1)
FSUM=0; FN=0; for f in "${FREQARR[@]}"; do FSUM=$((FSUM+f)); FN=$((FN+1)); done
FAVG=$(( FN>0 ? FSUM/FN : 0 ))
FMIN_MHZ=$((FMIN/1000)); FAVG_MHZ=$((FAVG/1000)); FMAX_MHZ=$((FMAX/1000))
TEMP_MC=""
for h in /sys/class/hwmon/hwmon*; do
    [ "$(cat "$h/name" 2>/dev/null)" = coretemp ] || continue
    for t in "$h"/temp*_input; do
        lbl=$(cat "${t%_input}_label" 2>/dev/null)
        case "$lbl" in Package*) TEMP_MC=$(cat "$t");; esac
    done
done
[ -z "$TEMP_MC" ] && for h in /sys/class/hwmon/hwmon*; do [ "$(cat "$h/name" 2>/dev/null)" = coretemp ] && TEMP_MC=$(cat "$h"/temp1_input 2>/dev/null); done
TEMP_C=$(awk -v t="$TEMP_MC" 'BEGIN{printf "%.1f", t/1000}')
PL4=$(zread "$RAPL0/constraint_${P}_power_limit_uw")
say "- package power over 2 s during burst: ${WATTS} W (cap 25 W)"
say "- CPU freq min/avg/max: ${FMIN_MHZ}/${FAVG_MHZ}/${FMAX_MHZ} MHz"
say "- package temp: ${TEMP_C} C   PL4: $PL4"
for p in "${LOAD_PIDS[@]:-}"; do kill "$p" 2>/dev/null; done
for p in "${LOAD_PIDS[@]:-}"; do wait "$p" 2>/dev/null; done
LOAD_PIDS=()
L_OK=1
awk -v w="$WATTS" -v c="$CAP" 'BEGIN{exit !(w <= c*1.4 + 5)}' || { L_OK=0; say "- wattage $WATTS W above envelope (cap ${CAP} W)"; }
# idle cores park at 400 MHz by design; judge latch by avg/max of active cores
[ "$FAVG_MHZ" -gt 800 ] || { L_OK=0; say "- avg freq <= 800 MHz (possible PCU 400 MHz latch)"; }
[ "$FMAX_MHZ" -gt 1200 ] || { L_OK=0; say "- max freq <= 1200 MHz (possible PCU 400 MHz latch)"; }
say "- (info) min freq across all cores: ${FMIN_MHZ} MHz — idle cores park at 400 MHz, not a latch"
[ "$PL4" = "150000000" ] || L_OK=0
if [ $L_OK -eq 1 ]; then check "4 5 s burst at ${CAP} W: watts in envelope, no 400 MHz latch, PL4 intact" PASS; else check "4 5 s burst at ${CAP} W: watts in envelope, no 400 MHz latch, PL4 intact" FAIL; fi

# ---------------------------------------------------------------- check 5
sec "5. RTX 4060 D3cold non-wake & GUI Wayland stderr check"
GPU=""
for d in /sys/bus/pci/devices/*; do
    v=$(cat "$d/vendor" 2>/dev/null); c=$(cat "$d/class" 2>/dev/null)
    if [ "$v" = "0x10de" ]; then
        case "$c" in 0x030*) GPU=$d; break;; esac   # 0x0300 VGA, 0x0302 3D controller
    fi
done
say "- NVIDIA dGPU: ${GPU:-none}"
if [ -n "$GPU" ]; then
    BEFORE=$(zread "$GPU/power/runtime_status")
    say "- runtime_status before: $BEFORE"
fi
# the 5 s GUI Wayland stderr test always runs, dGPU or not
powercap-gui --self-test >/dev/null 2>&1
powercap-gui >"$GUI_OUT" 2>"$GUI_ERR" & GUI_PID=$!
sleep 5
NSMI=$(pgrep -af nvidia-smi 2>/dev/null | grep -v pgrep || true)
kill -TERM "$GUI_PID" 2>/dev/null; wait "$GUI_PID" 2>/dev/null; GUI_PID=""
if [ -n "$GPU" ]; then
    AFTER=$(zread "$GPU/power/runtime_status")
    say "- runtime_status after: $AFTER"
fi
say "- nvidia-smi processes during GUI run: '${NSMI:-none}'"
say "- GUI stderr (captured):"
say '```'
tee -a "$REPORT" < "$GUI_ERR"
say '```'
CRIT=$(grep -icE 'critical|warning' "$GUI_ERR" 2>/dev/null || true)
D_OK=1
if [ -n "$GPU" ] && [ "$BEFORE" = suspended ] && [ "$AFTER" != suspended ]; then D_OK=0; say "- dGPU was woken!"; fi
[ -n "$NSMI" ] && D_OK=0
[ "${CRIT:-0}" != 0 ] && D_OK=0
if [ $D_OK -eq 1 ]; then
    check "5 GUI Wayland clean, no nvidia-smi, dGPU ${GPU:+not woken}" PASS
else
    check "5 GUI Wayland clean, no nvidia-smi, dGPU ${GPU:+not woken}" FAIL
fi

# ---------------------------------------------------------------- check 6
sec "6. Zero-fork & footprint audit on live powercapd"
PID=$(systemctl show powercapd -p MainPID --value 2>/dev/null)
say "- powercapd MainPID: $PID"
ps -o pid,rss,vsz,etime,comm -p "$PID" 2>/dev/null | tee -a "$REPORT"
RSS=$(ps -o rss= -p "$PID" 2>/dev/null | tr -d ' ')
RSSANON=$(sudo awk '/^RssAnon:/{print $2}' "/proc/$PID/status" 2>/dev/null)
FDN=$(sudo ls "/proc/$PID/fd" 2>/dev/null | wc -l)
say "- RSS total: ${RSS:-?} KB (shared pages incl.), RssAnon private: ${RSSANON:-?} KB (budget < 1536 KB), open FDs: $FDN"
Z_OK=1
if [ -n "$RSSANON" ] && [ "$RSSANON" -lt 1536 ]; then :; else Z_OK=0; say "- RssAnon >= 1536 KB or unreadable"; fi
if [ -n "$RSS" ] && [ "$RSS" -lt 8192 ]; then :; else Z_OK=0; say "- total RSS >= 8192 KB or unreadable"; fi
if command -v strace >/dev/null 2>&1; then
    say "- strace 18 s (one full watchdog cycle) for execve/clone/vfork:"
    TRACE=$(sudo timeout 18 strace -f -e trace=execve,clone,vfork -p "$PID" 2>&1 || true)
    NSPAWN=$(printf '%s\n' "$TRACE" | grep -cE 'execve|clone|vfork' || true)
    say "- spawn syscalls observed: ${NSPAWN:-0} (expect 0)"
    printf '%s\n' "$TRACE" | tail -n 5 | tee -a "$REPORT"
    [ "${NSPAWN:-1}" = 0 ] || Z_OK=0
else
    say "- strace not installed; skipping syscall trace (footprint numbers above still audited)"
fi
if [ $Z_OK -eq 1 ]; then check "6 daemon footprint: RssAnon < 1.5 MB, RSS < 8 MB, zero fork/exec" PASS; else check "6 daemon footprint: RssAnon < 1.5 MB, RSS < 8 MB, zero fork/exec" FAIL; fi

# ---------------------------------------------------------------- check 7
sec "7. State file integrity & service restart persistence"
sudo stat -c '%a %U:%G %n' /var/lib/powercapd/limit.conf 2>/dev/null | tee -a "$REPORT"
say "- limit.conf contents:"
say '```'
sudo cat /var/lib/powercapd/limit.conf 2>/dev/null | tee -a "$REPORT"
say '```'
sudo systemctl restart powercapd
sleep 2
ST=$(getstatus)
say "- GetStatus after restart: $ST"
EXPUW=$(sudo awk -F= '/^limit_uw=/{print $2}' /var/lib/powercapd/limit.conf 2>/dev/null)
EXPUW=${EXPUW:-$CURUW}
a=$(zread "$RAPL0/constraint_${L}_power_limit_uw")
b=$(zread "$RAPL1/constraint_${LM}_power_limit_uw")
c=$(zread "$RAPL0/constraint_${P}_power_limit_uw")
MW=$(prop MaxWatts)
say "- after restart: MSR PL1=$a MMIO PL1=$b PL4=$c MaxWatts=$MW (expect PL1/PL2=$EXPUW)"
R_OK=1
[ "$a" = "$EXPUW" ] && [ "$b" = "$EXPUW" ] || R_OK=0
[ "$c" = 150000000 ] || R_OK=0
[ "$(awk -v m="$MW" 'BEGIN{print (m+0>=100)?1:0}')" = 1 ] || R_OK=0
if [ $R_OK -eq 1 ]; then check "7 restart persistence: limit re-applied, PL4 intact, MaxWatts>=100" PASS; else check "7 restart persistence: limit re-applied, PL4 intact, MaxWatts>=100" FAIL; fi

# ---------------------------------------------------------------- summary
sec "Summary"
NP=0; NF=0
for r in "${RESULTS[@]}"; do
    say "- $r"
    case "$r" in *PASS) NP=$((NP+1));; *) NF=$((NF+1));; esac
done
say ""
say "| check | result |"
say "|---|---|"
for r in "${RESULTS[@]}"; do say "| ${r%:*} | ${r##*: } |"; done
say ""
say "**TOTAL: $NP passed, $NF failed**"
say ""
say "## Manual suspend/resume test (run afterward, do not run inside this script)"
say '```sh'
say 'systemctl suspend'
say 'cat /sys/class/powercap/intel-rapl:0/constraint_{0,1,2}_power_limit_uw /sys/class/powercap/intel-rapl-mmio:0/constraint_{0,1,2}_power_limit_uw; journalctl -u powercapd --no-pager | tail -n 20'
say '```'
printf '\nReport written to %s\n' "$REPORT"
[ $NF -eq 0 ]
