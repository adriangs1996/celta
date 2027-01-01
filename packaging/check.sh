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
(
    cd ejemplo
    "$celta" build --release
    ./out/celta-release/ejemplo | grep -Fx '4 palabras distintas'
    "$celta" build --release | grep -F '0 actions'
)
if [ -f /etc/alpine-release ]; then
    "$celta" cc -dumpmachine | grep -q musl
    # Telar enlaza su servidor estáticamente en Alpine.
    "$celta" cc -static -fcelta ejemplo/src/main.c "$CELTA_PREFIX/lib/libcelta_std.a" -o server
    readelf -l -d server >elf
    if grep -E 'INTERP|NEEDED' elf; then exit 1; fi
    ./server | grep -Fx '4 palabras distintas'
fi
sed -e 's/@NAME@/ejemplo/g' -e 's/@VERSION@/0.1/g' \
    "$CELTA_PREFIX/share/celta/init/CMakeLists.txt" >ejemplo/CMakeLists.txt
"$celta" init ejemplo
cmake -S ejemplo -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/ejemplo | grep -Fx '4 palabras distintas'
