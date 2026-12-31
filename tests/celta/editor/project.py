"""A project with closed files: the index, the changes in the disk and what an editor does with them."""
import json
import os
from pathlib import Path
import subprocess
import sys

from client import Client, at, eventually

celta, directory = Path(sys.argv[1]), Path(sys.argv[2]).resolve()
cache = Path(os.environ["CELTA_CACHE_DIR"])

shape = """#pragma once
#include <stdint.h>
/// A box.
typedef struct {
  int width;
  int height;
} Box;
generic<T> typedef struct {
  T* data;
} Row;
interface Shape {
  int area(const Self* self);
}
impl Shape for Box;
int box_area(const Box* box);
int scaled(const Box* box, int factor);
"""
provider = """#include "shape.h"
#include <stddef.h>
#define WIDTH(b) ((b)->width)
impl Shape for Box {
  int area(const Self* self) { return self.width * self.height; }
}
int box_area(const Box* box) { return box.area(); }
int scaled(const Box* box, int factor) { return box_area(box) * factor; }
size_t place(void) { return offsetof(Box, height); }
"""
client = """#include "shape.h"
generic<S: Shape> int twice(const S* shape) { return shape.area() * 2; }
int run(void) {
  Box box = {.width = 1, .height = 2};
  Row<const Box> row = {&box};
  auto total = box_area(&box) + scaled(&box, 3);
  return total + twice(row.data);
}
"""


def shown(locations):
    """The file and the text of the line of each place."""
    found = set()
    for item in locations:
        path = Path(item["uri"].removeprefix("file://"))
        line = path.read_text().splitlines()[item["range"]["start"]["line"]]
        found.add((path.name, line.strip(), item["range"]["start"]["character"]))
    return found


def names(result):
    return sorted(Path(item["uri"]).name for item in result)


directory.joinpath("compile_commands.json").touch()
header, source, user = directory / "shape.h", directory / "shape.c", directory / "use.c"
header.write_text(shape)
source.write_text(provider)
user.write_text(client)
extra = [directory / f"extra{i}.c" for i in range(12)]
for i, path in enumerate(extra):
    path.write_text(f'#include "shape.h"\nint extra{i}(const Box* box) {{ return scaled(box, {i}); }}\n')


def write_commands(*flags, compiler=celta):
    (directory / "compile_commands.json").write_text(json.dumps([
        {"directory": str(directory), "file": str(path),
         "arguments": [str(compiler), "cc", "-fcelta", "-Wall", "-Wextra", *flags, "-c", str(path), "-o", "x.o"]}
        for path in (source, user, *extra)]))


write_commands()
lsp = Client(celta, directory)
lsp.open(user)
assert lsp.report(user) == []
calls = lambda: lsp.ask("textDocument/references", at(user, "scaled(", context={"includeDeclaration": False}))
# The closed files appear without opening them, and the editor sees the progress.
eventually(lambda: len(calls()) == 13)
eventually(lambda: lsp.ask("workspace/symbol", {"query": "extra11"}))

# From a use to the body, from the body to the prototype.
body = lsp.ask("textDocument/definition", at(user, "scaled("))
assert shown([body]) == {("shape.c", provider.splitlines()[7], 4)}, body
lsp.open(source)
lsp.report(source)
prototype = lsp.ask("textDocument/definition", at(source, "scaled("))
assert shown([prototype]) == {("shape.h", "int scaled(const Box* box, int factor);", 4)}, prototype
area = lsp.ask("textDocument/implementation", at(user, "area("))
assert names(area) == ["shape.c"], area
found, = [s for s in lsp.ask("workspace/symbol", {"query": "box_ar"})]
assert found["name"] == "box_area" and found["location"]["uri"] == source.as_uri(), found

# What the compiler knows about a place.
kind = lsp.ask("textDocument/typeDefinition", at(user, "box ="))
assert shown([kind]) == {("shape.h", "} Box;", 2)}, kind
marks = lsp.ask("textDocument/documentHighlight", at(user, "box ="))
assert len(marks) == 4, marks
help = lsp.ask("textDocument/signatureHelp", at(user, "3);"))
label = help["signatures"][0]["label"]
assert label == "int scaled(const Box* box, int factor)" and help["activeParameter"] == 1, help
start, end = help["signatures"][0]["parameters"][1]["label"]
assert label[start:end] == "int factor", help
hints = lsp.ask("textDocument/inlayHint", {
    "textDocument": {"uri": user.as_uri()},
    "range": {"start": {"line": 0, "character": 0}, "end": {"line": 9, "character": 0}}})
assert [h["label"] for h in hints] == [": int", "factor:", "shape:"], hints

# Calls in both directions.
item, = lsp.ask("textDocument/prepareCallHierarchy", at(user, "box_area("))
assert item["uri"] == source.as_uri(), item
callers = lsp.ask("callHierarchy/incomingCalls", {"item": item})
assert sorted(c["from"]["name"] for c in callers) == ["run", "scaled"], callers
scaled, = lsp.ask("textDocument/prepareCallHierarchy", at(source, "scaled("))
assert len(lsp.ask("callHierarchy/incomingCalls", {"item": scaled})) == 13
assert [c["to"]["name"] for c in lsp.ask("callHierarchy/outgoingCalls", {"item": scaled})] == ["box_area"]


def apply(edit):
    """What the editor does with the answer."""
    changed = {}
    for change in edit["documentChanges"]:
        path = Path(change["textDocument"]["uri"].removeprefix("file://"))
        assert (change["textDocument"]["version"] is None) == (path not in lsp.versions), change
        lines = path.read_text().split("\n")
        for item in reversed(change["edits"]):
            start, end = item["range"]["start"], item["range"]["end"]
            line = lines[start["line"]]
            lines[start["line"]] = line[:start["character"]] + item["newText"] + line[end["character"]:]
        changed[path] = "\n".join(lines)
    return changed


def rename(place, name):
    return eventually(lambda: lsp.answer(lsp.post("textDocument/rename", {**place, "newName": name})).get("result"))


# A new name reaches every file, open or not, and the project still compiles.
assert lsp.ask("textDocument/prepareRename", at(user, "scaled("))["placeholder"] == "scaled"
texts = {path: path.read_text() for path in (header, source, user, *extra)}
changed = apply(rename(at(user, "scaled("), "grown"))
assert len(changed) == 15, changed.keys()
# The operation of an interface, the one that implements it and their calls go together.
together = apply(rename(at(user, "area("), "surface"))
assert set(together) == {header, source, user} and together[header].count("surface(") == 1, together
# A field, also in an initializer and in offsetof.
tall = apply(rename(at(user, "height"), "tall"))
assert set(tall) == {header, source, user} and "offsetof(Box, tall)" in tall[source], tall
# A type that is only the argument of a generic one, and the target of an impl.
crate = apply(rename(at(user, "Box box"), "Crate"))
assert len(crate) == 15 and "Row<const Crate>" in crate[user] and "for Crate {" in crate[source], crate
for result in (changed, together, tall, crate):
    for path, text in (texts | result).items():
        path.write_text(text)
    for path in (source, user, extra[0]):
        subprocess.run([celta, "cc", "-fcelta", "-fsyntax-only", path], check=True)
for path, text in texts.items():
    path.write_text(text)
local = apply(rename(at(user, "total"), "sum"))
assert list(local) == [user] and local[user].count("sum") == 2, local
for place, name in ((at(user, "scaled("), "2x"), (at(user, "scaled("), "impl"),
                    (at(user, "scaled("), "while")):
    assert "error" in lsp.answer(lsp.post("textDocument/rename", {**place, "newName": name})), name

# A problem has its place, its notes and its correction.
broken = client.replace("total + twice", "totl + twice")
lsp.change(user, broken)
problem, = lsp.report(user, lambda problems: problems)
line, column = next((i, l.index("totl")) for i, l in enumerate(broken.split("\n")) if "totl" in l)
assert problem["range"] == {"start": {"line": line, "character": column},
                            "end": {"line": line, "character": column + 4}}, problem
assert problem["relatedInformation"][0]["message"] == "'total' declared here", problem
assert problem["code"], problem
action, = lsp.ask("textDocument/codeAction", {
    "textDocument": {"uri": user.as_uri()}, "range": problem["range"], "context": {"diagnostics": [problem]}})
edit, = action["edit"]["documentChanges"][0]["edits"]
assert edit["newText"] == "total" and edit["range"] == problem["range"], action
lsp.change(user, client)
assert lsp.report(user) == []

# A header that the editor has open: its error is in the line that includes it, and answers go on.
lsp.open(header)
lsp.change(header, shape + "typedef missing_type Bad;\n")
wrong, = lsp.report(user, lambda problems: problems)
assert wrong["range"]["start"]["line"] == 0 and "missing_type" in wrong["message"], wrong
assert wrong["relatedInformation"][0]["location"]["uri"] == header.as_uri(), wrong
assert lsp.ask("textDocument/hover", at(user, "scaled("))
lsp.close(header)
del lsp.versions[header]
lsp.report(user, lambda problems: not problems)

# Somebody else changes the disk while the editor waits: an agent, or git.
header.write_text(shape + "typedef missing_type Bad;\n")
lsp.report(user, lambda problems: problems)
header.write_text(shape)
lsp.report(user, lambda problems: not problems)
extra[0].write_text('#include "shape.h"\nint renamed_by_agent(const Box* box) { return scaled(box, 1) + scaled(box, 2); }\n')
eventually(lambda: len(calls()) == 14)
assert not lsp.ask("workspace/symbol", {"query": "extra0"})
extra[1].unlink()
eventually(lambda: len(calls()) == 13)


def entries():
    # The indexer renames .tmp files while this test polls the directory.
    return {path.name: path.stat().st_mtime_ns for path in (cache / "index").glob("llvmcache-*")
            if not path.suffix.startswith(".tmp")}


known = entries()
write_commands("-DOTHER")
eventually(lambda: len(entries()) == len(known) + 13)
assert len(calls()) == 13

# The last include can be off, and a header can appear later.
lsp.change(user, client.replace("\n", '\n#if 0\n#include "absent.h"\n#endif\n', 1))
assert lsp.report(user) == []
lsp.change(user, client.replace("\n", '\n#include "late.h"\n', 1).replace("total + twice", "LATE + twice"))
assert "late.h" in lsp.report(user)[0]["message"]
(directory / "late.h").write_text("#define LATE 1\n")
lsp.report(user, lambda problems: all("late.h" not in p["message"] and "LATE" not in p["message"] for p in problems))

# If the compiler crashes the server says it, and the next text is fine.
lsp.change(user, client + "#pragma clang __debug crash\n")
assert "failed" in lsp.report(user)[0]["message"]
lsp.change(user, client)
assert lsp.report(user) == []

# Only the lines of the range get a new format.
messy = client.replace("int run(void) {", "int   run( void ) {").replace("auto total =", "auto   total  =")
lsp.change(user, messy)
row = messy.split("\n").index("int   run( void ) {")
edit, = lsp.ask("textDocument/rangeFormatting", {
    "textDocument": {"uri": user.as_uri()}, "options": {"tabSize": 2, "insertSpaces": True},
    "range": {"start": {"line": row, "character": 0}, "end": {"line": row, "character": 5}}})
assert edit["newText"] == "int run(void) {\n", edit
assert edit["range"] == {"start": {"line": row, "character": 0}, "end": {"line": row + 1, "character": 0}}, edit

# A request that is not wanted any more is answered at once.
lsp.change(user, client + "// one more\n")
request = lsp.post("textDocument/hover", at(user, "scaled("))
lsp.send("$/cancelRequest", {"id": request})
message = lsp.answer(request)
assert "result" in message or message["error"]["code"] == -32800, message
lsp.finish()

# The next session reads what this one left, and the time of the files does not matter.
known = entries()
for path in (header, source, user):
    os.utime(path)
again = Client(celta, directory)
again.open(user)
again.report(user)
lsp = again
eventually(lambda: len(calls()) == 13)
again.finish()
assert entries() == known
assert not again.progress, again.progress

# The server is the compiler of the project, not the one of the editor.
other = directory / "other" / "celta"
other.parent.mkdir()
other.write_text(f'#!/bin/sh\necho "$1" >> "{directory}/called"\nexec "{celta}" "$@"\n')
other.chmod(0o755)
lsp = Client(celta, directory)
write_commands("-DOTHER", compiler=other)
lsp.until(lambda m: m.get("method") == "window/showMessage" and "Restart" in m["params"]["message"])
lsp.finish()
assert not (directory / "called").exists()
lsp = Client(celta, directory)
lsp.open(user)
eventually(lambda: len(calls()) == 13)
lsp.finish()
assert (directory / "called").read_text() == "lsp\n"
assert entries() == known

# The compiler leaves the same index, only when it is asked for, and never changes its output.
def build(path, *flags, **environment):
    output = directory / "out.o"
    subprocess.run([celta, "cc", "-fcelta", "-Wall", "-Wextra", "-DOTHER", *flags, "-c", path, "-o", output],
                   check=True, cwd=directory, env={**os.environ, **environment})
    return output.read_bytes()


fresh = directory / "fresh"
plain = build(source, CELTA_CACHE_DIR=str(fresh))
assert not (fresh / "index").exists()
assert build(source, "-fcelta-index", CELTA_CACHE_DIR=str(fresh)) == plain
made = {path.name: path.read_bytes() for path in (fresh / "index").glob("llvmcache-*")}
assert len(made) == 2 and all((cache / "index" / name).read_bytes() == data for name, data in made.items()), made.keys()
# It does not matter where it goes or if it can be written.
blocked = directory / "blocked"
blocked.write_text("")
assert build(source, "-fcelta-index", CELTA_CACHE_DIR=str(blocked)) == plain
