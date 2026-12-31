#!/bin/sh
# Ejecutar desde la raíz con el SDK en PATH y un directorio de trabajo nuevo.
set -eu
d=${1:?Indica un directorio temporal absoluto}
case "$d" in /*) ;; *) exit 2 ;; esac
celta=${CELTA:-"$PWD/build/celta/bin/celta"}
test -x "$celta" || { echo "Indica CELTA con la ruta absoluta de celta" >&2; exit 1; }
check_production() {
    nm "$@" >"$d/production-symbols"
    if grep -E 'Tracking|Failing|Interrupting|__asan|__tsan|__ubsan|__llvm_profile' "$d/production-symbols"; then
        exit 1
    fi
}
client() {
    build="$d/$1"
    shift
    cmake -S tests/consumer -B "$build" -DCMAKE_BUILD_TYPE=Release \
        -DTELAR_MODULES="${TELAR_MODULES:-}" "-DCMAKE_C_COMPILER=$celta;cc" \
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON "$@"
    cmake --build "$build" --parallel 3
    ctest --test-dir "$build" --output-on-failure --no-tests=error
    if grep -E 'fblocks|fplugin' "$build/compile_commands.json"; then exit 1; fi
    grep -q 'fcelta' "$build/compile_commands.json"
    if grep -q '^EXPECT_TESTING:[^=]*=OFF$' "$build/CMakeCache.txt"; then
        check_production "$build/heap" "$build/libpanel.so"
    fi
    case $(uname) in
        Darwin)
            xcrun dyld_info -exports "$build/libpanel.so" >"$build/exports"
            symbols=$(awk '$1 ~ /^0x/ {print $2}' "$build/exports")
            expected=_celta_capture ;;
        Linux)
            nm -D --defined-only "$build/libpanel.so" >"$build/exports"
            symbols=$(awk '{print $NF}' "$build/exports")
            expected=celta_capture ;;
    esac
    if [ "$symbols" != "$expected" ]; then
        cat "$build/exports" >&2
        exit 1
    fi
    for target in "$build"/libpanel.* "$build"/effects "$build"/worker; do
        case $(uname) in
            Darwin) otool -L "$target" ;;
            Linux) readelf -d "$target" ;;
        esac >"$build/deps"
        nm -u "$target" >"$build/imports"
        if grep -E '_Block_|_NSConcrete' "$build/imports"; then exit 1; fi
        if grep -Ei 'BlocksRuntime|libLLVM|libclang|cdelta-clang|libasan|libtsan' "$build/deps"; then
            exit 1
        fi
    done
}
for mode in ON OFF; do
    CELTA_BUILD_DIR="$d/build" ./install.sh "$d/stage" -DBUILD_TESTING=ON \
        -DCELTA_BUILD_TESTING="$mode" -DCELTA_BUILD_EXAMPLES=OFF \
        "-DCMAKE_C_COMPILER=$celta;cc"
    mv "$d/stage" "$d/pkg-$mode"
    pkg="$d/pkg-$mode"
    test ! -e "$pkg/lib/cmake/CDELTA"
    for header in include/std/*.h; do
        if [ "$mode" = OFF ] && [ "$header" = include/std/testing.h ]; then
            test ! -e "$pkg/$header"
        else
            cmp "$header" "$pkg/$header"
        fi
    done
    test ! -e "$pkg/include/cdelta"
    nm -g "$pkg/lib/libcelta_std.a" >"$d/symbols"
    if grep -E '_NSConcrete|_Block_|[ _]celta_' "$d/symbols"; then exit 1; fi
    if [ "$mode" = ON ]; then
        test -f "$pkg/lib/libcelta_testing.a"
    else
        test ! -e "$pkg/lib/libcelta_testing.a"
        check_production "$pkg/lib/libcelta_std.a"
    fi
    for header in "$pkg"/include/std/*.h; do
        echo "#include \"$header\"" >"$d/header.c"
        "$celta" check "$d/header.c" -fno-blocks -Werror
    done
    client "installed-$mode" -DCELTA_DIR="$pkg/lib/cmake/CELTA" -DEXPECT_TESTING="$mode"
done

# std solo sirve a Celta, y CMake lo dice.
if cmake -S tests/consumer -B "$d/c23-client" \
    -DCELTA_DIR="$d/pkg-ON/lib/cmake/CELTA" >"$d/c23.log" 2>&1; then
    exit 1
fi
grep -q 'std está escrita en Celta' "$d/c23.log"

# Simula la instalación sobre otra revisión sin tocar un prefijo real.
previous=$(mktemp -d "$d/previous.XXXXXX")
for old in lib/cmake/CDELTA/CDELTAConfig.cmake include/cdelta/vector.h include/std/testing.h lib/libcelta_testing.a; do
    dest="$previous/$old"
    mkdir -p "$(dirname "$dest")"
    echo previous >"$dest"
    echo client >"$previous/other"
    if cmake --install "$d/build" --prefix "$previous" >"$d/upgrade.log" 2>&1; then
        exit 1
    fi
    grep -q 'Celta: prefijo incompatible' "$d/upgrade.log"
    test "$(cat "$dest")" = previous
    test "$(cat "$previous/other")" = client
    test ! -e "$previous/lib/cmake/CELTA/CELTAConfig.cmake"
    rm -r "${previous:?}/${old%%/*}"
done
cmake --install "$d/build" --prefix "$previous"
test "$(cat "$previous/other")" = client
client embedded -DCELTA_SOURCE_DIR="$PWD" -DEXPECT_TESTING=OFF
