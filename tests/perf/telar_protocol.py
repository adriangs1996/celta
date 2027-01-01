"""Run via tools/isolated on an output from telar.py. Compare the actual Release archives."""
import csv
import hashlib
import json
import socket
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def startup(program):
    from bench_runtime_probe import environment_in, stop
    with tempfile.TemporaryDirectory(dir="/tmp") as directory:
        root = Path(directory)
        path = str(root / "runtime.sock")
        command = [program, "--socket", path, "--history", ":memory:", "--no-session", "--no-resume", "--no-config"]
        env = environment_in(root)
        start = time.monotonic_ns()
        child = subprocess.Popen(command, cwd=root, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
        try:
            while child.poll() is None and time.monotonic_ns() - start < 15_000_000_000:
                try:
                    with socket.socket(socket.AF_UNIX) as client:
                        client.connect(path)
                        return (time.monotonic_ns() - start) / 1e6
                except (FileNotFoundError, ConnectionRefusedError):
                    time.sleep(0.0001)
            raise RuntimeError(f"runtime did not start: {program}")
        finally:
            stop(child)


def main(work):
    work = work.resolve()
    tree = work / "telar"
    sys.path.insert(0, str(tree / "tools/runtime"))
    host = json.loads((work / "host.json").read_text())
    previous = "before" if "versions" in host else "adapter"
    path = tree / "modules/contract/protocol/tests/random.c"
    source = path.read_text()
    condition = "if (value.decode(input, arena)) {"
    assert source.count(condition) == 1
    trace = work / "decisions.c"
    trace.write_text(source.replace(condition, "bool ok = value.decode(input, arena); putchar(ok ? '1' : '0'); if (ok) {"))
    common = ["cc", "-O3", "-fwrapv", "-fno-strict-aliasing", "-fno-finite-loops",
              "-fno-strict-float-cast-overflow", "-fsanitize=integer-divide-by-zero,shift",
              "-fsanitize-trap=integer-divide-by-zero,shift"]
    flags = [*common, "-DNDEBUG", "-flto=thin", "-std=c23", "-fcelta", "-fPIC",
             "-include", "modules/banned.h", "-Imodules/contract/protocol/include", "-Imodules/base/memory/include",
             "-Imodules/base/wire/include", "-Imodules/base/text/include", "-Imodules/base/text/native"]
    binaries = {}
    decisions = []
    for mode in (previous, "native"):
        exe = Path(host["versions"][mode]["path"] if "versions" in host else host["compiler"])
        build = work / f"0-{mode}/release"
        # The link flags also control code generation for separate generic bodies.
        link = [*common, "-flto=thin"]
        if "versions" in host:
            products = json.loads((build / "products.json").read_text())["targets"]
            command = next(p["arguments"] for p in products if p["name"] == "telar")
            assert all(flag in command for flag in common)
            link = [*common, *(flag for flag in command if flag.startswith("-flto"))]
        libraries = [next(build.rglob(f"lib{name}.a")) for name in ("protocol", "wire", "text", "memory")]
        libraries.append(exe.parents[1] / "lib/libcelta_std.a")
        for file in (trace, path):
            binary = work / f"{mode}-{file.stem}"
            obj = binary.with_suffix(".o")
            subprocess.run([exe, *flags, "-c", file, "-o", obj], cwd=tree, check=True)
            subprocess.run([exe, *link, obj, *libraries, "-o", binary], cwd=tree, check=True)
            result = subprocess.check_output([binary], cwd=tree)
            if file == trace:
                assert result and set(result) == set(b"01")
                decisions.append(result)
            else:
                binaries[mode] = binary
    assert decisions[0] == decisions[1]
    print("decisions", len(decisions[0]), "accepted", decisions[0].count(b"1"),
          "sha256", hashlib.sha256(decisions[0]).hexdigest())
    with (work / "runtime.csv").open("w") as stream:
        out = csv.writer(stream)
        out.writerow(["name", "round", "method", "ms"])
        for name, option in (("protocol.random", None), ("telar", "--version"), ("runtime.socket", None)):
            samples = {key: [] for key in binaries}
            for i in range(16):
                for key in list(binaries)[::1 if i % 2 == 0 else -1]:
                    folder = work / f"0-{key}/release/src/runtime"
                    if name == "runtime.socket":
                        ms = startup(folder / "telar-runtime")
                    else:
                        cmd = [folder / name, option] if option else [binaries[key]]
                        start = time.monotonic_ns()
                        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd=tree)
                        ms = (time.monotonic_ns() - start) / 1e6
                    if i:
                        out.writerow([name, i, key, ms])
                        samples[key].append(ms)
            print(name, {k: statistics.median(v) for k, v in samples.items()})


if __name__ == "__main__":
    main(Path(sys.argv[1]))
