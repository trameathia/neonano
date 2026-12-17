-- Default options, colors, keybindings and commands.
-- Everything here can be overridden from ~/.config/neonano/init.lua.
local nn = nn
local map = nn.keymap

---------------------------------------------------------------------------
-- color schemes
---------------------------------------------------------------------------
nn.colorschemes = {}

nn.colorschemes.neon = function()
  local hl = nn.hl
  hl("normal", { fg = "default", bg = "default" })
  hl("comment", { fg = 245, italic = true })
  hl("keyword", { fg = 213, bold = true })
  hl("type", { fg = 81 })
  hl("string", { fg = 156 })
  hl("number", { fg = 215 })
  hl("constant", { fg = 215 })
  hl("preproc", { fg = 141 })
  hl("function", { fg = 117 })
  hl("operator", { fg = 203 })
  hl("selection", { bg = 238 })
  hl("search", { fg = 16, bg = 221 })
  hl("linenr", { fg = 240 })
  hl("linenr_current", { fg = 221, bold = true })
  hl("status", { fg = 16, bg = 213, bold = true })
  hl("status_inactive", { fg = 250, bg = 237 })
  hl("title", { fg = 16, bg = 81, bold = true })
  hl("tab", { fg = 16, bg = 81 })
  hl("tab_selected", { fg = 255, bg = 236, bold = true })
  hl("helpkey", { fg = 16, bg = 81, bold = true })
  hl("helptext", { fg = "default" })
  hl("message", { fg = 16, bg = 81, bold = true })
  hl("errormsg", { fg = 255, bg = 160, bold = true })
  hl("diag_error", { fg = 203 })
  hl("diag_warn", { fg = 221 })
  hl("diag_info", { fg = 81 })
  hl("diag_hint", { fg = 245 })
  hl("popup", { fg = 252, bg = 236 })
  hl("popup_selected", { fg = 16, bg = 213, bold = true })
  hl("popup_border", { fg = 81, bg = 236 })
  hl("whitespace", { fg = 238 })
  hl("separator", { fg = 240 })
  hl("cursorline", { bg = 235 })
end

-- classic: plain 16-color look, close to nano
nn.colorschemes.classic = function()
  local hl = nn.hl
  hl("normal", { fg = "default", bg = "default" })
  hl("comment", { fg = "cyan" })
  hl("keyword", { fg = "yellow", bold = true })
  hl("type", { fg = "green" })
  hl("string", { fg = "magenta" })
  hl("number", { fg = "red" })
  hl("constant", { fg = "red" })
  hl("preproc", { fg = "blue" })
  hl("function", { fg = "default" })
  hl("operator", { fg = "default" })
  hl("selection", { reverse = true })
  hl("search", { fg = "black", bg = "yellow" })
  hl("linenr", { fg = "gray" })
  hl("linenr_current", { fg = "yellow" })
  hl("status", { reverse = true })
  hl("status_inactive", { fg = "gray", reverse = true })
  hl("title", { reverse = true })
  hl("tab", { reverse = true })
  hl("tab_selected", { bold = true })
  hl("helpkey", { reverse = true })
  hl("helptext", {})
  hl("message", { reverse = true })
  hl("errormsg", { fg = "brightwhite", bg = "red", bold = true })
  hl("diag_error", { fg = "red" })
  hl("diag_warn", { fg = "yellow" })
  hl("diag_info", { fg = "blue" })
  hl("diag_hint", { fg = "gray" })
  hl("popup", { reverse = true })
  hl("popup_selected", { fg = "black", bg = "cyan", bold = true })
  hl("popup_border", { reverse = true })
  hl("whitespace", { fg = "gray" })
  hl("separator", { fg = "gray" })
  hl("cursorline", {})
end

function nn.colorscheme(name)
  local f = nn.colorschemes[name]
  if not f then error("no colorscheme '" .. tostring(name) .. "'") end
  f()
  nn.colors_name = name
  nn.redraw()
end

do
  local term = os.getenv("TERM") or ""
  if term:find("256") or os.getenv("COLORTERM") then nn.colorscheme("neon") else nn.colorscheme("classic") end
end

---------------------------------------------------------------------------
-- options
---------------------------------------------------------------------------
nn.opt.tabsize = 4
nn.opt.autoindent = true
nn.opt.mouse = true
nn.opt.helpbar = true
nn.opt.scrolloff = 2

---------------------------------------------------------------------------
-- Lua-implemented editing helpers
---------------------------------------------------------------------------
local function comment_string()
  local def = nn._syntax_defs[nn.filetype()]
  return def and (def.comment or def.line_comment)
end

local function selected_lines()
  local text, sl, sc, el, ec = nn.selection()
  if text then
    if ec == 0 and el > sl then el = el - 1 end
    return sl, el
  end
  local l = nn.cursor()
  return l, l
end

function nn.toggle_comment()
  local cs = comment_string()
  if not cs then nn.message("No comment syntax for this file type"); return end
  local s, e = selected_lines()
  local lines = nn.get_lines(0, s, e)
  local all = true
  local pat = "^%s*" .. cs:gsub("%p", "%%%0")
  for _, l in ipairs(lines) do
    if l:match("%S") and not l:match(pat) then all = false; break end
  end
  local minind
  for _, l in ipairs(lines) do
    if l:match("%S") then
      local ind = #l:match("^%s*")
      if not minind or ind < minind then minind = ind end
    end
  end
  minind = minind or 0
  for i, l in ipairs(lines) do
    if l:match("%S") then
      if all then
        lines[i] = l:gsub("^(%s*)" .. cs:gsub("%p", "%%%0") .. " ?", "%1", 1)
      else
        lines[i] = l:sub(1, minind) .. cs .. " " .. l:sub(minind + 1)
      end
    end
  end
  local line, col = nn.cursor()
  nn.set_lines(0, s, e, lines)
  nn.set_cursor(line, col)
end

local function move_lines(dir)
  local s, e = selected_lines()
  local n = nn.line_count()
  if (dir < 0 and s == 1) or (dir > 0 and e == n) then return end
  local line, col = nn.cursor()
  local block = nn.get_lines(0, s, e)
  if dir < 0 then
    local above = nn.get_line(0, s - 1)
    block[#block + 1] = above
    nn.set_lines(0, s - 1, e, block)
  else
    local below = nn.get_line(0, e + 1)
    table.insert(block, 1, below)
    nn.set_lines(0, s, e + 1, block)
  end
  nn.set_cursor(line + dir, col)
end
function nn.move_line_up() move_lines(-1) end
function nn.move_line_down() move_lines(1) end

function nn.duplicate_line()
  local s, e = selected_lines()
  local block = nn.get_lines(0, s, e)
  local line, col = nn.cursor()
  nn.set_lines(0, e + 1, e, block)
  nn.set_cursor(line + (e - s + 1), col)
end

function nn.show_help()
  local keys = {}
  for k, m in pairs(nn._keymaps) do keys[#keys + 1] = { k, m.desc ~= "" and m.desc or tostring(m.action) } end
  table.sort(keys, function(a, b) return a[2] < b[2] end)
  local lines = {
    "neonano " .. nn.version .. " - nano's simplicity, Neovim's extensibility",
    "",
    "Type to edit. Shortcuts: C- is Ctrl, M- is Alt (or Esc then key), S- is Shift.",
    "Run any command with ^T (e.g. 'w', 'e file', 'vsplit', 'set number', 'lua ...').",
    "Config lives in " .. nn.config_dir .. "/init.lua  (try the 'config' command)",
    "",
    "KEYS",
  }
  for _, k in ipairs(keys) do lines[#lines + 1] = string.format("  %-10s %s", k[1], k[2]) end
  lines[#lines + 1] = ""
  lines[#lines + 1] = "COMMANDS"
  local cmds = {}
  for name, c in pairs(nn._commands) do cmds[#cmds + 1] = { name, c.desc } end
  table.sort(cmds, function(a, b) return a[1] < b[1] end)
  for _, c in ipairs(cmds) do lines[#lines + 1] = string.format("  %-12s %s", c[1], c[2]) end
  nn.popup(lines, "Help  (Up/Down scroll, any other key closes)")
end

-- run a shell command, show output in a popup (async)
function nn.shell(cmdline, on_done)
  local out = {}
  local id, err = nn.spawn(nn.shell_cmd(cmdline), {
    on_stdout = function(d) out[#out + 1] = d end,
    on_stderr = function(d) out[#out + 1] = d end,
    on_exit = function(code)
      local text = table.concat(out)
      if on_done then return on_done(text, code) end
      local lines = nn.split((text:gsub("\r\n", "\n"):gsub("\n$", "")), "\n")
      if #lines == 1 and lines[1] == "" then lines = { "(no output)" } end
      lines[#lines + 1] = ""
      lines[#lines + 1] = "[exit " .. code .. "]"
      nn.popup(lines, cmdline)
    end,
  })
  if not id then nn.message(err, true) end
  return id
end

-- pipe the selection (or the whole buffer) through a shell command
function nn.filter(cmdline)
  local text, sl, sc, el, ec = nn.selection()
  local s, e = 1, nn.line_count()
  if text then s, e = sl, (ec == 0 and el > sl) and el - 1 or el end
  local input = table.concat(nn.get_lines(0, s, e), "\n") .. "\n"
  local out, errs = {}, {}
  local buf = nn.buf()
  local id, err = nn.spawn(nn.shell_cmd(cmdline), {
    on_stdout = function(d) out[#out + 1] = d end,
    on_stderr = function(d) errs[#errs + 1] = d end,
    on_exit = function(code)
      if code ~= 0 then nn.message("filter failed: " .. (table.concat(errs):match("[^\n]*") or code), true); return end
      local res = table.concat(out):gsub("\r\n", "\n"):gsub("\n$", "")
      nn.set_lines(buf, s, e, nn.split(res, "\n"))
      nn.message("Filtered " .. (e - s + 1) .. " line(s) through " .. cmdline)
    end,
  })
  if id then nn.send(id, input); nn.close_stdin(id) else nn.message(err, true) end
end

function nn.pick_buffer()
  local ids, items = {}, {}
  for _, id in ipairs(nn.buffers()) do
    ids[#ids + 1] = id
    items[#items + 1] = string.format("%3d  %s%s", id, nn.path(id) or "[New Buffer]", nn.modified(id) and " [+]" or "")
  end
  local i = nn.menu(items, "Buffers")
  if i then nn.show_buffer(ids[i]) end
end

---------------------------------------------------------------------------
-- key bindings (nano-compatible, plus modern extras)
---------------------------------------------------------------------------
-- file
map("C-g", nn.show_help, "Display help")
map("F1", nn.show_help, "Display help")
map("C-x", "quit", "Close window / exit")
map("C-o", "saveas", "Write out (save as)")
map("C-s", "save", "Save")
map("C-r", "insert_file", "Insert a file")
map("M-o", "open", "Open file in new tab")
map("M-b", nn.pick_buffer, "Switch buffer")
map("C-t", "command", "Run a command")
map("M-x", "command", "Run a command")
map("C-l", "refresh")
map("M-z", "suspend")
-- search
map("C-w", "search", "Search forward")
map("C-f", "search", "Search forward")
map("C-q", "search_back", "Search backward")
map("M-w", "search_next", "Next match")
map("F3", "search_next", "Next match")
map("M-q", "search_prev", "Previous match")
map("C-\\", "replace", "Replace")
map("M-r", "replace", "Replace")
-- editing
map("C-k", "cut", "Cut line or selection")
map("C-u", "paste", "Paste")
map("M-6", "copy", "Copy line or selection")
map("M-^", "copy", "Copy line or selection")
map("M-a", "mark", "Set mark")
map("C-^", "mark", "Set mark")
map("M-u", "undo", "Undo")
map("C-z", "undo", "Undo")
map("M-e", "redo", "Redo")
map("Enter", "newline")
map("C-j", "newline")
map("Tab", "tab")
map("S-Tab", "unindent")
map("M-}", "indent")
map("M-{", "unindent")
map("Bksp", "backspace")
map("C-h", "backspace")
map("Del", "delete")
map("C-d", "delete")
map("M-Bksp", "delete_word_left")
map("C-Del", "delete_word_right")
map("M-3", nn.toggle_comment, "Toggle comment")
map("M-Up", nn.move_line_up, "Move line up")
map("M-Down", nn.move_line_down, "Move line down")
map("M-d", nn.duplicate_line, "Duplicate line")
map("M-A", "select_all", "Select all")
-- movement
for k, a in pairs {
  Left = "left", Right = "right", Up = "up", Down = "down", Home = "home", End = "end",
  PgUp = "pageup", PgDn = "pagedown",
  ["C-b"] = "left", ["C-f"] = "search", ["C-p"] = "up", ["C-n"] = "down",
  ["C-a"] = "home", ["C-e"] = "end", ["C-y"] = "pageup", ["C-v"] = "pagedown",
  ["C-Left"] = "word_left", ["C-Right"] = "word_right", ["M-Left"] = "word_left", ["M-Right"] = "word_right",
  ["C-Home"] = "top", ["C-End"] = "bottom", ["M-\\"] = "top", ["M-/"] = "bottom",
  ["C-Up"] = "scroll_up", ["C-Down"] = "scroll_down", ["M--"] = "scroll_up", ["M-="] = "scroll_down",
  ["M-]"] = "matching_bracket", ["C-]"] = "matching_bracket",
  ["S-Left"] = "select_left", ["S-Right"] = "select_right", ["S-Up"] = "select_up", ["S-Down"] = "select_down",
  ["S-Home"] = "select_home", ["S-End"] = "select_end", ["S-PgUp"] = "select_pageup", ["S-PgDn"] = "select_pagedown",
  ["C-S-Left"] = "select_word_left", ["C-S-Right"] = "select_word_right",
  ["C-S-Home"] = "select_top", ["C-S-End"] = "select_bottom",
  Esc = "escape",
} do map(k, a) end
map("C-f", "search", "Search forward")
map("C-c", "cursor_pos", "Report cursor position")
map("C-_", "goto_line", "Go to line")
map("M-g", "goto_line", "Go to line")
map("M-/", "bottom")
-- windows and tabs
map("M-s", "split", "Split horizontally")
map("M-v", "vsplit", "Split vertically")
map("M-Tab", "window_next", "Next window")
map("F6", "window_next", "Next window")
map("S-F6", "window_prev", "Previous window")
map("M-t", "tab_new", "New tab")
map("M-.", "tab_next", "Next tab")
map("M->", "tab_next", "Next tab")
map("M-,", "tab_prev", "Previous tab")
map("M-<", "tab_prev", "Previous tab")
-- toggles (nano uses the same letters)
map("M-n", "toggle_numbers", "Toggle line numbers")
map("M-#", "toggle_numbers", "Toggle line numbers")
map("M-h", "toggle_helpbar", "Toggle help lines")
map("M-m", "toggle_mouse", "Toggle mouse")
map("M-y", "toggle_syntax", "Toggle syntax colors")
map("M-p", "toggle_whitespace", "Toggle whitespace display")
map("M-i", "toggle_autoindent", "Toggle auto indent")

-- ^_ is "go to line" in nano; keep that and use M-3 / M-; for comments
map("M-;", nn.toggle_comment, "Toggle comment")

nn.helpbar {
  { "^G", "Help" }, { "^O", "Write Out" }, { "^W", "Where Is" }, { "^K", "Cut" }, { "^T", "Command" }, { "^C", "Location" },
  { "^X", "Exit" }, { "^R", "Read File" }, { "^\\", "Replace" }, { "^U", "Paste" }, { "M-U", "Undo" }, { "^_", "Go To Line" },
}

-- Optional "modern" keys: Ctrl-C/V/X clipboard, Ctrl-Q quit, Ctrl-Y redo.
function nn.use_modern_keys()
  map("C-c", "copy", "Copy")
  map("C-v", "paste", "Paste")
  map("C-x", "cut", "Cut")
  map("C-q", "quit", "Quit")
  map("C-y", "redo", "Redo")
  map("C-z", "undo", "Undo")
  map("C-a", "select_all", "Select all")
  map("C-g", "goto_line", "Go to line")
  map("C-p", "command", "Command palette")
  map("C-e", "command", "Command palette")
  map("C-w", "quit", "Close window")
  map("C-o", "open", "Open file")
  map("C-n", "tab_new", "New tab")
  map("C-h", "replace", "Replace")
  map("F1", nn.show_help, "Help")
  nn.helpbar {
    { "^S", "Save" }, { "^O", "Open" }, { "^F", "Find" }, { "^H", "Replace" }, { "^P", "Command" }, { "F1", "Help" },
    { "^Q", "Quit" }, { "^C", "Copy" }, { "^X", "Cut" }, { "^V", "Paste" }, { "^Z", "Undo" }, { "^Y", "Redo" },
  }
end

---------------------------------------------------------------------------
-- commands (run with ^T)
---------------------------------------------------------------------------
local C = nn.command

C("w", function(a)
  if a ~= "" then
    -- write a copy to the given path
    local text = nn.get_text()
    local f, err = io.open(a, "wb")
    if not f then nn.message(err, true); return end
    f:write(text); f:close()
    nn.message("Wrote " .. a)
  else nn.action("save") end
end, "Save (or write a copy to FILE)")
C("saveas", function() nn.action("saveas") end, "Save under a new name")
C("q", function(_, bang) if bang then nn.quit(true) else nn.action("quit") end end, "Close window (q! quits without saving)")
C("wq", function() if nn.action("save") and not nn.modified() then nn.action("quit") end end, "Save and close")
C("x", function() nn.action("save"); if not nn.modified() then nn.action("quit") end end, "Save and close")
C("qa", function(_, bang) nn.quit(bang) end, "Quit everything (qa! discards changes)")
C("e", function(a) if a == "" then nn.action("open_here") else nn.open(a, "edit") end end, "Edit FILE in this window")
C("edit", function(a) nn.cmd("e " .. a) end, "Edit FILE in this window")
C("tabnew", function(a) if a == "" then nn.action("tab_new") else nn.open(a, "tab") end end, "Open FILE in a new tab")
C("tabe", function(a) nn.cmd("tabnew " .. a) end, "Open FILE in a new tab")
C("tabn", function() nn.action("tab_next") end, "Next tab")
C("tabp", function() nn.action("tab_prev") end, "Previous tab")
C("sp", function(a) if a == "" then nn.action("split") else nn.open(a, "split") end end, "Split horizontally [FILE]")
C("split", function(a) nn.cmd("sp " .. a) end, "Split horizontally [FILE]")
C("vs", function(a) if a == "" then nn.action("vsplit") else nn.open(a, "vsplit") end end, "Split vertically [FILE]")
C("vsplit", function(a) nn.cmd("vs " .. a) end, "Split vertically [FILE]")
C("close", function() nn.action("quit") end, "Close window")
C("ls", nn.pick_buffer, "List and switch buffers")
C("buffers", nn.pick_buffer, "List and switch buffers")
C("b", function(a) local id = tonumber(a); if id then nn.show_buffer(id) else nn.pick_buffer() end end, "Switch to buffer N")
C("goto", function(a)
  local l, c = a:match("^(%-?%d+)[,: ]?(%d*)")
  if l then nn.set_cursor(tonumber(l), c ~= "" and tonumber(c) - 1 or 0) end
end, "Go to LINE[,COL]")
C("set", function(a)
  if a == "" then
    local items = {}
    for _, n in ipairs(nn.opt_names()) do items[#items + 1] = string.format("%-14s %s", n, tostring(nn.get_opt(n))) end
    nn.popup(items, "Options"); return
  end
  for part in a:gmatch("%S+") do
    local k, v = part:match("^([%w_]+)=(.*)$")
    if k then
      nn.opt[k] = tonumber(v) or v
    elseif part:match("^no") and nn.get_opt(part:sub(3)) ~= nil then
      nn.opt[part:sub(3)] = false
    elseif part:match("%?$") then
      local n = part:sub(1, -2)
      nn.message(n .. " = " .. tostring(nn.get_opt(n)))
    elseif part:match("!$") then
      local n = part:sub(1, -2)
      nn.opt[n] = not nn.get_opt(n)
    else
      nn.opt[part] = true
    end
  end
end, "set OPT=VAL | OPT | noOPT | OPT! | OPT?")
C("lua", function(a)
  if a:sub(1, 1) == "=" then a = "return " .. a:sub(2) end
  local f, err = load(a, "=(command)")
  if not f then f, err = load("return " .. a, "=(command)") end
  if not f then nn.message(err, true); return end
  local res = table.pack(pcall(f))
  if not res[1] then nn.message(tostring(res[2]), true); return end
  if res.n > 1 then
    local parts = {}
    for i = 2, res.n do parts[#parts + 1] = nn.inspect(res[i]) end
    local text = table.concat(parts, ", ")
    if text:find("\n") then nn.popup(text, "lua") else nn.message(text) end
  end
end, "Run Lua code (lua =expr prints)")
C("help", nn.show_help, "Show help")
C("messages", function()
  if #nn._log == 0 then nn.message("No errors logged"); return end
  local lines = {}
  for _, e in ipairs(nn._log) do for _, l in ipairs(nn.split(e, "\n")) do lines[#lines + 1] = l end end
  nn.popup(lines, "Error log")
end, "Show the Lua error log")
C("syntax", function(a)
  if a == "" then
    local names = {}
    for n in pairs(nn._syntax_defs) do names[#names + 1] = n end
    table.sort(names)
    local i = nn.menu(names, "Set file type")
    if i then nn.set_filetype(0, names[i]) end
  else nn.set_filetype(0, a) end
end, "Set the file type / syntax")
C("colorscheme", function(a)
  if a == "" then
    local names = {}
    for n in pairs(nn.colorschemes) do names[#names + 1] = n end
    table.sort(names)
    local i = nn.menu(names, "Color scheme")
    if i then nn.colorscheme(names[i]) end
  else nn.colorscheme(a) end
end, "Pick a color scheme")
C("sh", function(a) if a ~= "" then nn.shell(a) end end, "Run a shell command, show output")
C("!", function(a) if a ~= "" then nn.shell(a) end end, "Run a shell command, show output")
C("filter", function(a) if a ~= "" then nn.filter(a) end end, "Pipe selection/buffer through a command")
C("sort", function() nn.filter("sort") end, "Sort selected lines (or buffer)")
C("comment", nn.toggle_comment, "Toggle comment on line/selection")
C("trim", function()
  local lines, changed = nn.get_lines(0, 1, -1), false
  for i, l in ipairs(lines) do local t = l:gsub("[ \t]+$", ""); if t ~= l then lines[i] = t; changed = true end end
  if changed then local l, c = nn.cursor(); nn.set_lines(0, 1, -1, lines); nn.set_cursor(l, c) end
end, "Remove trailing whitespace")
C("config", function()
  local dir = nn.config_dir
  nn.mkdirp(dir .. nn.path_sep .. "plugins")
  local path = dir .. nn.path_sep .. "init.lua"
  local f = io.open(path, "r")
  if not f then
    f = io.open(path, "w")
    if f then
      f:write([[
-- neonano config. Reload with ^T reload. See the README for the full API.
-- nn.opt.number = true
-- nn.opt.tabsize = 4
-- nn.opt.expandtab = true
-- nn.opt.cursorline = true
-- nn.colorscheme("neon")
-- nn.use_modern_keys()   -- Ctrl-C/V/X/Z/Y/Q style shortcuts

-- nn.keymap("F5", function() nn.cmd("sh make") end, "Build")
-- nn.on("BufWritePre", function(buf) nn.cmd("trim") end, { filetype = "python" })
]])
      f:close()
    end
  else f:close() end
  nn.open(path, "tab")
end, "Open your init.lua")
C("reload", function()
  nn._load_user_config()
  nn.message("Config reloaded")
end, "Reload init.lua and plugins")
C("numbers", function() nn.action("toggle_numbers") end, "Toggle line numbers")
C("version", function() nn.message("neonano " .. nn.version .. " (" .. _VERSION .. ")") end, "Show version")
