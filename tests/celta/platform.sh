#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
test "$("$1" cc -dumpmachine)" = "$("$2" -dumpmachine)"
"$1" cc -fcelta "$3/examples/panel.c" "$CELTA_STD" -o panel
./panel
"$1" cc -fcelta "$3/tests/celta/ns_provider.c" "$3/tests/celta/ns_client.c" -o names
./names
