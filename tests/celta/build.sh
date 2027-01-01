#!/bin/sh
set -eu
celta=$1
ninja=$(command -v ninja) || exit 77
"$ninja" -t list 2>&1 | grep -q compdb-targets || exit 77
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
root=$(pwd -P)
echo '#define VALUE 10' >shared.h
for n in 1 2 3 4; do
    echo "int f$n(void) { return VALUE; }" >"file $n.c"
done
echo 'int f1(void), f2(void), f3(void), f4(void);
int main(void) { return f1() + f2() + f3() + f4() != 40; }' >main.c
cat >CMakeLists.txt <<'EOF'
cmake_minimum_required(VERSION 3.21)
project(example LANGUAGES C)
add_library(parts STATIC "file 1.c" "file 2.c" "file 3.c" "file 4.c")
target_compile_options(parts PRIVATE -fcelta -include "${CMAKE_CURRENT_SOURCE_DIR}/shared.h")
add_executable(example main.c)
target_link_libraries(example PRIVATE parts)
EOF
cmake -G Ninja -B 'fresh tree' -DCMAKE_C_COMPILER="$celta;cc" -DCMAKE_BUILD_TYPE=Release
"$celta" build -j2 --pch="$root/shared.h" 'fresh tree' >log
grep -q '5 compilations, 1 precompiled headers, 1 links' log
'./fresh tree/example'
if "$celta" build 'fresh tree' 2>log; then exit 1; fi
grep -q 'expected a new output' log
'./fresh tree/example'

printf 'CMAKE_C_COMPILER:STRING=%s\nCMAKE_MAKE_PROGRAM:FILEPATH=%s\n' "$celta" "$ninja" >CMakeCache.txt
cat >build.ninja <<'EOF'
rule generate
  command = cp $in first && cp first second
rule consume
  command = cmp first second && cp second $out
build first second: generate shared.h
build alias: phony second
build result: consume main.c || alias
build all: phony result
EOF
"$celta" build -j2 .
cmp shared.h result
cat >build.ninja <<'EOF'
rule fail
  command = false
rule consume
  command = touch $out
build failed: fail main.c
build forbidden: consume failed
build all: phony forbidden
EOF
if "$celta" build . 2>log; then exit 1; fi
grep -q 'build failed for failed' log
test ! -e forbidden

cat >build.ninja <<'EOF'
rule copy
  command = cp $in $out
build x: copy y
build y: copy x
build all: phony x
EOF
if "$celta" build -j1 . 2>log; then exit 1; fi
test -s log
test ! -e x
test ! -e y
