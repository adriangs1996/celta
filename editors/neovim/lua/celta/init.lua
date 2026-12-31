local M = {}

local defaults = {
  celta = nil,
  parser = nil,
  build_dir = nil,
  -- Nothing means yes, unless LazyVim formats already.
  format_on_save = nil,
  lsp = true,
  filetypes = { "celta" },
}

local function plugin_root()
  local src = debug.getinfo(1, "S").source
  if src:sub(1, 1) == "@" then
    return vim.fs.dirname(vim.fs.dirname(vim.fs.dirname(src:sub(2))))
  end
  return nil
end

local function is_executable(path)
  return path and path ~= "" and vim.fn.executable(path) == 1
end

local function find_root(bufnr)
  local name = vim.api.nvim_buf_get_name(bufnr)
  local start = name ~= "" and vim.fs.dirname(name) or vim.fn.getcwd()
  local markers = { "compile_commands.json", ".git" }
  local found = vim.fs.find(markers, { path = start, upward = true })[1]
  return found and vim.fs.dirname(found) or start
end

local function has_celta_syntax(bufnr)
  -- std/status.h alone reads like a C++ header.
  if vim.api.nvim_buf_get_name(bufnr):match("/include/std/[%w_]+%.h$") then return true end
  local lines = vim.api.nvim_buf_get_lines(bufnr, 0, math.min(200, vim.api.nvim_buf_line_count(bufnr)), false)
  local cpp = vim.api.nvim_buf_get_name(bufnr):match("%.h$") or vim.bo[bufnr].filetype == "cpp"
  for _, line in ipairs(lines) do
    if (not cpp and line:match("^%s*namespace%s+[%a_][%w_:]*%s*{"))
      or line:match("^%s*interface%s+[%a_][%w_]*%s*{")
      or line:match("^%s*impl%s+[%a_].*{")
      or line:match("^%s*generic%s*<")
      or line:match('^[^"/]*%f[%w_]b"')
      or line:match('^%s*#%s*include%s*[<"]std/')
      or (not cpp and line:match("^%s*[%w_]+::[%w_]+"))
    then
      return true
    end
  end
  return false
end

local function resolve_celta(opts)
  if opts.celta then
    return is_executable(opts.celta) and opts.celta or nil
  end
  -- Resolve tools relative to the installed plugin, never to the file being opened.
  local runtime = plugin_root()
  if runtime then
    local source = vim.fs.basename(vim.fs.dirname(runtime)) == "editors"
    local paths = source and {
      "../../.toolchain/bin/celta", "../../build/celta/bin/celta",
      "../../build/debug/bin/celta", "../../build/release/bin/celta",
    } or { "../../../bin/celta" }
    for _, relative in ipairs(paths) do
      local path = vim.fs.normalize(runtime .. "/" .. relative)
      if is_executable(path) then return path end
    end
  end
  -- A desktop program does not have the PATH of the shell.
  for _, name in ipairs({ "celta", vim.fs.normalize("~/.local/bin/celta") }) do
    local path = vim.fn.exepath(name)
    if path ~= "" then return path end
  end
end

-- `celta lsp` knows where the commands of a project can be.
local function find_database(opts, root)
  if vim.uv.fs_stat(root .. "/compile_commands.json") then return root end
  local celta = resolve_celta(opts)
  local result = celta and vim.system({ celta, "lsp", "--where", root }, { text = true }):wait()
  return result and result.code == 0 and vim.trim(result.stdout) or nil
end

local function resolve_build_dir(opts, root)
  if type(opts.build_dir) == "function" then
    local dir = opts.build_dir(root)
    if dir then return dir, true end
  end
  if type(opts.build_dir) == "string" then
    return opts.build_dir, true
  end
  return find_database(opts, root)
end

local databases = {}

local function read_database(build_dir)
  if not build_dir then return nil end
  local path = build_dir .. "/compile_commands.json"
  local stat = vim.uv.fs_stat(path)
  if not stat then return nil end
  local cache = databases[path]
  if not cache or cache.size ~= stat.size or cache.ino ~= stat.ino or not vim.deep_equal(cache.mtime, stat.mtime) then
    local ok, entries = pcall(function()
      return vim.json.decode(table.concat(vim.fn.readfile(path), "\n"))
    end)
    if not ok or type(entries) ~= "table" then return nil end
    cache = { size = stat.size, ino = stat.ino, mtime = stat.mtime, files = {}, folders = {} }
    for _, entry in ipairs(entries) do
      if type(entry) == "table" and type(entry.file) == "string" then
        local native = (type(entry.arguments) == "table" and vim.tbl_contains(entry.arguments, "-fcelta"))
          or (type(entry.command) == "string" and (" " .. entry.command .. " "):find("%s%-fcelta%s") ~= nil)
        local file = entry.file
        if file:sub(1, 1) ~= "/" and type(entry.directory) == "string" then
          file = entry.directory .. "/" .. file
        end
        file = vim.uv.fs_realpath(file) or vim.fs.normalize(file)
        if native then
          cache.files[file] = true
        end
        -- True for a folder whose C and C++ sources are all Celta.
        if file:match("%.c[cpx+]*$") then
          for folder in vim.fs.parents(file) do
            if cache.folders[folder] == false or (native and cache.folders[folder]) then break end
            cache.folders[folder] = native
          end
        end
      end
    end
    databases[path] = cache
  end
  return cache
end

local function compiled_as_celta(bufnr, build_dir, root)
  local database = read_database(build_dir)
  if not database then return false end
  local name = vim.api.nvim_buf_get_name(bufnr)
  name = vim.uv.fs_realpath(name) or name
  if database.files[name] then return true end
  if not name:match("%.h$") then return false end
  -- A header has no command, and the nearest sources tell its language.
  root = vim.uv.fs_realpath(root) or root
  for folder in vim.fs.parents(name) do
    if database.folders[folder] ~= nil then return database.folders[folder] end
    if folder == root then return false end
  end
  return false
end

local function resolve_parser(opts)
  if opts.parser and vim.uv.fs_stat(opts.parser) then
    return opts.parser
  end
  local root = plugin_root()
  if root then
    local grammar_dir = vim.fs.dirname(root) .. "/tree-sitter-celta"
    for _, ext in ipairs({ "so", "dylib" }) do
      local path = grammar_dir .. "/celta." .. ext
      if vim.uv.fs_stat(path) then
        return path
      end
    end
  end
  local runtime = vim.api.nvim_get_runtime_file("parser/celta.*", false)[1]
  return runtime
end

-- What :checkhealth shows.
function M.status(bufnr)
  local opts = M._opts or defaults
  local root = find_root(bufnr)
  return { celta = resolve_celta(opts), parser = resolve_parser(opts), root = root,
    build_dir = resolve_build_dir(opts, root), ready = M._opts ~= nil }
end

function M.build_parser(out_path)
  local root = plugin_root()
  if not root then
    return nil, "cannot locate celta plugin root"
  end
  -- The plugin has the grammar inside. The repository has it beside.
  local grammar = vim.uv.fs_stat(root .. "/src/parser.c") and root or vim.fs.dirname(root) .. "/tree-sitter-celta"
  local src_dir = grammar .. "/src"
  local parser_c = src_dir .. "/parser.c"
  if not vim.uv.fs_stat(parser_c) then
    return nil, "missing generated parser: " .. parser_c
  end
  local target = out_path or grammar .. (grammar == root and "/parser/celta.so" or "/celta.so")
  vim.fn.mkdir(vim.fs.dirname(target), "p")
  local cc = vim.env.CC or "cc"
  local res = vim.system(
    { cc, "-shared", "-fPIC", "-O2", "-I" .. src_dir, parser_c, "-o", target },
    { text = true }
  ):wait()
  if res.code ~= 0 then
    return nil, res.stderr
  end
  return target
end

local function client()
  return vim.lsp.get_clients({ name = "celta" })[1]
end

-- LazyVim formats with the server and has its own switch.
local function formats_on_save(opts, bufnr)
  if opts.format_on_save ~= nil then return opts.format_on_save end
  return not (_G.LazyVim and vim.lsp.get_clients({ name = "celta", bufnr = bufnr })[1])
end

function M.format(bufnr, opts)
  bufnr = bufnr or vim.api.nvim_get_current_buf()
  opts = opts or M._opts or defaults
  local celta = resolve_celta(opts)
  if not celta then
    return false
  end
  local lines = vim.api.nvim_buf_get_lines(bufnr, 0, -1, false)
  local input = table.concat(lines, "\n") .. "\n"
  local res = vim.system({ celta, "format", "-" }, { stdin = input, text = true }):wait()
  if res.code ~= 0 then
    vim.notify("celta format: " .. vim.trim(res.stderr or "failed"), vim.log.levels.WARN)
    return false
  end
  if res.stdout == input then
    return true
  end
  local view = vim.fn.winsaveview()
  local formatted = vim.split(res.stdout, "\n", { plain = true })
  if formatted[#formatted] == "" then
    table.remove(formatted, #formatted)
  end
  vim.api.nvim_buf_set_lines(bufnr, 0, -1, false, formatted)
  vim.fn.winrestview(view)
  return true
end

function M.setup(user_opts)
  local opts = vim.tbl_deep_extend("force", {}, defaults, user_opts or {})
  M._opts = opts

  local parser = resolve_parser(opts)
  local parser_ready = false
  if parser then
    parser_ready = pcall(vim.treesitter.language.add, "celta", { path = parser })
  end

  local group = vim.api.nvim_create_augroup("CeltaEditor", { clear = true })

  vim.api.nvim_create_user_command("CeltaFormat", function()
    M.format(vim.api.nvim_get_current_buf(), opts)
  end, { desc = "Format current buffer with celta format" })

  -- Detect before FileType so clangd and C formatters never attach to Celta.
  if vim.tbl_contains(opts.filetypes, "celta") then
    vim.filetype.add({ pattern = {
      [".*%.[ch]"] = function(_, buf)
        if not buf or buf < 0 then return end
        local root = find_root(buf)
        if has_celta_syntax(buf) or compiled_as_celta(buf, resolve_build_dir(M._opts, root), root) then
          return "celta"
        end
      end,
    } })
  end

  vim.api.nvim_create_autocmd("FileType", {
    group = group,
    pattern = opts.filetypes,
    callback = function(ev)
      local bufnr = ev.buf
      if ev.match == "cpp" and not ev.file:match("%.h$") then return end
      local root = find_root(bufnr)
      local build_dir, trusted = resolve_build_dir(opts, root)
      if ev.match ~= "celta" and not has_celta_syntax(bufnr) and not compiled_as_celta(bufnr, build_dir, root) then
        return
      end
      local celta = resolve_celta(opts)

      if parser_ready then
        pcall(vim.treesitter.start, bufnr, "celta")
      end

      if not celta then
        vim.notify_once("celta is not installed, so there is no language server. See :checkhealth celta",
          vim.log.levels.WARN)
      end

      if opts.format_on_save ~= false and celta then
        vim.api.nvim_clear_autocmds({ group = group, event = "BufWritePre", buffer = bufnr })
        vim.api.nvim_create_autocmd("BufWritePre", {
          group = group,
          buffer = bufnr,
          callback = function()
            if formats_on_save(opts, bufnr) then M.format(bufnr, opts) end
          end,
        })
      end

      if not opts.lsp or not celta then return end
      local std = not build_dir and vim.api.nvim_buf_get_name(bufnr):match("/include/std/[%w_]+%.h$")
      if std and client() then
        -- A definition led to this header. The project that asked for it knows it.
        vim.lsp.buf_attach_client(bufnr, client().id)
      elseif not build_dir or trusted or vim.secure.read(build_dir .. "/compile_commands.json") then
        -- Without commands the server says it and uses the default options.
        vim.lsp.start({
          name = "celta",
          cmd = { celta, "lsp", build_dir },
          root_dir = root,
          cmd_cwd = root,
          cmd_env = opts.cmd_env,
          flags = { debounce_text_changes = 50 },
          get_language_id = function() return "celta" end,
        }, { bufnr = bufnr })
      end
    end,
  })
end

return M
