#!/bin/sh
set -eu
celta=$1
bin=$(dirname "$2")
src=$3/tests/celta/results
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
export CELTA_CACHE_DIR="$tmp/cache"
"$celta" check "$src/invalid.c" -Xclang -verify -Xclang -verify-ignore-unexpected=note
build() {
    "$celta" cc -fcelta -Wall -Wextra -Werror "$@" -c "$src/use.c" -o use.o
    for layout in '#undef LARGE' '#define LARGE'; do
        { echo "$layout"; cat "$src/parser.c"; } >parser.c
        "$celta" cc -fcelta -Wall -Wextra -Werror "$@" -I"$src" -c parser.c -o parser.o
        "$bin/llvm-ar" rcs libparser.a parser.o
        "$celta" cc "$@" use.o libparser.a -o client
        ./client
    done
}
build -O0
"$bin/llvm-objdump" -d client >code
grep -E '(bl|callq?)[[:space:]].*celta\.op\..*Parser\.next' code
if "$celta" cc use.o -o missing 2>log; then exit 1; fi
grep -q 'missing interface result for ' log
build -O2
build -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
