#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cmake --install "$4" --prefix "$d/stage" >/dev/null
mv "$d/stage" "$d/sdk"
export CELTA_CACHE_DIR="$d/cache" PYTHONDONTWRITEBYTECODE=1
mkdir "$d/session" "$d/project" "$d/cases"
python3 "$3/tests/celta/editor/session.py" "$d/sdk/bin/celta" "$d/session" "$3"
python3 "$3/tests/celta/editor/project.py" "$d/sdk/bin/celta" "$d/project"
python3 "$3/tests/celta/editor/cases.py" "$d/sdk/bin/celta" "$d/cases"
sh "$3/editors/check.sh" "$d/sdk/bin/celta" "$d/sdk/$5/celta/neovim"
