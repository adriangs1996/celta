#!/bin/sh
set -eu
celta=$1
cc=$2
src=$3
if [ "$#" = 3 ]; then
    for test in driver verify panel identity span duplex separate namespaces ir; do
        sh "$0" "$@" "$test"
    done
    exit 0
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
case "$4" in
    driver)
        "$celta" --version | grep -E '^Celta [0-9]+[.][0-9]+[.][0-9]+ '
        "$celta" check "$src/examples/panel.c"
        echo 'int n; // expected-error {{missing}}' >wrong.c
        status=0
        "$celta" check wrong.c -Xclang -verify 2>log || status=$?
        test "$status" = 1
        grep -q 'expected but not seen' log ;;
    verify)
        "$celta" check "$src/tests/celta/invalid.c" -Xclang -verify -Xclang -verify-ignore-unexpected=note ;;
    panel|identity|span|duplex|separate)
        dir=tests/celta
        if [ "$4" = panel ]; then dir=examples; fi
        "$celta" compile "$src/$dir/$4.c" -O2 -Werror -o client.o
        "$celta" cc client.o "$CELTA_STD" -o client
        ./client ;;
    namespaces)
        for unit in ns_provider ns_client; do
            "$celta" compile "$src/tests/celta/$unit.c" -o "$unit.o"
        done
        "$cc" ns_provider.o ns_client.o -o namespaces
        ./namespaces ;;
    ir)
        "$celta" emit-llvm "$src/examples/panel.c" -O0 -o panel.ll
        grep -q 'call .*celta_write_' panel.ll
        test "$(grep -c '^define internal .*celta[.]ns[.]5_panel_send_' panel.ll)" = 1
        if grep -E 'call .*%[0-9]+\(|_Block_|_NSConcrete|__cxa_' panel.ll; then exit 1; fi
        cp "$src/tests/celta/methods/concrete.c" methods.c
        "$celta" emit-llvm methods.c -O0 -o arrow.ll
        "$celta" format methods.c
        grep -Fq 'self.value' methods.c
        "$celta" emit-llvm methods.c -O0 -o dot.ll
        cmp arrow.ll dot.ll ;;
    *) exit 2 ;;
esac
