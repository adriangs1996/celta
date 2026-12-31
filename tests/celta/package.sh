#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
pkg="$d/moved prefix"
cmake --install "$4" --prefix "$d/stage" >/dev/null
mv "$d/stage" "$pkg"
cd "$d"
celta="$pkg/bin/celta"
test ! -e "$pkg/include/clang"
test ! -e "$pkg/bin/clang"
for tool in clang clang++; do
    test ! -e "$pkg/share/celta/llvm/bin/$tool"
    test ! -L "$pkg/share/celta/llvm/bin/$tool"
done
test ! -e "$pkg/lib/cmake/CDELTA"
if test -d "$pkg/share/celta/llvm"; then
    unset CELTA_LLVM_ROOT
else
    export CELTA_LLVM_ROOT="$(dirname "$(dirname "$2")")"
fi
"$celta" cc -std=c23 -fsyntax-only "$3/tests/celta/consumer/host.c"
"$celta" check "$3/examples/panel.c"
"$celta" cc -fcelta "$3/examples/panel.c" "$pkg"/lib*/libcelta_std.a -o main
./main
"$celta" format --check "$pkg"/include/std/*.h
sh "$3/tests/celta/format.sh" "$celta"
mv "$pkg/include/std/span.h" saved
status=0
"$celta" check "$3/examples/panel.c" 2>log || status=$?
test "$status" = 1
grep 'std/span.h' log
status=0
CELTA_LLVM_ROOT="$pkg" "$celta" cc --version 2>log || status=$?
test "$status" = 1
grep CELTA_LLVM_ROOT log
