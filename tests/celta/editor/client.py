"""An editor that talks to `celta lsp`."""
import json
import os
import queue
import subprocess
import threading
import time

WAIT = 20


class Client:
    def __init__(self, celta, directory, cache=None):
        self.messages, self.reports, self.ids, self.versions = queue.Queue(), {}, 0, {}
        self.progress, self.shown = [], []
        # An editor knows nothing about the SDK.
        clean = {name: value for name, value in os.environ.items() if name not in ("CELTA_LLVM_ROOT", "SDKROOT")}
        clean["PATH"] = "/usr/bin:/bin"
        if cache:
            clean["CELTA_CACHE_DIR"] = str(cache)
        self.process = subprocess.Popen([celta, "lsp"], cwd=directory, env=clean,
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        threading.Thread(target=self.read, daemon=True).start()
        self.capabilities = self.ask("initialize", {"capabilities": {"window": {"workDoneProgress": True}},
                                                    "rootUri": directory.as_uri()})["capabilities"]
        self.send("initialized", {})

    def read(self):
        out = self.process.stdout
        while line := out.readline():
            size = int(line.split(b":")[1])
            assert out.readline() == b"\r\n"
            self.messages.put(json.loads(out.read(size)))

    def send(self, method, params, request=None):
        data = {"jsonrpc": "2.0", "method": method, "params": params}
        if request is not None:
            data["id"] = request
        body = json.dumps(data).encode()
        self.process.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.process.stdin.flush()

    def until(self, wanted):
        end = time.monotonic() + WAIT
        while True:
            message = self.messages.get(timeout=max(0.01, end - time.monotonic()))
            if message.get("method") == "textDocument/publishDiagnostics":
                self.reports[message["params"]["uri"]] = message["params"]
            if message.get("method") == "$/progress":
                self.progress.append(message["params"]["value"])
            if message.get("method") == "window/showMessage":
                self.shown.append(message["params"]["message"])
            if wanted(message):
                return message

    def post(self, method, params):
        self.ids += 1
        self.send(method, params, self.ids)
        return self.ids

    def answer(self, request):
        return self.until(lambda m: m.get("id") == request and "method" not in m)

    def ask(self, method, params):
        message = self.answer(self.post(method, params))
        assert "result" in message, message
        return message["result"]

    def open(self, path):
        self.versions[path] = 1
        self.send("textDocument/didOpen", {"textDocument": {
            "uri": path.as_uri(), "languageId": "celta", "version": 1, "text": path.read_text()}})

    def change(self, path, text):
        self.versions[path] += 1
        self.send("textDocument/didChange", {
            "textDocument": {"uri": path.as_uri(), "version": self.versions[path]},
            "contentChanges": [{"text": text}]})

    def close(self, path):
        self.send("textDocument/didClose", {"textDocument": {"uri": path.as_uri()}})

    def report(self, path, wanted=lambda problems: True):
        """The next problems of the file that match."""
        return self.until(lambda m: m.get("method") == "textDocument/publishDiagnostics"
                          and m["params"]["uri"] == path.as_uri()
                          and wanted(m["params"]["diagnostics"]))["params"]["diagnostics"]

    def finish(self):
        self.ask("shutdown", None)
        self.send("exit", None)
        assert self.process.wait(WAIT) == 0


def at(path, place, before="", **more):
    """Where the text is, after what comes before it."""
    whole = path.read_text()
    offset = whole.index(place, whole.index(before) + len(before) if before else 0)
    line = whole.count("\n", 0, offset)
    return {"textDocument": {"uri": path.as_uri()},
            "position": {"line": line, "character": offset - (whole.rfind("\n", 0, offset) + 1)}, **more}


def eventually(check):
    """The index follows the disk on its own time."""
    end = time.monotonic() + WAIT
    while not (result := check()):
        assert time.monotonic() < end, "it never happened"
        time.sleep(0.05)
    return result
