#!/bin/sh
set -eu
celta=$1
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
mkdir 'ext inc'
echo 'typedef int Ext;' >'ext inc/type.h'
printf '#include <type.h>\nExt result = VALUE;\n' >'a file.c'
printf '%s\n' '-I"ext inc"' '-DVALUE=42' '-MD' '-MF' 'out.d' >'user flags'
for action in check compile emit-llvm; do
    "$celta" "$action" 'a file.c' '@user flags'
    grep -q type.h out.d
    mv out.d via-file
    "$celta" "$action" 'a file.c' -I'ext inc' -DVALUE=42 -MD -MF out.d
    cmp via-file out.d
    echo '-fcelta-bad-flag' >invalid
    for file in invalid missing; do
        status=0
        "$celta" "$action" 'a file.c' "@$file" 2>log || status=$?
        test "$status" = 1
        test -s log
    done
done
