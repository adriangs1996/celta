local M = {}

function M.check()
  local health = vim.health
  local status = require("celta").status(vim.fn.bufnr("#") > 0 and vim.fn.bufnr("#") or 0)
  health.start("celta")
  if not status.ready then
    health.error("setup() has not run", { "With lazy.nvim, add `opts = {}` to the plugin" })
  end
  if status.celta then
    local result = vim.system({ status.celta, "--version" }, { text = true }):wait()
    health.ok(status.celta .. ": " .. vim.trim(result.stdout or ""))
  else
    health.error("celta is not installed", { "Run ./install.sh in the sources of Celta", "Or set `celta` in the options" })
  end
  if status.parser and pcall(vim.treesitter.language.add, "celta", { path = status.parser }) then
    health.ok("parser: " .. status.parser)
  else
    health.error("no Tree-sitter parser", { "Run :Lazy build celta, which needs a C compiler" })
  end
  if status.build_dir then
    health.ok("commands of the project: " .. status.build_dir .. "/compile_commands.json")
  elseif vim.lsp.get_clients({ name = "celta" })[1] then
    health.ok("the server of the project that led here answers")
  else
    health.warn("no compile_commands.json for " .. status.root .. ", so the server uses default options", {
      "Configure the project with CMake and CMAKE_EXPORT_COMPILE_COMMANDS, or run `celta init`",
    })
  end
end

return M
