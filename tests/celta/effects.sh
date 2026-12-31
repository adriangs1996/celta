#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
dir="$3/tests/celta/effects"
for opt in -O0 -O2; do
    "$1" compile "$dir/client.c" "$opt" -o client.o
    "$1" cc client.o "$CELTA_STD" -o client
    ./client
done
"$1" emit-llvm "$dir/client.c" -O0 -o client.ll
for name in alloc resize free read write; do
    grep -q "call .*celta[_.].*${name}" client.ll
done
if grep -E 'call .*%[0-9]+\(|_Block_|_NSConcrete|__cxa_' client.ll; then exit 1; fi
"$1" check "$dir/invalid.c" -Xclang -verify -Xclang -verify-ignore-unexpected=note
