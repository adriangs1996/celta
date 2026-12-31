#!/bin/sh
# Reúne el plugin en una carpeta que se instala sin el resto del repositorio.
# Uso: editors/neovim/export.sh carpeta
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
grammar="$here/../tree-sitter-celta"
out=${1:?Indica la carpeta de destino}
mkdir -p "$out/queries" "$out/src"
rm -rf "$out/lua" "$out/ftplugin" "$out/queries/celta" "$out/src/tree_sitter"
cp -R "$here/lua" "$here/ftplugin" "$here/build.lua" "$here/README.md" "$out/"
cp -R "$grammar/queries" "$out/queries/celta"
cp -R "$grammar/src/tree_sitter" "$grammar/src/parser.c" "$out/src/"
cp "$grammar/LICENSE" "$out/"
echo /parser/ >"$out/.gitignore"
