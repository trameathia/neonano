-- Example neonano config. Copy to ~/.config/neonano/init.lua

-- Options ------------------------------------------------------------------
nn.opt.number = true
nn.opt.tabsize = 4
nn.opt.expandtab = true
nn.opt.cursorline = true
nn.opt.scrolloff = 4
-- nn.opt.osc52 = true          -- copy to the system clipboard over SSH
-- nn.opt.helpbar = false       -- hide the two shortcut lines once you know them

-- Theme --------------------------------------------------------------------
nn.colorscheme("neon")
nn.hl("comment", { fg = "#7f8c98", italic = true })   -- tweak any group

-- Keys ---------------------------------------------------------------------
-- nn.use_modern_keys()          -- Ctrl-C/V/X/Z/Y/Q instead of nano's keys
nn.keymap("F5", function() nn.cmd("sh make") end, "Build with make")
nn.keymap("F9", function()
  local ft, path = nn.filetype(), nn.path()
  if not path then return nn.message("Save the file first", true) end
  local runners = { python = "python3", lua = "lua", sh = "bash", javascript = "node" }
  local r = runners[ft]
  if r then nn.cmd("sh " .. r .. " '" .. path .. "'") else nn.message("Don't know how to run " .. ft) end
end, "Run current file")

-- Per-language settings ---------------------------------------------------
nn.on("BufEnter", function()
  local ft = nn.filetype()
  if ft == "go" or ft == "make" then nn.opt.expandtab = false
  elseif ft == "lua" or ft == "javascript" or ft == "typescript" then nn.opt.tabsize = 2
  else nn.opt.tabsize = 4; nn.opt.expandtab = true end
end)

-- Trim trailing whitespace when saving code
nn.on("BufWritePre", function() nn.cmd("trim") end, { filetype = "python" })

-- Format on save with the language server (if one is running)
-- nn.on("BufWritePre", function() nn.lsp.format() end, { filetype = "rust" })

-- Commands -----------------------------------------------------------------
nn.command("date", function() nn.insert(os.date("%Y-%m-%d")) end, "Insert today's date")

-- Language servers --------------------------------------------------------
-- nn.lsp.setup("python", { cmd = { "pylsp" } })
-- nn.lsp.setup("c", { cmd = { "clangd", "--background-index" } })
