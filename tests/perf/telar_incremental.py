"""Measure changes in a private copy. Never edit the user's worktree or dependencies."""
from collections import Counter
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from telar import checkout


def measure(src, compiler, folder):
    tree, env = checkout(src, folder, compiler)
    env.update(CELTA_BUILD_TRACE="1", CELTA_CACHE_DIR=str(folder / "cache"))
    build = tree / "out/celta-release"
    header = build / "generated/fingerprint.h"

    def run(name, target=None):
        args = [compiler, "build", "--release", "-j8"]
        if target:
            args += ["--target", target]
        start = time.monotonic()
        subprocess.run(args, cwd=tree, env=env, stdout=subprocess.PIPE, text=True, check=True)
        elapsed = time.monotonic() - start
        trace = json.loads((build / ".celta/trace.json").read_text())
        stats = Counter(t["kind"] for t in trace["events"] if t["reason"] != "cached")
        print(name, round(elapsed, 3), round(trace["setup"], 3),
              *(stats[k] for k in (2, 3, 0, 1)), flush=True)
        return stats

    print("sample elapsed setup compile archive link tools")
    for item in ("telar", "telar-gateway", "telar-runtime"):
        run(item, item)
        assert not (build / "modules/desktop/app/whole/bin/telar-gui").exists()
    run("complete")
    for _ in range(5):
        assert not run("noop")
    for name, file in (("unity", "modules/base/git/src/id.c"),
                       ("source", "modules/base/json/src/read.c"),
                       ("private", "modules/base/json/src/json_internal.h"),
                       ("public", "modules/base/json/include/telar/json.h"),
                       ("configuration", "build.c")):
        path = tree / file
        with path.open("a") as stream:
            stream.write("\n// incremental measurement\n")
        stats = run(name)
        assert not stats if name == "configuration" else stats[2] > 0
        if name == "unity":
            assert stats[2] == 1, stats
    before = header.read_bytes()
    extra = tree / "modules/contract/protocol/src/extra.c"
    extra.write_text("enum { extra = 1 };\n")
    assert run("added", "frames")[1] == 1
    added = header.read_bytes()
    extra.write_text("enum { extra = 2 };\n")
    assert run("edited", "frames")[1] == 1
    assert len({added, before, header.read_bytes()}) == 3
    extra.unlink()
    assert run("removed", "frames")[1] == 1 and header.read_bytes() == before
    files = json.loads((build / "products.json").read_text())["targets"]
    fingerprint = next(row for row in files if row["name"] == "fingerprint")
    subprocess.run(["python3", "-B", "modules/contract/frames/tests/fingerprint.py",
                    *(tree / path for path in fingerprint["inputs"][1:])], cwd=tree, check=True)
    if sys.platform == "darwin":
        cache = build / "thinlto-cache"
        assert any(cache.iterdir())
        cache.rename(folder / "external")
        cache.symlink_to(folder / "external")
        bad = subprocess.run([compiler, "build", "--release", "--target", "telar"], cwd=tree, env=env,
                             text=True, capture_output=True)
        assert bad.returncode and str(cache) in bad.stderr, bad.stderr


if __name__ == "__main__":
    src = Path(os.environ["TELAR"]).resolve()
    with tempfile.TemporaryDirectory() as work:
        measure(src, Path(os.environ["CELTA"]).resolve(), Path(work).resolve())
