#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
test "$(id -u)" != 0
while read -r blob path; do
    [[ "$(git hash-object "$path")" == "$blob" ]] || { echo "Baseline mismatch $path" >&2; exit 2; }
done <qa/logs/source-blobs.txt
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p qa/logs
exec >qa/logs/run.log 2>&1
fail=0
export ASAN_OPTIONS=detect_leaks=0
echo "ASAN_OPTIONS=$ASAN_OPTIONS"
run(){
    echo "+ ${*//$tmp/BUILD}"
    rc=0
    "$@" || rc=$?
    echo "exit=$rc"
    if ((rc)); then fail=1; fi
}
run gcc --version
run uname -sm
for t in meson ninja clang valgrind cppcheck shellcheck appstreamcli; do command -v "$t" || echo "missing $t"; done
for t in gtk4 libadwaita-1 libsystemd; do pkg-config --modversion "$t" || echo "missing $t"; done
run desktop-file-validate data/io.github.powercap.Monitor.desktop
for f in debian/post* debian/prerm data/powercapd-resume tools/powercap-live-test.sh; do run bash -n "$f"; done
run python3 -c 'import xml.etree.ElementTree as et,glob;[et.parse(p) for p in glob.glob("data/io.*") if p.endswith(("conf","policy","xml"))]'
src=(src/core/*.c)
flags=(-std=c11 -Isrc/core -Wall -Wextra -Wpedantic -Werror -Wconversion -Wformat=2 -Wshadow -Wformat-truncation=2)
for f in "${src[@]}"; do run gcc "${flags[@]}" -O2 -D_FORTIFY_SOURCE=3 -c "$f" -o "$tmp/strict.o"; done
for f in "${src[@]}"; do run gcc -Isrc/core -std=c11 -fanalyzer -c "$f" -o "$tmp/check.o"; done
sed -n '17,119p;137,170p;554,563p' src/daemon/powercapd.c > "$tmp/callbacks.inc"
sed -n '598,646p' src/daemon/powercapd.c > "$tmp/boot.inc"
sed -n "121,126p" src/daemon/powercapd.c > "$tmp/auth.inc"
sed -n "128,135p;274,309p" src/daemon/powercapd.c > "$tmp/method.inc"
for mode in debug release sanitize; do
    case $mode in
        debug) opts=(-Og -g);;
        release) opts=(-O2);;
        sanitize) opts=(-O1 -g -no-pie -fsanitize=address,undefined,float-cast-overflow -fno-omit-frame-pointer);;
    esac
    for t in core matrix; do
        run gcc -std=c11 -Isrc/core "${opts[@]}" "${src[@]}" tests/test_$t.c -o "$tmp/$mode-$t"
        if [[ -x "$tmp/$mode-$t" ]]; then run "$tmp/$mode-$t"; fi
    done
    run gcc -std=c11 -Isrc/core -I"$tmp" "${opts[@]}" "${src[@]}" qa/tests/probe.c -Wl,--wrap=pc_write_text,--wrap=fsync -o "$tmp/$mode"
    if [[ -x "$tmp/$mode" ]]; then run python3 qa/tests/check.py "$tmp/$mode" "$mode"; fi
done
exit "$fail"
