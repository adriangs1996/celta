"""Small projects where the answers of the server could be wrong without a warning."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import traceback

from client import Client, at, eventually

celta, everything = Path(sys.argv[1]), Path(sys.argv[2]).resolve()
prototype = "int callee(int n);\n"
body = '#include "h.h"\nint callee(int n) { return n; }\n'
caller = '#include "h.h"\nint use(void) { return callee(1); }\n'


class Project:
    def __init__(self, name, **files):
        self.folder = everything / name
        self.folder.mkdir()
        for file, text in files.items():
            self.write(file, text)
        self.cache = self.folder / "cache"
        self.commands(*(file for file in files if not file.endswith("_h")))

    def path(self, file):
        return self.folder / file.replace("_", ".")

    def write(self, file, text):
        self.path(file).write_text(text)

    def commands(self, *files, flags=(), plain=()):
        entries = [{"directory": str(self.folder), "file": str(self.path(file)),
                    "arguments": [*([str(celta), "cc", "-fcelta"] if file not in plain else ["cc"]), *flags,
                                  "-c", str(self.path(file))]} for file in files]
        temporary = self.folder / "next.json"
        temporary.write_text(json.dumps(entries))
        temporary.rename(self.folder / "compile_commands.json")

    def start(self, folder=None):
        return Client(celta, folder or self.folder, cache=self.cache)


def references(lsp, place):
    return lsp.ask("textDocument/references", {**place, "context": {"includeDeclaration": True}}) or []


def rename(lsp, place):
    """The number of edits in each file."""
    answer = eventually(lambda: (m := lsp.answer(lsp.post("textDocument/rename", {**place, "newName": "other"})))
                        and ("indexed" not in str(m) and m))
    assert "result" in answer, answer
    return {Path(c["textDocument"]["uri"]).name: len(c["edits"]) for c in answer["result"]["documentChanges"]}


def uncertain():
    """What the index cannot tell is said: a file with errors and one that is not Celta."""
    broken = caller + "int two(void) { return callee(missing(callee(2))); }\n"
    project = Project("uncertain", h_h=prototype, a_c=body, b_c=broken, c_c=caller)
    project.commands("a_c", "b_c", "c_c", plain=["c_c"])
    lsp = project.start()
    lsp.open(project.path("a_c"))
    assert "a.c" in rename(lsp, at(project.path("a_c"), "callee"))
    message, = lsp.shown
    assert "'callee'" in message and "c.c:2" in message or "more places" in message, message
    lsp.finish()


def recovered():
    """A header whose first analysis had errors is complete when they end."""
    project = Project("recovered", h_h='#include "gen.h"\nGen callee(Gen g);\n',
                      a_c='#include "h.h"\nGen callee(Gen g) { return g; }\n',
                      b_c='#include "h.h"\nGen use(Gen g) { return callee(g); }\n')
    lsp = project.start()
    a, b = project.path("a_c"), project.path("b_c")
    lsp.open(b)
    assert "gen.h" in lsp.report(b)[0]["message"]
    project.write("gen_h", "#pragma once\ntypedef struct { int n; } Gen;\n")
    a.write_text(a.read_text() + "\n")
    b.write_text(b.read_text() + "\n")
    lsp.change(b, b.read_text())
    eventually(lambda: len(references(lsp, at(b, "callee"))) == 3)
    assert rename(lsp, at(b, "callee")) == {"a.c": 1, "b.c": 1, "h.h": 1}
    lsp.finish()


def command():
    """A command that the compiler rejects is a problem and not a loop."""
    project = Project("command", a_c="int f(void) { return 1; }\n")
    project.commands("a_c", flags=["-fno-such-option"])
    lsp = project.start()
    a = project.path("a_c")
    lsp.open(a)
    problem = lsp.report(a)[0]
    assert "-fno-such-option" in problem["message"], problem
    assert lsp.ask("textDocument/hover", at(a, "f(")) is None
    project.commands("a_c")
    lsp.report(a, lambda problems: not problems)
    assert lsp.ask("textDocument/hover", at(a, "f("))
    project.commands("a_c", flags=["-arch", "arm64", "-arch", "x86_64"])
    lsp.report(a, lambda problems: problems)
    lsp.finish()


def cancelled():
    """Only the request that is cancelled has no answer."""
    project = Project("cancelled", a_c="int foo_one(void) { return 1; }\nint run(void) { return foo; }\n")
    lsp = project.start()
    a = project.path("a_c")
    lsp.open(a)
    lsp.report(a)
    for _ in range(10):
        place = at(a, "; }", "run")
        wanted = lsp.post("textDocument/completion", place)
        other = lsp.post("textDocument/hover", at(a, "run("))
        lsp.send("$/cancelRequest", {"id": other})
        assert "result" in lsp.answer(wanted)
    lsp.finish()


def linked():
    """A project has one name for each file, although the editor uses another one."""
    project = Project("linked", h_h=prototype, a_c=caller, b_c=body)
    link = everything / "link"
    link.symlink_to(project.folder)
    for folder, commands in ((link, project.folder), (project.folder, link)):
        entries = json.loads((project.folder / "compile_commands.json").read_text())
        text = json.dumps(entries).replace(f"{link}/", f"{project.folder}/").replace(f"{project.folder}/", f"{commands}/")
        (project.folder / "compile_commands.json").write_text(text)
        lsp = project.start(folder)
        a, h = folder / "a.c", folder / "h.h"
        lsp.open(a)
        assert lsp.report(a) == []
        assert rename(lsp, at(a, "callee")) == {"a.c": 1, "b.c": 1, "h.h": 1}
        assert a.as_uri() in [item["uri"] for item in references(lsp, at(a, "callee"))]
        lsp.open(h)
        lsp.change(h, "long callee(int, int);\n")
        assert lsp.report(a, lambda problems: problems)
        lsp.finish()


def module():
    """A repository inside another one does not take its place."""
    project = Project("module", h_h=prototype, a_c=caller, b_c=body, v_c="int v(void) { return 1; }\n")
    (project.folder / ".git").mkdir()
    vendor = project.folder / "vendor"
    vendor.mkdir()
    (vendor / ".git").write_text("gitdir: elsewhere\n")
    project.path("v_c").rename(vendor / "v.c")
    entries = json.loads((project.folder / "compile_commands.json").read_text())
    entries[2] |= {"file": str(vendor / "v.c"),
                   "arguments": [str(celta), "cc", "-fcelta", "-DVENDOR", "-c", str(vendor / "v.c")]}
    (project.folder / "compile_commands.json").write_text(json.dumps(entries))
    lsp = project.start()
    lsp.open(project.path("a_c"))
    assert rename(lsp, at(project.path("a_c"), "callee")) == {"a.c": 1, "b.c": 1, "h.h": 1}
    lsp.finish()


def damaged():
    """An entry of the cache with other bytes is not an entry."""
    project = Project("damaged", h_h=prototype, a_c=caller, b_c=body)
    a = project.path("a_c")
    for damage in (lambda data: data, lambda data: data[:len(data) // 2], lambda data: b"",
                   lambda data: bytes(len(data)), lambda data: data.replace(b"\0\0\0\0", b"\xff\xff\xff\x7f")):
        for entry in (project.cache / "index").glob("llvmcache-*"):
            entry.write_bytes(damage(entry.read_bytes()))
        lsp = project.start()
        lsp.open(a)
        assert rename(lsp, at(a, "callee")) == {"a.c": 1, "b.c": 1, "h.h": 1}
        lsp.finish()


def fresh():
    """A new name reaches what another program wrote a moment ago."""
    project = Project("fresh", h_h=prototype, a_c=body, b_c=caller)
    a, b = project.path("a_c"), project.path("b_c")
    lsp = project.start()
    lsp.open(a)
    assert rename(lsp, at(a, "callee"))["b.c"] == 1
    for count in range(2, 5):
        b.write_text('#include "h.h"\n' + "".join(f"int u{i}(void) {{ return callee(1); }}\n" for i in range(count)))
        assert rename(lsp, at(a, "callee"))["b.c"] == count
    # A header that nobody includes any more can go away.
    project.write("n_h", prototype)
    for path in (a, b):
        path.write_text(path.read_text().replace("h.h", "n.h"))
    lsp.change(a, a.read_text())
    eventually(lambda: rename(lsp, at(a, "callee")) == {"a.c": 1, "b.c": 4, "n.h": 1})
    project.path("h_h").unlink()
    assert rename(lsp, at(a, "callee")) == {"a.c": 1, "b.c": 4, "n.h": 1}
    lsp.finish()


def macros():
    """A macro of the project that writes a local keeps its name."""
    project = Project("macros", a_c="#define CHECK() if (n < 0) return -1\nint f(int n) {\n  CHECK();\n  return n;\n}\n")
    a = project.path("a_c")
    lsp = project.start()
    lsp.open(a)
    answer = lsp.answer(lsp.post("textDocument/rename", {**at(a, "n) {"), "newName": "count"}))
    assert "macro" in answer["error"]["message"], answer
    lsp.finish()


def closed():
    """After it is closed, a header changes in the disk."""
    project = Project("closed", h_h=prototype, a_c=caller)
    a, h = project.path("a_c"), project.path("h_h")
    lsp = project.start()
    lsp.open(a)
    lsp.open(h)
    assert lsp.report(a) == []
    # Long enough for the server to look at the disk without the header.
    time.sleep(3)
    lsp.close(h)
    lsp.ask("textDocument/hover", at(a, "use"))
    h.write_text("int gone(void);\n")
    assert lsp.report(a, lambda problems: problems)
    lsp.finish()


def anywhere():
    """The server finds the commands of a build tree, and works until there are some."""
    project = Project("anywhere", h_h=prototype, a_c=caller, b_c=body)
    (project.folder / ".git").mkdir()
    entries = (project.folder / "compile_commands.json").read_text()
    (project.folder / "compile_commands.json").unlink()
    include = project.folder / "include"
    include.mkdir()
    project.path("h_h").rename(include / "h.h")
    a = project.path("a_c")
    lsp = project.start()
    lsp.open(a)
    assert lsp.report(a) == []
    assert any("default options" in text for text in lsp.shown), lsp.shown
    assert "callee" in str(lsp.ask("textDocument/hover", at(a, "callee")))
    # An older tree and one of another project do not count.
    for tree, text in (("build", "[]"), ("build/old", entries.replace("-fcelta", "-fcelta\", \"-DOLD")),
                       ("out/dev", entries.replace("-fcelta", "-fcelta\", \"-Iinclude")),
                       ("build/foreign", entries.replace(str(project.folder), "/elsewhere"))):
        (project.folder / tree).mkdir(parents=True)
        (project.folder / tree / "compile_commands.json").write_text(text)
        time.sleep(0.02)
    eventually(lambda: len(references(lsp, at(a, "callee"))) == 3)
    lsp.finish()
    found = subprocess.run([celta, "lsp", "--where", project.folder], capture_output=True, text=True, check=True)
    assert found.stdout.strip() == str(project.folder / "out/dev"), found


cases = [anywhere, uncertain, recovered, command, cancelled, linked, module, damaged, fresh, macros, closed]
failed = False
with ThreadPoolExecutor(4) as pool:
    for case, done in [(case, pool.submit(case)) for case in cases]:
        try:
            done.result()
        except BaseException as error:
            failed = True
            place = [f for f in traceback.extract_tb(error.__traceback__) if f.filename == __file__][-1]
            print(f"{case.__name__}:{place.lineno}: {type(error).__name__} {error}")
sys.stdout.flush()
os._exit(failed)
