#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cmake --install "$4" --prefix "$d/stage" >/dev/null
pkg="$d/relocated sdk"
mv "$d/stage" "$pkg"
cd "$d"
celta="$pkg/bin/celta"
export CELTA_LLVM_ROOT="$(dirname "$(dirname "$2")")"
test -f "$pkg/$5/libcelta_std.a"
test -f "$pkg/$5/libcelta_build.a"
test -f "$pkg/include/celta/build.h"
test -f "$pkg/libexec/celta-plan.so"
test ! -e "$pkg/include/cdelta"
for file in "$pkg/include/std/testing.h" "$pkg/$5/libcelta_testing.a"; do
    if [ "$6" = 1 ]; then test -f "$file"; else test ! -e "$file"; fi
done
export CELTA_STD="$pkg/$5/libcelta_std.a"
sh "$3/tests/celta/check.sh" "$celta" "$2" "$3"
cp "$3/examples/panel.c" .
"$celta" format --check panel.c
"$celta" cc -fcelta panel.c "$CELTA_STD" -o panel
./panel

dir="$3/tests/celta/std"
skill="$3/skills/celta"
"$celta" check "$dir/invalid.c" -Xclang -verify -Xclang -verify-ignore-unexpected=note
lib="$pkg/$5"
testing=$6
if [ -n "${TELAR:-}" ]; then
    set -- "@$TELAR/modules/flags.txt" -include "$TELAR/modules/banned.h"
else
    set -- -Wall -Wextra -Wpedantic -Werror -Wconversion -Wunsafe-buffer-usage
fi
if [ "$testing" = 1 ]; then
    set -- "$@" -DTEST_ALLOCATORS "$lib/libcelta_testing.a"
fi
for client in hash collections io task; do
    "$celta" cc -fcelta -fno-blocks -O2 -pthread "$dir/$client.c" "$@" "$lib/libcelta_std.a" -o "$client"
    "./$client"
    nm -u "$client" >imports
    if grep -E '_NSConcrete|_Block_' imports; then exit 1; fi
done

for example in "$skill"/references/*.c; do
    if [ "${example##*/}" = testing.c ] && [ "$testing" = 0 ]; then continue; fi
    "$celta" format --check "$example"
    "$celta" cc -fcelta -O2 -pthread "$example" "$@" "$lib/libcelta_std.a" -o example
    ./example
done
