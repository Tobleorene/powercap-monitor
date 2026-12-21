#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
test "$(id -u)" != 0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 acceptance/mutations.py >acceptance/logs/mutations.log 2>&1
exec >acceptance/logs/ui.log 2>&1
echo '+ python3 acceptance/ui.py BUILD'
python3 acceptance/ui.py "$tmp"
echo 'exit=0'
echo '+ gcc -std=c11 -IBUILD acceptance/ui.c -l:libglib-2.0.so.0 -o BUILD/ui'
gcc -std=c11 -I"$tmp" acceptance/ui.c -l:libglib-2.0.so.0 -o "$tmp/ui"
echo 'exit=0'
echo '+ BUILD/ui'
rc=0
"$tmp/ui" || rc=$?
echo "exit=$rc"
exit "$rc"
