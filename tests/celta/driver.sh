#!/bin/sh
set -eu
celta=$1
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
reject() {
    status=0
    "$celta" "$@" 2>log || status=$?
    test "$status" = 1 && test -s log && grep -qx original saved || {
        cat log >&2
        echo "unexpected result $status for $*" >&2
        exit 1
    }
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
