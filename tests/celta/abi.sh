#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
dir="$3/tests/celta/abi"
for opt in -O0 -O2; do
    "$2" -std=c23 "$opt" -c "$dir/host.c" -o host.o
    "$2" -std=c23 "$opt" -DBASELINE -c "$dir/project.c" -o baseline.o
    "$1" compile "$dir/project.c" "$opt" -o delta.o
    for obj in baseline.o delta.o; do
        "$2" "$obj" host.o -o client
        ./client
    done
    echo "$opt"
    "$(dirname "$2")/llvm-size" baseline.o delta.o
    "$(dirname "$2")/llvm-nm" -u delta.o >symbols
    if grep -E 'Block|_NSConcrete|__cxa_|clang|LLVM' symbols; then exit 1; fi
done
"$1" emit-llvm "$dir/project.c" -O0 -o project.ll
test "$(grep -c '^define internal .*celta_identity_' project.ll)" = 2
if grep -E 'call .*%[0-9]+\(' project.ll; then exit 1; fi
