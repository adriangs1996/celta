"""Paired clean Release builds on macOS. TELAR and CELTA identify the checkout and installed SDK."""
import argparse
import csv
import json
import os
import platform
import re
import shutil
import statistics
import subprocess
import time
from pathlib import Path


def timed(command, env, log, tree):
    start = time.monotonic()
    with log.open("w") as stream:
        result = subprocess.run(["/usr/bin/time", "-lp", *command], cwd=tree, env=env,
                                stdout=stream, stderr=subprocess.STDOUT)
    seconds = time.monotonic() - start
    text = log.read_text()
    if result.returncode:
        raise RuntimeError(f"{log}\n{text[-1600:]}")

    def get(pattern):
        found = re.search(pattern, text, re.MULTILINE)
        return float(found[1]) if found else None

    return dict(seconds=round(seconds, 4), cpu=round(get(r"^user ([\d.]+)") + get(r"^sys ([\d.]+)"), 3),
                rss=int(get(r"^\s*(\d+) +maximum resident")), cli=get(r"^([\d.]+) s .*src/runtime/telar$"),
                gui=get(r"^([\d.]+) s .*whole/bin/telar-gui$"))


def checkout(src, work, exe):
    tree = work / "telar"
    shutil.copytree(src, tree, symlinks=True, ignore=shutil.ignore_patterns(
        ".git", ".dev", ".toolchain", "out", ".dependencies-cache", "compile_commands.json", "__pycache__", "node_modules"))
    for name in (".toolchain", ".dependencies-cache"):
        (tree / name).symlink_to((src / name).resolve())
    env = dict(os.environ, CELTA_PREFIX=str(exe.parents[1]))
    for key in ("CELTA_BUILD_TRACE", "SDKROOT", "MACOSX_DEPLOYMENT_TARGET", "CELTA_LLVM_ROOT"):
        env.pop(key, None)
    return tree, env


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--pairs", type=int, default=7)
    options = parser.parse_args()
    if options.pairs < 1:
        parser.error("--pairs must be positive")
    src = Path(os.environ["TELAR"]).resolve()
    exe = Path(os.environ["CELTA"]).resolve()
    work = options.output.resolve()
    if work.is_relative_to(src):
        parser.error("output must be outside TELAR")
    work.mkdir(parents=True)
    tree, env = checkout(src, work, exe)
    meta = dict(machine=platform.platform(), workers=8, compiler=str(exe),
                version=subprocess.check_output([exe, "--version"], text=True).strip())
    (work / "host.json").write_text(json.dumps(meta, indent=2))
    with (work / "samples.csv").open("w") as stream:
        out = csv.DictWriter(stream, fieldnames="pair method setup seconds cpu rss cli gui bytes".split())
        out.writeheader()
        differences = []
        for i in range(options.pairs):
            seconds = {}
            for method in (["adapter", "native"] if i % 2 == 0 else ["native", "adapter"]):
                sample = work / f"{i}-{method}"
                sample.mkdir()
                settings = dict(env, CELTA_CACHE_DIR=str(sample / "cache"))
                setup = 0
                if method == "adapter":
                    build = sample / "release"
                    settings.pop("TELAR_DEPENDENCIES_DIR", None)
                    settings["PATH"] = f"{tree}/.toolchain/bin:" + settings["PATH"]
                    cfg = ["cmake", "--preset", "release", "-B", build,
                           f"-DCELTA_PREFIX={env['CELTA_PREFIX']}", "-DTELAR_THIN_LTO=ON"]
                    setup = timed(cfg, dict(settings, CELTA_CACHE_DIR=str(sample / "setup")),
                                  sample / "config.log", tree)["seconds"]
                    args = [f"--pch={tree}/modules/banned.h", "--shared-native",
                            "--keep-thin=modules/base/memory/libmemory.a", build]
                else:
                    build = tree / "out/celta-release"
                    args = ["--release"]
                assert not (build / "src/runtime/telar").exists()
                metrics = timed([exe, "build", "-j8", *args], settings, sample / "build.log", tree)
                assert metrics["cli"] and metrics["gui"]
                metrics["bytes"] = sum(p.stat().st_size for p in build.rglob("*") if p.is_file())
                seconds[method] = metrics["seconds"]
                row = dict(pair=i, method=method, setup=setup, **metrics)
                print(row, flush=True)
                out.writerow(row)
                stream.flush()
                if method == "native":
                    build.rename(sample / "release")
            differences.append(seconds["adapter"] - seconds["native"])
        print("median paired saving (s)", statistics.median(differences))


if __name__ == "__main__":
    main()
