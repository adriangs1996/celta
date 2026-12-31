#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cmake --install "$4" --prefix "$d/stage" >/dev/null
mv "$d/stage" "$d/moved prefix"
cd "$d"
celta="$d/moved prefix/bin/celta"
lib="$d/moved prefix/$5/libcelta_std.a"
dir=$3/tests/celta
cc=$2
case $(uname) in
    Darwin)
        mode=-bundle
        exports=-Wl,-exported_symbol,_render
        "$cc" -fsyntax-only "$dir/consumer/probe.m" ;;
    Linux)
        mode=-shared
        # musl también exporta _init y _fini si solo se ocultan las bibliotecas.
        echo '{ global: render; local: *; };' >panel.map
        exports=-Wl,--version-script=panel.map ;;
esac
"$cc" -std=c23 "$dir/consumer/host.c" -ldl -o host
if [ -n "${TELAR:-}" ]; then
    set -- "@$TELAR/modules/flags.txt" -include "$TELAR/modules/banned.h"
else
    set -- -Wall -Wextra -Wpedantic -Werror -Wmissing-prototypes -Wunsafe-buffer-usage
fi
"$celta" cc -fcelta -O2 -fPIC "$@" "$dir/consumer/module.c" "$lib" "$mode" "$exports" -o panel.so
./host ./panel.so
case $(uname) in
    Darwin)
        nm -gU panel.so >exports
        test "$(awk '{print $NF}' exports)" = _render
        otool -L panel.so >deps ;;
    Linux)
        nm -D --defined-only panel.so >exports
        test "$(awk '{print $NF}' exports)" = render
        readelf -d panel.so >deps ;;
esac
if grep -Ei 'clang|llvm|lib(stdc|c)\+\+|BlocksRuntime' deps; then exit 1; fi
echo 'int main(int argc, char **argv){return argv[argc]!=0;}' >bad.c
status=0
"$celta" cc -fcelta "$@" -fsyntax-only bad.c 2>log || status=$?
test "$status" = 1
grep 'unsafe buffer access' log
