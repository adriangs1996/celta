#!/bin/sh
# Prepara dist/celta-<versión>-<sistema>-<arquitectura>.tar.xz a partir de una instalación.
# Uso: sh packaging/archive.sh [prefijo]
set -eu
prefix=${1:-"$HOME/.local"}
source=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
version=$("$prefix/bin/celta" --version | cut -d' ' -f2)
system=$(uname -s | sed 's/Darwin/macos/; s/Linux/linux/')
if [ -f /etc/alpine-release ]; then system=alpine; fi
name="celta-$version-$system-$(uname -m)"
mkdir -p "$source/dist"
# Un prefijo compartido tiene más cosas.
cd "$prefix"
tar -cJf "$source/dist/$name.tar.xz" bin/celta libexec/celta-compiler libexec/celta-plan.so include/celta include/std lib/libcelta_* \
    lib/cmake/CELTA share/celta share/licenses/CELTA
echo "$source/dist/$name.tar.xz"
