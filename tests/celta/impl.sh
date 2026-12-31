#!/bin/sh
set -eu
celta=$1
nm="$(dirname "$2")/llvm-nm"
dir=$3/tests/celta/impl
std=$CELTA_STD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export CELTA_CACHE_DIR="$tmp/cache"
# El SDK de Linux no trae el complemento LTO de GNU ld.
if [ "$(uname)" = Linux ]; then lld=-fuse-ld=lld; else lld=; fi
build() {
    name=$1
    shift
    mkdir "$tmp/$name"
    cd "$tmp/$name"
    for unit in main other stamp; do
        "$celta" cc -fcelta "$@" -Wall -Wextra -Wpedantic -Werror -c "$dir/$unit.c" -o "$unit.o"
    done
    # shellcheck disable=SC2086
    "$celta" cc "$@" $lld main.o other.o stamp.o "$std" -o main
    ./main
}
build debug -O0 -g &
debug=$!
build release -O2 &
release=$!
build thin -O2 -flto=thin &
thin=$!
build sanitized -O0 -fsanitize=address,undefined &
sanitized=$!
for job in $debug $release $thin $sanitized; do wait "$job"; done

# Dos clientes comparten una sola copia de cada operación.
cd "$tmp/debug"
"$nm" main | grep 'celta\.g\.4_post_Letter\.stamp\.' | sort >copies
test -s copies
test "$(awk '{print $NF}' copies | sort | uniq -d | wc -l)" -eq 0

# Sin el módulo, el error nombra la operación.
# shellcheck disable=SC2086
if "$celta" cc $lld main.o other.o "$std" -o broken 2>log; then exit 1; fi
grep -q '4_post_Letter\.stamp' log
