"""Run from the root with TELAR, CELTA, CELTA_STD, CC and GCC set to the toolchain under test."""
import os
import shlex
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

training = sys.argv[1:] == ["--train"]
if sys.argv[1:] and not training:
    raise SystemExit("usage: python3 tests/perf/compile.py [--train]")


def elapsed(command, cwd, env):
    start = time.perf_counter()
    subprocess.run(command, cwd=cwd, env=env, check=True, stdout=subprocess.DEVNULL)
    return (time.perf_counter() - start) * 1000


def parallel(directory, compiler, files, iteration):
    build = directory / f"ninja-{iteration}"
    build.mkdir(exist_ok=True)
    objects = [f"{build.name}/{src}.o" for src in files]
    rules = [f"cc = {shlex.quote(compiler)} -std=c23 -O3",
             "rule cc", "  command = $cc -MMD -MF $out.d -c $in -o $out",
             "  depfile = $out.d", "rule link", "  command = $cc $in -lm -o $out"]
    rules.extend(f"build {obj}: cc {src}" for src, obj in zip(files, objects))
    rules.append("build app: link " + " ".join(objects))
    (directory / "build.ninja").write_text("\n".join(rules) + "\n")
    return ["ninja", "-j", str(os.cpu_count()), "app"]


def measure(project, directory, compilers, args, edits, run, parallel_files=None):
    if training:
        command = compilers["Celta"] + ["-std=c23", "-O3", *args, "-o", "app"]
        elapsed(command, directory, os.environ)
        elapsed(run, directory, os.environ)
        return
    samples = {name: [] for name in compilers}
    if parallel_files:
        for name in ("Clang", "GCC"):
            samples[name + "+Ninja"] = []
    for iteration in range(3):
        for name in (list(samples)[iteration:] + list(samples)[:iteration]):
            env = dict(os.environ, CELTA_CACHE_DIR=str(directory / f"cache-{name}-{iteration}"))
            if name.endswith("+Ninja"):
                compiler = compilers[name.split("+")[0]][0]
                cmd = parallel(directory, compiler, parallel_files, f"{name}-{iteration}")
            else:
                cmd = compilers[name] + ["-std=c23", "-O3", *args, "-o", "app"]
            (directory / "app").unlink(missing_ok=True)
            row = [elapsed(cmd, directory, env)]
            row.append(statistics.median(elapsed(run, directory, env) for _ in range(3)))
            row.append(elapsed(cmd, directory, env))
            originals = {}
            try:
                for file, before, after in edits:
                    path = directory / file
                    source = originals[path] = path.read_text()
                    assert source.count(before) == 1
                    path.write_text(source.replace(before, after))
                    row.append(elapsed(cmd, directory, env))
                    elapsed(run, directory, env)
                    if file == "fake_view_process.c":
                        assert after.encode() in (directory / "app").read_bytes()
                    if file == "lmathlib.c":
                        elapsed(["./app", "-e", "assert(math.absolute(-1)==1 and not math.abs)"],
                                directory, env)
                    if file == "lua.h":
                        version = subprocess.check_output(["./app", "-v"], cwd=directory)
                        assert b"   Copyright" in version
            finally:
                for path, source in originals.items():
                    path.write_text(source)
            samples[name].append(row)
    labels = ["clean", "run", "unchanged", "source edit", "header edit"]
    print(project, "ms ·", ", ".join(labels[:3 + len(edits)]), flush=True)
    for name, rows in samples.items():
        print(name, *(round(statistics.median(v), 1) for v in zip(*rows)), flush=True)


telar = Path(os.environ["TELAR"]).resolve()
drivers = {"Celta": [str(Path(os.environ["CELTA"]).resolve()), "cc"]}
if "PREVIOUS" in os.environ:
    drivers["previous"] = [str(Path(os.environ["PREVIOUS"]).resolve()), "cc"]
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    modules = root / "modules"
    dirs = ["memory", "text", "json"]
    for name in dirs:
        shutil.copytree(telar / "modules/base" / name, modules / name)
    shutil.copyfile(telar / "modules/banned.h", modules / "banned.h")
    files = [str(f.relative_to(modules)) for name in dirs for f in sorted((modules / name / "src").glob("*.c"))]
    flags = ["-fcelta", "-fdefer-ts", "-fwrapv", "-fno-strict-aliasing", "-fno-finite-loops",
             "-fno-strict-float-cast-overflow", "-fsanitize=integer-divide-by-zero,shift",
             "-fsanitize-trap=integer-divide-by-zero,shift", "-include", "banned.h",
             "-Imemory/include", "-Itext/include", "-Itext/native", "-Ijson/include", "-Ijson/native"]
    measure("Telar JSON", modules, drivers,
            [*flags, *files, "json/tests/read.c", str(Path(os.environ["CELTA_STD"]).resolve())],
            [("json/tests/read.c", "random input parses", "random document parses"),
             ("text/include/telar/text.h", "#pragma once", "#pragma once\ntypedef int BenchmarkId;")],
            ["./app"])

    if not training:
        drivers.update(Clang=[os.environ["CC"]], GCC=[os.environ["GCC"]])
    host = root / "host"
    host.mkdir()
    view = "fake_view_process.c"
    shutil.copyfile(telar / "modules/desktop/host/tests" / view, host / view)
    measure("Telar host (C23)", host, drivers, [view],
            [(view, "last words", "final words")], ["./app"])

    lua = root / "lua"
    shutil.copytree(telar / "vendor/lua-5.5.1/src", lua)
    files = [f.name for f in sorted(lua.glob("*.c")) if f.name != "luac.c"]
    measure("Lua 5.5.1", lua, drivers, [*files, "-lm"],
            [("lmathlib.c", '"abs"', '"absolute"'),
             ("lua.h", 'LUA_RELEASE "  Copyright', 'LUA_RELEASE "   Copyright')],
            ["./app", "-e", "local s=0; for i=1,10000000 do s=s+i end; assert(s==50000005000000)"],
            parallel_files=files)
