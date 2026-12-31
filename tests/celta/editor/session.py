import json
from pathlib import Path
import subprocess
import sys

celta, directory, source = map(Path, sys.argv[1:])
a, b = directory / "a.c", directory / "b.c"
table = source / "tests/celta/table"
header = directory / "local.h"
header.write_text("#define KEY 1\n")
text = """#include "find.h"
#include <std/io.h>
#include "local.h"
#include <std/text.h>
#ifndef PROJECT
#error missing project options
#endif
typedef struct {
  int n;
} Sink;
impl std::Writer for Sink {
  std::IOResult write(Self* self, std::Bytes src) {
    self->n++;
    return (std::IOResult){src.len, std::OK};
  }
}
generic<W> W copy(std::Writer* writer, W value) { return value; }
int test(PositionIndex* t, std::Bytes b) { /* á🚀 */ return *t.find(KEY) + (int)b.len; }
std::Status flush(Sink* out, std::Bytes* pending) { return std::write_all(out, pending); }
bool empty(std::Bytes b) { return !b.at(0) && std::text_equal(b, b""); }
std::Reader open_reader(void);
void consume(void) { auto stream = open_reader(); (void)stream; }
"""
other = "typedef int PositionIndex; int test(PositionIndex t){return t;}\n"
other += (source / "tests/celta/std/task.c").read_text()
unlisted = directory / "unlisted.c"
unlisted.write_text("int outside(void) { return 0; }\n")
a.write_text(text)
b.write_text(other)
commands = [{"directory": str(directory), "file": str(path),
             "arguments": [str(celta), "cc", "-fcelta", "-DPROJECT", "-Wall", "-I", str(table),
                           "-c", str(path), "-o", "ignored.o"]} for path in (a, b)]
(directory / "compile_commands.json").write_text(json.dumps(commands))
messages = []


def send(method, params=None, request=None):
    data = {"jsonrpc": "2.0", "method": method, "params": params}
    if request is not None:
        data["id"] = request
    body = json.dumps(data).encode()
    messages.append(f"Content-Length: {len(body)}\r\n\r\n".encode() + body)


def doc(path, version=None):
    data = {"uri": path.as_uri()}
    if version is not None:
        data["version"] = version
    return data


def change(path, data, version):
    send("textDocument/didChange", {"textDocument": doc(path, version),
                                    "contentChanges": [{"text": data}]})


def actions(line, column, request, kind="quickfix"):
    pos = {"line": line, "character": column}
    send("textDocument/codeAction", {"textDocument": doc(a), "range": {"start": pos, "end": pos},
                                     "context": {"diagnostics": [], "only": [kind]}}, request)


def at(name, occurrence=0):
    pos = -1
    for _ in range(occurrence + 1):
        pos = text.index(name, pos + 1)
    prefix = text[:pos]
    column = len(prefix.splitlines()[-1].encode("utf-16-le")) // 2
    return {"textDocument": doc(a), "position": {"line": prefix.count("\n"), "character": column}}


near = directory / "near.h"
types = """interface Read { int get(const Self* self); void put(Self* self, int v); }
typedef struct { int x; } In;
impl Read for In { int get(const Self* s) { return s.x; } void put(Self* s, int v) { s.x = v; } }
typedef struct { In in; struct { int anon; }; } Out;
generic<T> typedef struct { T item; } Box;
generic<T> impl Box<T> { T take(const Self* s) { return s.item; } }
#define LIMIT 4
"""
completions = [
    ("void f(Out* o) { o.", "}", {"in", "anon"}),
    ("void f(Out* o) { o.in.", "}", {"get", "put", "x"}),
    ("void f(const Out* o) { o->in.", "}", {"get", "x"}),
    ("void f(Box<In>* b) { b.take().", "}", {"get", "put", "x"}),
    ("void f(In v) { (void)(v).", "}", {"get", "put", "x"}),
    ("impl Out { int k(const Self* s) { s.in.", "} }", {"get", "x"}),
    ("impl Out { int k(Self* s) { (*s).in.", "} }", {"get", "put", "x"}),
    ("generic<T> impl Box<T> { int k(Self* s) { s.", "} }", {"take", "item"}),
    ("generic<T: Read> int k(T* v) { v.", "}", {"get", "put"}),
    ("Read make(void); void f(void) { auto r = make(); r.", "}", {"get", "put"}),
    ("int f(int first) { return fir", "}", {"first"}),
    ("int f(void) { return LIM", "}", {"LIMIT"}),
    ("int known(void); int f(void) { return kno", "}", {"known"}),
]


def complete(request):
    for i, (before, after, _) in enumerate(completions):
        path = directory / f"complete{i}.c"
        send("textDocument/didOpen", {"textDocument": dict(doc(path, 1), languageId="celta",
                                                           text=types + before + after + "\n")})
        position = {"line": types.count("\n"), "character": len(before)}
        send("textDocument/completion", {"textDocument": doc(path), "position": position}, request + i)


send("initialize", {"capabilities": {}, "rootUri": directory.as_uri()}, 1)
send("initialized", {})
for path in (a, b, header, unlisted):
    send("textDocument/didOpen", {"textDocument": dict(doc(path, 1), languageId="c", text=path.read_text())})
send("textDocument/definition", at("find(KEY"), 2)
send("textDocument/definition", at("Writer", 0), 3)  # impl std::Writer for Sink
send("textDocument/definition", at("Writer", 1), 8)  # implicit interface parameter
send("textDocument/definition", at("Bytes", 1), 9)   # qualified type std::Bytes
send("textDocument/hover", at("find(KEY"), 4)
send("textDocument/hover", at("Writer", 0), 10)
send("textDocument/hover", at("Bytes", 1), 11)
send("textDocument/hover", at("Writer", 1), 25)
send("textDocument/hover", at("IOResult"), 26)
send("textDocument/hover", at("write_all"), 33)
send("textDocument/hover", at("n++"), 35)
send("textDocument/definition", at("n++"), 36)
send("textDocument/references", dict(at("n;"), context={"includeDeclaration": False}), 37)
send("textDocument/hover", at("at(0)"), 38)
send("textDocument/hover", at("text_equal"), 39)
send("textDocument/hover", at("stream"), 46)
send("textDocument/definition", at("KEY"), 44)
send("textDocument/hover", at("KEY"), 45)
send("textDocument/semanticTokens/full", {"textDocument": doc(a)}, 17)
send("textDocument/references", dict(at("Writer"), context={"includeDeclaration": True}), 18)
send("textDocument/implementation", at("Writer", 1), 19)
send("textDocument/documentSymbol", {"textDocument": doc(a)}, 20)
send("workspace/symbol", {"query": "impl writer"}, 21)
send("textDocument/completion", at("find(KEY"), 22)
send("textDocument/completion", at("Writer"), 23)
send("textDocument/definition", {"textDocument": doc(a), "position": {"line": 0, "character": 0}}, 12)
send("textDocument/hover", {"textDocument": doc(unlisted), "position": {"line": 0, "character": 0}}, 13)
send("textDocument/formatting", {"textDocument": doc(a), "options": {"tabSize": 9, "insertSpaces": False}}, 5)
# Already-formatted file produces empty edits.
formatted = subprocess.check_output([celta, "format", "-"], text=True, input=text)
assert "self.n++" in formatted
change(a, formatted, 2)
send("textDocument/formatting", {"textDocument": doc(a), "options": {"tabSize": 2, "insertSpaces": True}}, 14)
# Stale version and incremental change (with range) are ignored.
change(a, "int broken( {", 1)
send("textDocument/didChange", {
    "textDocument": doc(a, 3),
    "contentChanges": [{"range": {"start": {"line": 0, "character": 0}, "end": {"line": 0, "character": 1}}, "text": "x"}],
})
# Syntax error formatting returns an LSP error.
change(a, "int broken( {", 4)
send("textDocument/formatting", {"textDocument": doc(a), "options": {"tabSize": 2, "insertSpaces": True}}, 15)
# Formatting with no trailing newline and UTF-16 characters on the last line.
no_nl = "int f(void) { /* á🚀 */ return 1; }"
change(a, no_nl, 5)
send("textDocument/formatting", {"textDocument": doc(a), "options": {"tabSize": 2, "insertSpaces": True}}, 16)
# Warning severity check (-Wall unused variable).
change(a, text.replace("return *t.find(KEY)", "int unused_var = 0; return *t.find(KEY)"), 6)
send("textDocument/definition", at("find(KEY"), 41)
# Missing member error + restore.
change(a, text.replace("find(KEY)", "missing(KEY)"), 7)
send("textDocument/definition", at("find(KEY"), 24)
change(a, text, 8)
send("textDocument/didClose", {"textDocument": doc(header)})
send("textDocument/definition", at("find(KEY"), 6)
partial = """#include <std/io.h>
typedef struct { int value; } Input;
impl std::Reader for Input { /* 🚀 */ }
impl std::Clock for Input {
  std::Status wall_ms(Self* self, int64_t* ms) { return std::OK; }
}
void test(void) { std::read_all }
interface Values {
  int get(const Self* self);
  void reset(Self* self);
}
impl Values for Input {}
generic<T> typedef struct { T* item; } Slot;
generic<T>
impl Values for Slot<T> {}
"""
change(a, partial, 9)
send("textDocument/hover", {"textDocument": doc(a), "position": {"line": 6, "character": 24}}, 27)
actions(2, 3, 28)
actions(4, 7, 29)
actions(2, 3, 30, "refactor")
actions(1, 0, 31)
actions(11, 0, 34)
actions(14, 0, 40)
change(a, text, 10)
actions(2, 3, 32)
# Closing a.c publishes empty diagnostics for it.
send("textDocument/didClose", {"textDocument": doc(a)})
complete(100)
# A burst is analyzed once, and what asks about a version that is gone hears it.
for version in range(20, 30):
    change(b, other.replace("return t;", f"return t + {version} + nothing;"), version)
    send("textDocument/semanticTokens/full", {"textDocument": doc(b)}, 200 + version)
# A header without a command takes the include paths of a source beside it.
near.write_text('#include "find.h"\nstatic inline PositionIndex* same(PositionIndex* t) { return t; }\n')
send("textDocument/didOpen", {"textDocument": dict(doc(near, 1), languageId="celta", text=near.read_text())})
send("textDocument/hover", {"textDocument": doc(near), "position": {"line": 1, "character": 32}}, 43)
send("shutdown", None, 7)
send("exit")
result = subprocess.run([celta, "lsp", directory], input=b"".join(messages),
                        cwd=directory, stdout=subprocess.PIPE, timeout=25)
assert result.returncode == 0, result
answers, errors, reports = {}, {}, []
raw = result.stdout
while raw:
    fields, raw = raw.split(b"\r\n\r\n", 1)
    size = int(fields.split(b":", 1)[1])
    msg = json.loads(raw[:size])
    raw = raw[size:]
    if "id" in msg:
        if "result" in msg:
            answers[msg["id"]] = msg["result"]
        else:
            errors[msg["id"]] = msg["error"]
    elif msg["method"] == "textDocument/publishDiagnostics":
        reports.append(msg["params"])
assert answers[2]["uri"].endswith("/find.h") and answers[6] == answers[2], answers
assert answers[3]["uri"].endswith("/std/io.h"), answers
assert answers[8]["uri"].endswith("/std/io.h"), answers
assert answers[9]["uri"].endswith("/std/span.h"), answers
find = answers[4]["contents"]["value"]
assert "find(" in find and "find : const unsigned int *" in find, find
writer = answers[10]["contents"]
assert writer == answers[25]["contents"] and writer["kind"] == "markdown", writer
assert all(part in writer["value"] for part in ("interface std::Writer", "write(", "std::Bytes src",
                                                "A buffered writer copies")), writer
assert all(part in answers[11]["contents"]["value"] for part in ("Bytes", "data", "len")), answers[11]
result = answers[26]["contents"]["value"]
assert "size_t count;" in result and "std::Status status;" in result and "zero bytes moved" in result, result
read = answers[27]["contents"]["value"]
assert all(part in read for part in ("Reader* reader", "std::read_all(", "reader", "pending", "WOULD_BLOCK")), read
write = answers[33]["contents"]["value"]
assert "Writer* writer" in write and "WOULD_BLOCK" in write, write
assert answers[35] and "int n" in answers[35]["contents"]["value"], answers[35]
assert answers[36]["range"]["start"] == at("n;")["position"], answers[36]
assert answers[37] == [{"uri": a.as_uri(), "range": answers[35]["range"]}], answers[37]
assert "`PTRDIFF_MAX`" in answers[38]["contents"]["value"], answers[38]
assert "embedded zeros" in answers[39]["contents"]["value"], answers[39]
stream = answers[46]["contents"]["value"]
assert "stream" in stream and "value of the parameter" not in stream, stream
assert answers[1]["capabilities"]["codeActionProvider"]["codeActionKinds"] == ["quickfix"]
assert not answers[30] and not answers[31] and not answers[32]
lines = partial.splitlines(keepends=True)
for request in (40, 34, 29, 28):
    action, = answers[request]
    assert action["kind"] == "quickfix"
    change_doc, = action["edit"]["documentChanges"]
    assert change_doc["textDocument"] == doc(a, 9)
    edit, = change_doc["edits"]
    start, end = edit["range"]["start"], edit["range"]["end"]
    before = lines[start["line"]].encode("utf-16-le")[:2 * start["character"]]
    after = lines[end["line"]].encode("utf-16-le")[2 * end["character"]:]
    lines[start["line"]:end["line"] + 1] = [before.decode("utf-16-le") + edit["newText"] + after.decode("utf-16-le")]
fixed = "".join(lines).replace("void test(void) { std::read_all }", "")
assert "/* 🚀 */" in fixed and fixed.count("wall_ms(") == 1 and fixed.count("__builtin_trap();") == 6, fixed
assert "get(const Self* self)" in fixed and "void reset(Self* self)" in fixed, fixed
a.write_text(fixed)
subprocess.run([celta, "check", a], check=True)
legend = answers[1]["capabilities"]["semanticTokensProvider"]["legend"]
data = answers[17]["data"]
tokens = {}
line = column = 0
for i in range(0, len(data), 5):
    dy, dx, length, kind, flags = data[i:i+5]
    line += dy
    column = dx if dy else column + dx
    assert (line, column) not in tokens
    tokens[line, column] = (legend["tokenTypes"][kind], length, flags)
for name, expected in [("Writer", ("interface", 6, 2)), ("write(Self", ("method", 5, 1)),
                       ("n++", ("property", 1, 0)),
                       ("find(KEY", ("method", 4, 0)), ("W>", ("typeParameter", 1, 1))]:
    pos = at(name)["position"]
    assert tokens[pos["line"], pos["character"]] == expected, tokens
literal = at('b""')["position"]
assert (literal["line"], literal["character"]) not in tokens, tokens
assert len(answers[18]) == 3 and answers[3] in answers[18], answers[18]
assert len(answers[19]) == 1 and answers[19][0]["range"]["start"] == at("Writer")["position"]
assert {"impl Writer", "write", "test"} <= {s["name"] for s in answers[20]}, answers[20]
assert [s["location"] for s in answers[21]] == answers[19]
assert {"entries", "find"} <= {item["label"] for item in answers[22]}, answers[22]
assert any(item["label"] == "Writer" and item["kind"] == 8 for item in answers[23])
assert answers[24] is None
assert answers[12] is None and answers[13] is None, (answers[12], answers[13])
assert answers[5][0]["newText"] == formatted
assert answers[14] == [], answers[14]
assert 15 in errors, errors
assert answers[16][0]["range"]["end"]["line"] == 0, answers[16]
assert answers[16][0]["range"]["end"]["character"] == len(no_nl.encode("utf-16-le")) // 2, answers[16]
for i, (before, _, expected) in enumerate(completions):
    labels = {item["label"] for item in answers[100 + i]}
    assert expected <= labels and (before[-1] not in ".>" or expected == labels), (before, labels)
second = [r for r in reports if r["uri"] == b.as_uri()]
assert len(second) == 2 and not second[0]["diagnostics"] and second[1]["version"] == 29, second
assert all(errors[220 + i]["code"] == -32801 for i in range(9)) and answers[229]["data"], errors
assert "same(" in answers[43]["contents"]["value"], answers[43]
assert [r["diagnostics"] for r in reports if r["uri"] == near.as_uri()] == [[]], reports
assert answers[44]["uri"] == header.as_uri() and "#define KEY 1" in answers[45]["contents"]["value"], answers[45]
first = [r for r in reports if r["uri"] == a.as_uri()]
assert not first[0]["diagnostics"] and not first[-1]["diagnostics"], first
# A warning says its option and covers the whole name.
unused, = [d for r in first for d in r["diagnostics"] if "unused_var" in d["message"]]
assert unused["severity"] == 2 and unused["code"] == "-Wunused-variable", unused
assert unused["range"]["end"]["character"] - unused["range"]["start"]["character"] == len("unused_var"), unused
a.write_text(text.replace("find(KEY)", "missing(KEY)"))
check = subprocess.run([celta, "check", a, "-DPROJECT", "-I", table], text=True, capture_output=True)
assert check.returncode == 1 and "no member named 'missing'" in check.stderr
assert any("no member named 'missing'" in d["message"] and d["message"] in check.stderr
           for r in first for d in r["diagnostics"]), first
# a.c must recover to clean diagnostics before it closes.
assert not first[-2]["diagnostics"], first[-2]
assert not (directory / "ignored.o").exists()

# Error paths: missing compile_commands.json and EOF without shutdown.
empty_dir = directory / "empty"
empty_dir.mkdir()
missing_db = subprocess.run([celta, "lsp", empty_dir], input=b"", capture_output=True, timeout=10)
assert missing_db.returncode == 1, missing_db
eof_no_shutdown = subprocess.run([celta, "lsp", directory], input=messages[0], capture_output=True, timeout=10)
assert eof_no_shutdown.returncode == 1, eof_no_shutdown
