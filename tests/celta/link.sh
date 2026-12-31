#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
for opt in -O0 -O2; do
    for unit in use provider; do
        "$1" compile "$3/tests/celta/link/$unit.c" "$opt" -o "$unit.o"
    done
    "$2" provider.o use.o -o client
    ./client
    "$2" use.o provider.o -o reverse
    ./reverse
    nm="$(dirname "$2")/llvm-nm"
    "$nm" -g --defined-only provider.o >symbols
    grep -Fq 'celta.ns.3_a_b_run' symbols
    grep -Fq 'celta.ns.1_a_b_run' symbols
    grep -Fq 'celta.ns.1_a_1_b_run' symbols
    grep -Fq 'celta_ns_3_a_b_run' symbols
    if grep -q helper symbols; then exit 1; fi
    "$nm" -u use.o | grep -Fq 'celta.ns.3_a_b_run'
    "$nm" -g --defined-only use.o >symbols
    if grep -q celta symbols; then exit 1; fi
done
