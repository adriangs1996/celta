#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
celta=${1:-}
cc=${CC:-cc}
grammar="$root/editors/tree-sitter-celta"
plugin=${2:-"$root/editors/neovim"}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if [ -n "${2:-}" ]; then
  test -f "$plugin/parser/celta.so"
  test -f "$plugin/lua/celta/init.lua"
  for query in "$grammar"/queries/*.scm; do
    cmp "$query" "$plugin/queries/celta/${query##*/}"
  done
else
  # The plugin as it is published, without the rest of the sources.
  plugin="$tmp/celta.nvim"
  "$root/editors/neovim/export.sh" "$plugin"
  mkdir "$plugin/parser"
  "$cc" -shared -fPIC -O2 -I"$plugin/src" "$plugin/src/parser.c" -o "$plugin/parser/celta.so"
  export CELTA_PARSER="$plugin/parser/celta.so"
fi

ts=""
if [ -x "$grammar/node_modules/tree-sitter-cli/tree-sitter" ]; then
  ts="$grammar/node_modules/tree-sitter-cli/tree-sitter"
elif command -v tree-sitter >/dev/null 2>&1; then
  ts=$(command -v tree-sitter)
fi
if [ -n "$ts" ]; then
  (cd "$grammar" && "$ts" test)
else
  echo "Tree-sitter CLI unavailable, skipping corpus"
fi

if command -v nvim >/dev/null 2>&1; then
  CELTA_ROOT="$root" CELTA_PLUGIN="$plugin" CELTA_BIN="$celta" CELTA_TMP="$tmp" \
    nvim --headless -u NONE -i NONE -l "$root/editors/check.lua"
else
  echo "Neovim unavailable, skipping editor session"
fi
