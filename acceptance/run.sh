#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
test "$(id -u)" != 0
ulimit -c 0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
log=acceptance/logs
mkdir -p "$log"
exec >"$log/run.log" 2>&1
bad=0
call(){
    echo "+ ${*//$tmp/BUILD}"
    rc=0
    "$@" || rc=$?
    echo exit=$rc
    if ((rc)); then bad=1; fi
}
call gcc --version
call uname -sm
call python3 --version
for t in meson clang valgrind; do command -v "$t" || echo "missing $t"; done
for t in libsystemd gtk4 libadwaita-1; do pkg-config --modversion "$t" || echo "missing $t"; done
call python3 acceptance/extract.py "$tmp"
export ASAN_OPTIONS=detect_leaks=0
echo ASAN_OPTIONS=$ASAN_OPTIONS
for mode in release sanitize; do
    flags=(-std=c11 -Isrc/core -I"$tmp" -O2)
    if [[ $mode == sanitize ]]; then flags+=(-O1 -g -fsanitize=address,undefined,float-cast-overflow -fno-omit-frame-pointer -no-pie); fi
    for t in core matrix; do
        call gcc "${flags[@]}" src/core/*.c tests/test_$t.c -o "$tmp/$t-$mode"
        call "$tmp/$t-$mode"
    done
    call gcc "${flags[@]}" src/core/*.c acceptance/probe.c -Wl,--wrap=pc_write_text,--wrap=pc_read_i64 -l:libsystemd.so.0 -o "$tmp/$mode"
    call python3 -u acceptance/suite.py "$tmp/$mode" "$log/$mode.md"
done
call python3 -u acceptance/suite.py "$tmp/release" unused "$log/generated.csv"
exit "$bad"
