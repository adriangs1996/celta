-- lazy.nvim runs this after it installs or updates the plugin.
local path, problem = require("celta").build_parser()
if not path then error(problem) end
