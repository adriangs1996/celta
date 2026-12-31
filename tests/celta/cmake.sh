#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cmake --install "$4" --prefix "$d/stage" >/dev/null
mv "$d/stage" "$d/prefix"
cp -R "$3/tests/celta/cmake" "$d/src"
cd "$d"
for mode in package embedded; do
    if [ "$mode" = package ]; then
        arg="-DCMAKE_PREFIX_PATH=$d/prefix"
    else
        arg="-DCELTA_SOURCE_DIR=$3"
    fi
    build="$d/$mode"
    cmake -S "$d/src" -B "$build" "-DCMAKE_C_COMPILER=$d/prefix/bin/celta;cc" \
        -DCMAKE_CXX_COMPILER="$(dirname "$2")/clang++" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON "$arg"
    cmake --build "$build" --parallel 3
    "$build/panel"
    "$build/plain"
    "$build/other"
    grep '"command".*panel.c' "$build/compile_commands.json" >flags
    grep -q -- -fcelta flags
    if grep -E 'fplugin|fblocks' "$build/compile_commands.json"; then exit 1; fi
    sleep 1
    touch "$d/src/panel.h"
    cmake --build "$build" --target panel >log
    grep -q 'source.c' log
    grep -q 'panel.c' log
done
