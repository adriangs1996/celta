#!/bin/sh
set -eu
celta=$1
cc=$2
panel=$3/examples/panel.c
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
if [ -n "${TELAR:-}" ]; then
    set -- "@$TELAR/modules/flags.txt" -include "$TELAR/modules/banned.h"
else
    set -- -Wall -Wextra -Wpedantic -Wconversion -Wmissing-prototypes -Werror \
        -Wunsafe-buffer-usage
fi
"$celta" check "$panel" "$@"
"$celta" emit-llvm "$panel" "$@" -o panel.ll
"$celta" compile "$panel" "$@" -O2 -o panel.o
"$celta" cc panel.o "$CELTA_STD" -o panel
./panel
echo 'int main(int argc, char **argv) { return argv[argc] != 0; }' >unsafe.c
status=0
"$celta" check unsafe.c "$@" 2>log || status=$?
test "$status" = 1
grep -q 'unsafe buffer access' log
