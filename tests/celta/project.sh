#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cmake --install "$4" --prefix "$d/stage" >/dev/null
mv "$d/stage" "$d/my prefix"
pkg="$d/my prefix"
celta="$pkg/bin/celta"
sdk="$(dirname "$(dirname "$2")")"
source="$3"
# Una instalación completa trae su compilador.
unset CELTA_LLVM_ROOT SDKROOT || true
test -e "$pkg/share/celta/llvm" || ln -s "$sdk" "$pkg/share/celta/llvm"
export CELTA_PREFIX="$pkg"
PATH="$(dirname "$(command -v cmake)"):$(dirname "$(command -v "${CMAKE_MAKE_PROGRAM:-make}")"):/usr/bin:/bin"
export PATH
unset CC CXX CMAKE_GENERATOR || true

# Un proyecto nuevo compila sin tocar nada.
cd "$d"
"$celta" init "new app" >log
cd "new app"
"$celta" format --check src/main.c
"$celta" check src/main.c
mv "$pkg/libexec/celta-plan.so" "$d/engine"
"$celta" cc -fcelta src/main.c "$pkg"/lib*/libcelta_std.a -o alone
./alone >/dev/null
if "$celta" build --release; then exit 1; fi
mv "$d/engine" "$pkg/libexec/celta-plan.so"
test ! -e CMakeLists.txt
"$celta" build --release -j2
./out/celta-release/new_app | grep -q 4
"$celta" build --release -j2 | grep -q '0 actions'
"$celta" lsp --where . | grep -q 'out/celta-release'
# Continúa la prueba con un proyecto de la plantilla anterior.
sed -e 's/@NAME@/new_app/g' -e 's/@VERSION@/0.1/g' "$source/cmake/init/CMakeLists.txt" >CMakeLists.txt
"$celta" init >/dev/null
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCELTA_INDEX=ON >/dev/null
CELTA_CACHE_DIR="$d/cache" cmake --build build --parallel 2 >/dev/null
./build/new_app | grep -q 4
grep -q -- -flto=thin compile_commands.json
# En Linux la función queda en el programa aunque nadie la llame.
if [ "$(uname -s)" = Darwin ] && nm build/new_app | grep 'std_.*at'; then exit 1; fi
grep -q -- '-fcelta -fcelta-index' compile_commands.json
ls "$d"/cache/index/llvmcache-* >/dev/null
test -f .claude/skills/celta/SKILL.md
# Configurar otra vez conserva el árbol.
cmake -S . -B build >/dev/null
cmake --build build | grep -q 'Built target\|no work'

# Otro celta en la misma ruta vuelve a compilar.
cmake --build build >log
if grep -q 'Building C' log; then exit 1; fi
sleep 1
touch "$pkg"/libexec/celta-compiler
cmake --build build >log
grep -q 'Building C' log

# Una versión que Celta no cumple se dice al configurar.
sed 's/CELTA 0[.0-9]* REQ/CELTA 9.0 REQ/' CMakeLists.txt >other && mv CMakeLists.txt kept && mv other CMakeLists.txt
if cmake -S . -B wrong >log 2>&1; then exit 1; fi
version=$("$celta" --version | cut -d' ' -f2)
grep -Fq "version: $version" log
mv kept CMakeLists.txt

# Lo que es de la persona se conserva, y lo de Celta cambia solo si se pide.
echo '// mine' >>src/main.c
echo '# mine' >>cmake/celta.cmake
"$celta" init >log
grep -q 'cmake/celta.cmake' log
grep -q mine cmake/celta.cmake
"$celta" init --update >log
grep -q mine src/main.c
if grep -q mine cmake/celta.cmake; then exit 1; fi

# Un proyecto con C, C++ y Objective-C adopta Celta en un objetivo.
mkdir -p "$d/mixed/.claude/skills/other"
cp "$source"/tests/celta/project/* "$d/mixed/"
cd "$d/mixed"
echo 'project(mixed C)' >CMakeLists.txt
"$celta" init >log
test "$(cat CMakeLists.txt)" = 'project(mixed C)'
grep -q 'include(cmake/celta.cmake)' log
test -f .claude/skills/celta/SKILL.md
test -d .claude/skills/other
cp "$source/tests/celta/project/CMakeLists.txt" .
if cmake -S . -B late -DLATE=ON >log 2>&1; then exit 1; fi
grep -q 'antes de project' log
for llvm in "" "$sdk"; do
    rm -rf build
    # También con un SDK aparte, como hace un proyecto que lo fija.
    if [ -n "$llvm" ]; then mv "$pkg/share/celta/llvm" "$d/llvm"; fi
    cmake -S . -B build -DADOPT=ON -DCELTA_LLVM_ROOT="$llvm" >/dev/null
    env -u CELTA_LLVM_ROOT cmake --build build --parallel 2 >log 2>&1 || { cat log; exit 1; }
    ./build/app
    if [ "$(uname -s)" = Darwin ]; then ./build/desktop; fi
    grep '"command".*library.c' build/compile_commands.json | grep -q -- -fcelta
    if grep '"command".*plain.c' build/compile_commands.json | grep -- -fcelta; then exit 1; fi
done
mv "$d/llvm" "$pkg/share/celta/llvm"

# Con ASan o TSan, std también va instrumentada: el error está dentro de ella.
if ls "$pkg"/lib*/libcelta_std.thread.a >/dev/null 2>&1; then
    "$celta" init "$d/checked" >/dev/null
    sed -e 's/@NAME@/checked/g' -e 's/@VERSION@/0.1/g' "$source/cmake/init/CMakeLists.txt" >"$d/checked/CMakeLists.txt"
    "$celta" init "$d/checked" >/dev/null
    cp "$source/tests/celta/project/sanitized.c" "$d/checked/src/main.c"
    cd "$d/checked"
    export ASAN_SYMBOLIZER_PATH="$sdk/bin/llvm-symbolizer"
    export TSAN_OPTIONS="external_symbolizer_path=$ASAN_SYMBOLIZER_PATH"
    for sanitizer in address thread; do
        cmake -S . -B $sanitizer "-DCMAKE_C_FLAGS=-fsanitize=$sanitizer -g" >/dev/null
        cmake --build $sanitizer --parallel 2 >/dev/null
        status=0
        ./$sanitizer/checked $sanitizer >log 2>&1 || status=$?
        echo "$sanitizer: exit $status"
        cat log
        test "$status" != 0
        case $sanitizer in
            address) grep -q 'heap-use-after-free' log ;;
            thread) grep -q 'data race' log ;;
        esac
        grep -q parse_uint log
        # Sin el error no hay ningún aviso.
        ./$sanitizer/checked
    done
fi
