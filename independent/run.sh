#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
test "$(id -u)" != 0
ulimit -c 0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p evidence
exec >evidence/additional.log 2>&1
export PYTHONDONTWRITEBYTECODE=1
call(){
 echo "+ ${*//$tmp/BUILD}"
 rc=0
 "$@" || rc=$?
 echo exit=$rc
 return "$rc"
}
call python3 acceptance/extract.py "$tmp"
gccflags=(-O2 -std=c11 -Ideps -Isrc/core -I"$tmp")
call gcc "${gccflags[@]}" src/core/*.c independent/dispatch.c -l:libsystemd.so.0 -o "$tmp/dispatch"
call gcc "${gccflags[@]}" src/core/*.c src/daemon/powercapd.c -l:libsystemd.so.0 -o "$tmp/powercapd"
call gcc "${gccflags[@]}" src/core/*.c independent/load.c -o "$tmp/loader"
call gcc "${gccflags[@]}" src/core/*.c acceptance/probe.c -Wl,--wrap=pc_write_text,--wrap=pc_read_i64 -l:libsystemd.so.0 -o "$tmp/probe"
call python3 independent/fixture.py "$tmp"
(cd "$tmp"; call ./dispatch)
call python3 -u independent/verify.py "$tmp"
# Additive final-round check (separate from verify.py; original assertions
# unchanged): hard recovery assertions + degraded-CLI evidence. Pristine
# archive run.sh preserved at evidence/baseline-final/run.sh.orig.
call python3 -u independent/recovery_check.py "$tmp"
