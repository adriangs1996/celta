#!/bin/sh
set -eu
celta=$1
bin=$(dirname "$2")
src=$3/tests/celta/futures
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
"$celta" cc -fcelta -Werror -fprofile-instr-generate -fcoverage-mapping \
    "$src/coverage.c" "$CELTA_STD" -o coverage
LLVM_PROFILE_FILE=coverage.profraw ./coverage
"$bin/llvm-profdata" merge coverage.profraw -o coverage.profdata
"$bin/llvm-cov" show coverage -instr-profile=coverage.profdata "$src/coverage.c" >lines
# Los futuros no quitan a la cobertura el aviso con el que descarta los comentarios.
grep -Eq '^ +[0-9]+\| +\| +// Un comentario' lines || { cat lines; exit 1; }
grep -Eq '^ +[0-9]+\| +1\| +return x \* 3;' lines || { cat lines; exit 1; }
