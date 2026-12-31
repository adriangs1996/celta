if vim.treesitter.language_version < 15 then
  print("Neovim lacks Tree-sitter ABI 15, skipping editor session")
  return
end
vim.opt.runtimepath:prepend(vim.env.CELTA_PLUGIN)
local root = vim.env.CELTA_ROOT
local parser_path = vim.env.CELTA_PARSER
local celta_bin = vim.env.CELTA_BIN
if celta_bin == "" then celta_bin = nil end
if celta_bin then
  celta_bin = vim.fn.fnamemodify(celta_bin, ":p")
  assert(vim.fn.executable(celta_bin) == 1, celta_bin)
end

local celta = require("celta")
celta.setup({
  parser = parser_path,
  celta = celta_bin,
  lsp = false,
  format_on_save = false,
})

for _, qname in ipairs({ "highlights", "indents", "folds", "locals" }) do
  local ok, q = pcall(vim.treesitter.query.get, "celta", qname)
  assert(ok and q, "failed to load query: " .. qname)
end

local files = {
  root .. "/examples/panel.c",
  root .. "/tests/celta/types/pair.c",
  root .. "/tests/celta/grammar/names.c",
  root .. "/tests/celta/duplex.c",
  root .. "/tests/celta/span.c",
  root .. "/tests/celta/namespaces/qualified.c",
  root .. "/tests/celta/methods/type.c",
  root .. "/tests/celta/methods/braces.c",
  root .. "/tests/celta/table/find.c",
  root .. "/tests/celta/cmake/panel.c",
  root .. "/tests/celta/consumer/module.c",
  root .. "/tests/celta/effects/client.c",
  root .. "/tests/celta/std/collections.c",
  root .. "/tests/celta/std/io.c",
  root .. "/tests/celta/std/task.c",
}
for _, f in ipairs(vim.fn.glob(root .. "/include/std/*.h", false, true)) do
  table.insert(files, f)
end

for _, f in ipairs(files) do
  local src = table.concat(vim.fn.readfile(f), "\n") .. "\n"
  local p = vim.treesitter.get_string_parser(src, "celta")
  assert(not p:parse()[1]:root():has_error(), "tree-sitter ERROR in " .. f)
end

local function check_highlights(path, expected)
  local buf = vim.api.nvim_create_buf(false, true)
  vim.api.nvim_buf_set_lines(buf, 0, -1, false, vim.fn.readfile(path))
  vim.api.nvim_set_option_value("filetype", "c", { buf = buf })
  vim.treesitter.start(buf, "celta")
  local p = vim.treesitter.get_parser(buf, "celta")
  local r = p:parse()[1]:root()
  local hl = vim.treesitter.query.get("celta", "highlights")
  local seen = {}
  for id, node in hl:iter_captures(r, buf, 0, -1) do
    seen[vim.treesitter.get_node_text(node, buf) .. ":" .. "@" .. hl.captures[id]] = true
  end
  for _, key in ipairs(expected) do
    assert(seen[key], "missing highlight " .. key .. " in " .. path)
  end
end

check_highlights(root .. "/examples/panel.c", {
  [[b"\x07\x2a":@string]],
  [[\x07:@string.escape]],
  "namespace:@keyword",
  "panel:@module",
  "writer:@variable.parameter",
  "impl:@keyword",
  "for:@keyword",
  "Self:@type.builtin",
  "std:@module",
  "Writer:@type",
  "write:@function.method",
  "send:@function.call",
  "auto:@type.builtin",
})

check_highlights(root .. "/include/std/io.h", {
  "generic:@keyword",
  "interface:@keyword.type",
  "Reader:@type.definition",
  "Writer:@type.definition",
  "read:@function.method",
})

if celta_bin then
  local buf = vim.api.nvim_create_buf(false, true)
  vim.api.nvim_buf_set_lines(buf, 0, -1, false, {
    "namespace a{generic<T>int id(T x){if(x)return x;return 0;}}",
  })
  assert(celta.format(buf, { celta = celta_bin }), "celta.format failed")
  local out = table.concat(vim.api.nvim_buf_get_lines(buf, 0, -1, false), "\n")
  assert(out:find("namespace a {", 1, true), "unexpected formatted output: " .. out)
  assert(out:find("if (x) {", 1, true), "expected inserted braces: " .. out)
end

if not celta_bin then return end
local project = vim.env.CELTA_TMP .. "/mixed project"
vim.fn.mkdir(project, "p")
local function source(name, lines)
  local path = project .. "/" .. name
  vim.fn.writefile(lines, path)
  return path
end
local plain = source("plain.c", { "int plain(void){return 1;}" })
local native = source("panel.c", {
  "#include <std/vector.h>",
  "int main(void){std::Vector<int> v = {}; return v.missing(0) != nullptr;}",
})
local inferred = source("other.c", { "int value(void){return 42;}" })
local literal = source("literal.c", { 'auto msg = b"abc";' })
local ordinary = source("ordinary.c", { 'const char* msg = "b"; // b"abc"' })
local cpp = source("ordinary.h", { "namespace panel {", "std::string title;", "}" })
local header = source("writer.h", {
  "interface Writer {",
  "  int write(Self* self);",
  "}",
})
-- Neither header has Celta syntax. The sources beside them tell the language.
vim.fn.mkdir(project .. "/native/include", "p")
local module = source("native/module.c", { "int module(void){return 1;}" })
local beside = source("native/include/plain.h", { "typedef struct { int n; } Plain;" })
local mixed = source("mixed.h", { "typedef struct { int n; } Mixed;" })
source("compile_commands.json", { vim.json.encode({
  { file = plain, directory = project, command = "cc -std=c23 -c plain.c" },
  { file = native, directory = project, arguments = { celta_bin, "cc", "-fcelta", "-c", native } },
  { file = "other.c", directory = project, command = "celta cc -fcelta -c other.c" },
  { file = module, directory = project, arguments = { celta_bin, "cc", "-fcelta", "-c", module } },
}) })
celta.setup({ parser = parser_path, celta = parser_path and celta_bin or nil, build_dir = project })

vim.cmd("filetype on")
local function open(file)
  vim.cmd.edit(vim.fn.fnameescape(file))
  local buf = vim.api.nvim_get_current_buf()
  local hooks = vim.api.nvim_get_autocmds({ group = "CeltaEditor", buffer = buf, event = "BufWritePre" })
  return buf, #hooks
end

local buf, hooks = open(cpp)
assert(vim.bo[buf].filetype ~= "celta")
assert(hooks == 0 and #vim.lsp.get_clients({ bufnr = buf }) == 0, "C++ header claimed by celta")
buf = open(ordinary)
assert(vim.bo[buf].filetype == "c", "mistook C string or comment for byte literal")
buf = open(literal)
assert(vim.bo[buf].filetype == "celta", "missed byte literal in unlisted source")
buf = open(mixed)
assert(vim.bo[buf].filetype ~= "celta", "header of a mixed folder claimed by celta")
buf = open(beside)
assert(vim.bo[buf].filetype == "celta", "missing Celta header beside Celta sources")
buf, hooks = open(plain)
assert(vim.bo[buf].filetype == "c")
assert(hooks == 0 and #vim.lsp.get_clients({ bufnr = buf }) == 0, "C23 file claimed by celta")
vim.cmd("silent write")
assert(vim.fn.readfile(plain)[1] == "int plain(void){return 1;}")
buf, hooks = open(native)
assert(vim.bo[buf].filetype == "celta")
assert(hooks == 1 and vim.treesitter.highlighter.active[buf], "missing Celta hooks")
assert(vim.wait(10000, function()
  for _, d in ipairs(vim.diagnostic.get(buf)) do
    if d.source == "celta" and d.message:find("no member named 'missing'", 1, true) then return true end
  end
end), vim.inspect(vim.diagnostic.get(buf)))
local client = assert(vim.lsp.get_clients({ name = "celta", bufnr = buf })[1])
local incomplete = "int main(void){std::Vector<int> v = {}; v."
vim.api.nvim_buf_set_lines(buf, 1, -1, false, { incomplete .. " }" })
local completion = assert(client:request_sync("textDocument/completion", {
  textDocument = vim.lsp.util.make_text_document_params(buf),
  position = { line = 1, character = #incomplete },
}, 5000, buf))
assert(vim.iter(completion.result):any(function(item) return item.label == "push" end),
  "missing Vector.push completion after v.")
for _, case in ipairs({
  { 'int main(void){return b"abc".', "len" },
  { 'int main(void){return b"abc".', "at" },
  { "namespace a::b { int f(void); } int g(void){return a::b::", "f" },
  { "namespace a::b { int f(void); } int g(void){return a::", "b" },
  { "namespace a { namespace b { int f(void); } int g(void){return b::", "f" },
  { "namespace a { extern int total; } int g(void){return a::", "total" },
  { "namespace a { typedef struct { int n; } T; impl T { int f(void); } } int g(void){return a::T::", "f" },
  { "generic<T> typedef struct { T n; } L; generic<T> impl L<T> { int f(void); } int g(void){return L<L<int>>::", "f" },
}) do
  vim.api.nvim_buf_set_lines(buf, 1, -1, false, { case[1] .. "f; }" })
  completion = assert(client:request_sync("textDocument/completion", {
    textDocument = vim.lsp.util.make_text_document_params(buf),
    position = { line = 1, character = #case[1] },
  }, 5000, buf))
  assert(vim.iter(completion.result):any(function(item) return item.label == case[2] end),
    "missing " .. case[2] .. " after " .. case[1] .. vim.inspect(completion))
end
vim.api.nvim_buf_set_lines(buf, 1, -1, false, {
  'int main(void){std::Vector<int> v = {}; return v.at(0) != nullptr || b"abc".len != 3;}',
})
vim.cmd("silent write")
assert(vim.system({ celta_bin, "format", "--check", native }):wait().code == 0, "format on save failed")
assert(vim.wait(10000, function() return #vim.diagnostic.get(buf) == 0 end), vim.inspect(vim.diagnostic.get(buf)))
buf, hooks = open(inferred)
assert(hooks == 1 and vim.lsp.buf_is_attached(buf, client.id), "missing -fcelta activation")
buf, hooks = open(header)
assert(vim.bo[buf].filetype == "celta" and vim.lsp.buf_is_attached(buf, client.id))
assert(vim.wait(5000, function()
  for _, token in ipairs(vim.lsp.semantic_tokens.get_at_pos(buf, 0, 10) or {}) do
    if token.type == "interface" and token.modifiers.declaration then return true end
  end
end), "missing semantic interface token in unlisted header")
assert(#vim.diagnostic.get(buf) == 0, vim.inspect(vim.diagnostic.get(buf)))
assert(client:supports_method("textDocument/codeAction", buf))
vim.api.nvim_buf_set_lines(buf, 0, -1, false, {
  "#include <std/io.h>",
  "typedef struct { int value; } Input;",
  "impl std::Reader for Input {",
  "",
  "}",
})
assert(vim.wait(5000, function()
  return vim.iter(vim.diagnostic.get(buf)):any(function(d)
    return d.message:find("missing operation std::Reader.read", 1, true)
  end)
end), "missing Reader diagnostic")
vim.api.nvim_win_set_cursor(0, { 3, 3 })
vim.lsp.buf.code_action({ apply = true, context = { only = { "quickfix" } } })
assert(vim.wait(5000, function()
  local code = table.concat(vim.api.nvim_buf_get_lines(buf, 0, -1, false), "\n")
  return code:find("std::IOResult read(", 1, true) and #vim.diagnostic.get(buf) == 0
end), vim.inspect(vim.diagnostic.get(buf)))
vim.bo[buf].modified = false
client:stop()
assert(vim.wait(5000, function() return client:is_stopped() end))
celta.setup({ parser = parser_path, celta = celta_bin, lsp = false })
for _, header in ipairs(vim.fn.glob(root .. "/include/std/*.h", false, true)) do
  buf, hooks = open(header)
  assert(hooks == 1 and vim.treesitter.highlighter.active[buf], "missing Celta hooks in " .. header)
end
print("Neovim Celta parser, queries, LSP and format on save OK")
