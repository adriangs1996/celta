#!/bin/sh
# Prueba el archivo con el prefijo y las herramientas que encontrará el cliente.
set -eu
archive=$(sh "$(dirname "$0")/archive.sh" "$1")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
unset CELTA_LLVM_ROOT CC CXX
export CELTA_PREFIX="$tmp/sdk"
mkdir "$CELTA_PREFIX"
tar -xJf "$archive" -C "$CELTA_PREFIX"
celta="$CELTA_PREFIX/bin/celta"
"$celta" --version
"$celta" init ejemplo
if [ -f /etc/alpine-release ]; then
    "$celta" cc -dumpmachine | grep -q musl
    # Telar enlaza su servidor estáticamente en Alpine.
    "$celta" cc -static -fcelta ejemplo/src/main.c "$CELTA_PREFIX/lib/libcelta_std.a" -o server
    readelf -l -d server >elf
    if grep -E 'INTERP|NEEDED' elf; then exit 1; fi
    ./server | grep -Fx '4 palabras distintas'
fi
cmake -S ejemplo -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/ejemplo | grep -Fx '4 palabras distintas'
