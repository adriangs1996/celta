#!/bin/sh
set -eu

# Uso: ./install.sh [prefijo] [opciones de configuración de CMake...]
source_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
build_dir=${CELTA_BUILD_DIR:-"$source_dir/build/install"}
config=${CMAKE_BUILD_TYPE:-Release}

case ${1:-} in
    -h|--help)
        echo 'Uso: ./install.sh [prefijo] [opciones de configuración de CMake...]'
        echo 'Por defecto se instala en $HOME/.local y se ejecutan las pruebas.'
        exit 0 ;;
    ""|-*) prefix=${HOME}/.local ;;
    *) prefix=$1; shift ;;
esac

cmake -S "$source_dir" -B "$build_dir" \
    -DCMAKE_BUILD_TYPE="$config" -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DCELTA_SANITIZERS=OFF -DCELTA_THREAD_SANITIZER=OFF -DCELTA_BUNDLE_SDK=ON "$@"
# Sin un número, Make lanza todas las compilaciones a la vez y agota la memoria.
cmake --build "$build_dir" --config "$config" \
    --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN)}"
if grep -Eiq '^BUILD_TESTING:BOOL=(ON|TRUE|YES|Y|1)$' "$build_dir/CMakeCache.txt"; then
    ctest --test-dir "$build_dir" -C "$config" --output-on-failure --no-tests=error
fi
cmake --install "$build_dir" --config "$config"
