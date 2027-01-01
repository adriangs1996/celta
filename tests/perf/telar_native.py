"""Interleave full native builds of the same Telar tree with empty project and compiler caches."""
import argparse
import csv
import hashlib
import itertools
import json
import os
from pathlib import Path
import platform
import shutil
import statistics
import subprocess

from telar import checkout, timed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--before", type=Path, required=True, help="previous celta executable")
    parser.add_argument("--recipe", type=Path, required=True, help="previous build.c and tools/native/")
    parser.add_argument("--control", type=Path, help="new compiler without host PGO")
    parser.add_argument("--pairs", type=int, default=7)
    args = parser.parse_args()
    src = Path(os.environ["TELAR"]).resolve()
    work = args.output.resolve()
    if args.pairs < 1 or work.is_relative_to(src):
        parser.error("use positive --pairs and a new folder outside TELAR")
    compilers = {"before": args.before.resolve(), "native": Path(os.environ["CELTA"]).resolve()}
    if args.control:
        compilers["control"] = args.control.resolve()
    work.mkdir(parents=True)
    tree, env = checkout(src, work, compilers["native"])
    files = ("build.c", "tools/native/sdk.h", "tools/native/modules.h")
    meta = dict(machine=platform.platform(), workers=8, compiler=str(compilers["native"]), versions={})
    for key, exe in compilers.items():
        binary = exe.parents[1] / "libexec/celta-compiler"
        plan = binary.with_name("celta-plan.so")
        meta["versions"][key] = dict(path=str(exe), sha256=hashlib.sha256(binary.read_bytes()).hexdigest(),
                                     plan_sha256=hashlib.sha256(plan.read_bytes()).hexdigest(),
                                     version=subprocess.check_output([exe, "--version"], text=True).strip())
        for file in files:
            dest = work / key / file
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2((args.recipe if key == "before" else src) / file, dest)
    (work / "host.json").write_text(json.dumps(meta, indent=2))
    orders = list(itertools.permutations(compilers))
    with (work / "samples.csv").open("w") as stream:
        out = csv.DictWriter(stream, fieldnames="pair method seconds cpu rss cli gui bytes".split())
        out.writeheader()
        differences = []
        for i in range(args.pairs):
            seconds = {}
            for key in orders[i % len(orders)]:
                exe = compilers[key]
                sample = work / f"{i}-{key}"
                sample.mkdir()
                for file in files:
                    shutil.copy2(work / key / file, tree / file)
                build = tree / "out/celta-release"
                settings = dict(env, CELTA_PREFIX=str(exe.parents[1]), CELTA_CACHE_DIR=str(sample / "cache"))
                assert not build.exists() and not (sample / "cache").exists()
                metrics = timed([exe, "build", "--release", "-j8"], settings, sample / "build.log", tree)
                log = (sample / "build.log").read_text()
                assert metrics["cli"] and metrics["gui"] and ", 0 cached," in log
                if key != "before":
                    assert "unable to create ThinLTO cache directory" not in log
                metrics["bytes"] = sum(p.stat().st_size for p in build.rglob("*") if p.is_file())
                seconds[key] = metrics["seconds"]
                row = dict(pair=i, method=key, **metrics)
                out.writerow(row)
                stream.flush()
                print(row, flush=True)
                build.rename(sample / "release")
            differences.append(seconds["before"] - seconds["native"])
        print("median paired saving (s)", statistics.median(differences))
    for file in files:
        shutil.copy2(work / "native" / file, tree / file)


if __name__ == "__main__":
    main()
