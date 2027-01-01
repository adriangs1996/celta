"""Compare the release trees from telar.py without using them to build anything."""
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys


def inventory(work, mode):
    base = work / f"0-{mode}/release"
    original = base if mode == "adapter" else work / "telar/out/celta-release"
    compiler = Path(json.loads((work / "host.json").read_text())["compiler"])
    ar = compiler.parents[1] / "share/celta/llvm/bin/llvm-ar"
    objects = {}
    for entry in json.loads((base / "compile_commands.json").read_text()):
        out = Path(entry["output"])
        if out.name == "build.o":
            continue
        if mode != "adapter":
            target = out.parts[out.parts.index("obj") + 1]
            out = base / out.relative_to(original)
        else:
            target = next(item[:-4] for item in out.parts if item.endswith(".dir"))
            out = base / out
        if target.startswith("sdk-"):
            target = target.replace("-objects", "-generics")
        key = target + "/" + str(Path(entry["file"]).resolve().relative_to(work / "telar"))
        assert key not in objects, key
        with out.open("rb") as stream:
            objects[key] = stream.read(4).hex()
    archives = {}
    for path in base.rglob("lib*.a"):
        if not path.is_relative_to(base / "sdk"):
            assert path.name not in archives
            archives[path.name] = subprocess.check_output([ar, "t", path], text=True).splitlines()
    exports = {}
    for name in ("application", "view"):
        path = base / f"modules/packages/sdk/libtelar-{name}.a"
        names = subprocess.check_output(["nm", "-gjU", path], text=True).splitlines()
        exports[name] = sorted(n for n in names if n.startswith("_"))
    files = {}
    for folder in ("modules/desktop/app/whole", "src/lib/telar", "src/runtime"):
        for path in (base / folder).rglob("*"):
            if not path.is_file() or "CMakeFiles" in path.parts or path.suffix == ".cmake":
                continue
            mode_bits = path.stat().st_mode & 0o777
            files[str(path.relative_to(base))] = [mode_bits, None if mode_bits & 0o111 else
                                                 hashlib.sha256(path.read_bytes()).hexdigest()]
    return dict(objects=objects, archives=archives, exports=exports, files=files)


def logical(work, mode, result):
    """Expand private unity objects in archive order and account for the original SDK consumers."""
    base = work / f"0-{mode}/release"
    entries = json.loads((base / "compile_commands.json").read_text())
    members = {}
    flags = {}
    for entry in entries:
        args = entry["arguments"]
        if Path(entry["output"]).name == "build.o":
            continue
        out = Path(entry["output"])
        target = out.parts[out.parts.index("obj") + 1]
        if not target.startswith("sdk-"):
            flags[target, entry["file"]] = [s for s in args if s.startswith((
                "-D", "-U", "-W", "-O", "-ffp", "-fno-", "-fvisibility", "-fwrap", "-std=",
                "-fsanitize=", "-fsanitize-trap="))]
        if "-fsyntax-only" in args:
            continue
        assert "-O3" in args and "-DNDEBUG" in args
        assert "-fsanitize-trap=integer-divide-by-zero,shift" in args
        included = [path for option, path in zip(args, args[1:]) if option == "-include" and path.endswith(".c")]
        members[entry["output"]] = [*included, entry["file"]]
    groups = {}
    consumers = {}
    bindings = {}
    thin = set()
    for product in json.loads((base / "products.json").read_text())["targets"]:
        if "-flto=thin" in product["arguments"]:
            thin.add(product["name"])
        inputs = [x for x in product["inputs"] if x in members]
        if not inputs:
            continue
        name = Path(product["outputs"][0]).name
        sources = [str(Path(f).resolve().relative_to(work / "telar")) for obj in inputs for f in members[obj]]
        if product["name"] in ("sdk-application", "sdk-view"):
            # sdk.py combines these inputs with clang -r before archiving one C ABI object.
            api = product["name"].removeprefix("sdk-")
            assert result["archives"][name] == [api + ".o"]
            bindings[f"libsdk-{api}-generics.so"] = sources
        elif name in result["archives"]:
            assert result["archives"][name] == [Path(f).name for f in inputs], name
            groups[name] = sources
        elif product["name"] in ("sdk-application-generics", "sdk-view-generics"):
            consumers[name] = sources
    assert len(groups) == 152 and len(consumers) == 2
    assert len(thin) == 17
    assert bindings == consumers
    headers = {str(f.relative_to(base)): hashlib.sha256(f.read_bytes()).hexdigest()
               for f in (base / "sdk/include").rglob("*.h")}
    assert len(headers) == 82
    print(mode, len(members), "objects,", sum(map(len, members.values())), "sources,", len(headers), "headers")
    targets = {k for k in result["objects"] if not k.startswith(("sdk-view-generics/", "sdk-application-generics/"))}
    for name, sources in consumers.items():
        target = name.removeprefix("lib").removesuffix(".so")
        targets.update(target + "/" + f for f in sources)
    archives = dict(result["archives"])
    for name, sources in groups.items():
        archives[name] = [Path(f).name + ".o" for f in sources]
    return dict(archives=archives, targets=targets, exports=result["exports"], files=result["files"],
                groups=groups, consumers=consumers, headers=headers, flags=flags, thin=thin)


def main(work):
    versions = "versions" in json.loads((work / "host.json").read_text())
    names = ("before" if versions else "adapter", "native")
    results = [inventory(work, key) for key in names]
    for name, result in zip(names, results):
        (work / f"{name}.json").write_text(json.dumps(result, indent=2, sort_keys=True))
        print(name, Counter(result["objects"].values()), len(result["archives"]), len(result["files"]),
              {k: len(v) for k, v in result["exports"].items()})
    for key in results[0]:
        a, b = [item[key] for item in results]
        mismatch = [k for k in a.keys() | b.keys() if a.get(k) != b.get(k)]
        print(key, len(mismatch), sorted(mismatch)[:10])
    if results[0] != results[1] or versions:
        new = logical(work, "native", results[1])
        if versions:
            old = logical(work, "before", results[0])
            header = (work / "0-before/release/generated/fingerprint.h").read_bytes()
            assert header == (work / "0-native/release/generated/fingerprint.h").read_bytes()
            fingerprint = re.search(b'"([a-f0-9]{64})"', header)[1]
            for mode in names:
                for binary in ("telar", "telar-runtime"):
                    path = work / f"0-{mode}/release/src/runtime" / binary
                    assert b"TELARIPC" + fingerprint in path.read_bytes(), path
        else:
            old = dict(results[0])
            old["targets"] = set(old.pop("objects"))
        for key in old:
            assert old[key] == new[key], key
    print("Release coverage, archive order, exports and package files match")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
