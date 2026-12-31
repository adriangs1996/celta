#!/bin/sh
set -eu
celta=$1
cc=$2
dir=$3/tests/celta/separate
std=$CELTA_STD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export CELTA_CACHE_DIR="$tmp/cache"
"$celta" check "$dir/invalid.c" -ferror-limit=0 -Xclang -verify -Xclang -verify-ignore-unexpected=note
# El SDK de Linux no trae el complemento LTO de GNU ld.
if [ "$(uname)" = Linux ]; then lld=-fuse-ld=lld; else lld=; fi
build() {
    name=$1
    shift
    mkdir "$tmp/$name"
    cd "$tmp/$name"
    for unit in game team ranking; do
        "$celta" cc -fcelta "$@" -Wall -Wextra -Wpedantic -Wconversion -Werror -c "$dir/$unit.c" -o "$unit.o"
    done
    # shellcheck disable=SC2086
    "$celta" cc "$@" $lld game.o team.o ranking.o "$std" -o game
    ./game
}
build debug -O0 -g &
debug=$!
build release -O2 &
release=$!
build thin -O2 -flto=thin &
thin=$!
build full -O2 -flto &
full=$!
build sanitized -O0 -fsanitize=address,undefined &
sanitized=$!
for job in $debug $release $thin $full $sanitized; do wait "$job"; done
