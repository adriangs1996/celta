#!/bin/sh
set -eu
celta=$1
dir=$3/tests/celta/internal
"$celta" cc -fcelta -Wall -Wextra -Werror -fsyntax-only "$dir/list.c"
"$celta" check "$dir/invalid.c" -Xclang -verify
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
grep -v wrong "$dir/invalid.c" >"$tmp/use.c"
"$celta" cc -fcelta "-I$dir" -Werror -Wno-celta-internal -fsyntax-only "$tmp/use.c"
if "$celta" cc -fcelta "-I$dir" -Werror=celta-internal -fsyntax-only "$tmp/use.c" 2>"$tmp/log"; then exit 1; fi
test "$(grep -c 'error:.*\[-Werror,-Wcelta-internal\]' "$tmp/log")" = 5
