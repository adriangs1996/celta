#!/bin/sh
set -eu
celta=$1
cc=$2
dir=$3/tests/celta
shift 3
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
for file in "$@"; do
    case "$file" in
        */invalid*.c)
            "$celta" check "$dir/$file" -ferror-limit=0 -Xclang -verify -Xclang -verify-ignore-unexpected=note ;;
        *)
            for opt in -O0 -O2; do
                "$celta" compile "$dir/$file" "$opt" -Werror -o client.o
                "$celta" cc client.o "$CELTA_STD" -o client
                ./client
            done ;;
    esac
done
