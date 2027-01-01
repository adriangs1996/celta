#!/bin/sh
set -eu
celta=$1
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
reject() {
    status=0
    "$celta" "$@" 2>log || status=$?
    if [ "$status" != 1 ] || [ ! -s log ] || ! grep -qx original saved; then
        cat log >&2
        echo "unexpected result $status for $*" >&2
        exit 1
    fi
}
reject_usage() {
    status=0
    "$celta" "$@" 2>log || status=$?
    test "$status" = 2 && test -s log || {
        cat log >&2
        echo "unexpected usage result $status for $*" >&2
        exit 1
    }
}
echo original >saved
echo 'int n;' >good.c
echo 'int n = ;' >bad.c
"$celta" --help
"$celta" --version
reject_usage
reject_usage unknown-cmd good.c
reject_usage check
reject_usage lsp dir1 dir2
reject_usage batch extra
reject_usage batch -j0
reject_usage batch -jbad
reject build
reject test
reject_usage build --target
reject_usage test --release --release
reject_usage build --release .
reject_usage build -j0 .
reject_usage build -j1 -j2 .
reject_usage build --pch= .
reject_usage build --shared-native --shared-native .
reject_usage build --keep-thin=libparts.a .
reject_usage build --shared-native --keep-thin= .
reject_usage batch --shared-native
reject_usage build dir1 dir2
reject build .
for action in check compile emit-llvm; do
    reject "$action" good.c -fcelta-bad-flag -o saved
    reject "$action" missing.c -o saved
    reject "$action" bad.c -o saved
    reject "$action" good.c bad.c
    reject "$action" good.c -E
    if [ "$action" != check ]; then reject "$action" good.c -o missing/out; fi
    "$celta" "$action" good.c -Wall
done
printf '# comment\ncheck good.c -Wall\ncompile good.c -o batch_good.o\n' | "$celta" batch
test -s batch_good.o
status=0
printf 'check good.c\ncheck bad.c\n' | "$celta" batch 2>log || status=$?
test "$status" = 1 && test -s log

# Independent jobs report completion in any order, including failures.
status=0
printf '%s\n' '# ignored' '' 'cc -fcelta -c good.c -o first.o' 'cc -c bad.c -o bad.o' \
    'cc -c -flto=thin -MD -MF second.d good.c -o second.o' 'cc good.c -o saved' \
    'cc -c good.c -o -' 'cc -c -fsyntax-only good.c' | "$celta" batch -j2 >finished 2>log || status=$?
test "$status" = 1
test -s log
test -s first.o
test -s second.o
grep -q good.c second.d
test ! -e bad.o
grep -qx original saved
printf '1 0\n2 1\n3 0\n4 1\n5 1\n6 1\n' >expected
sort finished | cmp - expected
