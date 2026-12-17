-- neonano runtime bootstrap: keymaps, commands, events, options, config loading.
local nn = nn

nn._keymaps = {}
nn._commands = {}
nn._events = {}
nn._syntax_defs = {}

---------------------------------------------------------------------------
-- options: nn.opt.number = true
---------------------------------------------------------------------------
nn.opt = setmetatable({}, {
  __index = function(_, k) return nn.get_opt(k) end,
  __newindex = function(_, k, v)
    if not nn.set_opt(k, v) then error("unknown option '" .. tostring(k) .. "'", 2) end
  end,
})

---------------------------------------------------------------------------
-- utilities
---------------------------------------------------------------------------
local action_descs
function nn.action_desc(name)
  if not action_descs then
    action_descs = {}
    for _, a in ipairs(nn.actions()) do action_descs[a.name] = a.desc end
  end
  return action_descs[name]
end

function nn.inspect(v, indent, seen)
  indent = indent or ""
  seen = seen or {}
  local t = type(v)
  if t == "string" then return string.format("%q", v) end
  if t ~= "table" then return tostring(v) end
  if seen[v] then return "<cycle>" end
  seen[v] = true
  local keys = {}
  for k in pairs(v) do keys[#keys + 1] = k end
  if #keys == 0 then return "{}" end
  table.sort(keys, function(a, b) return tostring(a) < tostring(b) end)
  local out = { "{" }
  local inner = indent .. "  "
  for _, k in ipairs(keys) do
    local ks = type(k) == "string" and k:match("^[%a_][%w_]*$") and k or ("[" .. nn.inspect(k) .. "]")
    out[#out + 1] = inner .. ks .. " = " .. nn.inspect(v[k], inner, seen) .. ","
  end
  out[#out + 1] = indent .. "}"
  return table.concat(out, "\n")
end

function nn.split(s, sep)
  local out, pat = {}, "([^" .. (sep or "\n") .. "]*)"
  local i = 1
  while true do
    local j = s:find(sep or "\n", i, true)
    if not j then out[#out + 1] = s:sub(i); break end
    out[#out + 1] = s:sub(i, j - 1)
    i = j + 1
  end
  return out
end

function nn.trim(s) return (s:gsub("^%s+", ""):gsub("%s+$", "")) end

local function file_exists(p)
  local f = io.open(p, "r")
  if f then f:close(); return true end
  return false
end

--- Find a program on PATH. On Windows, PATHEXT extensions (.exe, .cmd, ...) are tried.
function nn.executable(name)
  local exts = { "" }
  if nn.is_windows then
    exts = {}
    if name:match("%.%w+$") then exts[1] = "" end
    for e in (os.getenv("PATHEXT") or ".COM;.EXE;.BAT;.CMD"):gmatch("[^;]+") do exts[#exts + 1] = e:lower() end
  end
  if name:find("[/\\]") then
    for _, e in ipairs(exts) do if file_exists(name .. e) then return name .. e end end
    return nil
  end
  local sep = nn.is_windows and ";" or ":"
  for dir in (os.getenv("PATH") or ""):gmatch("[^" .. sep .. "]+") do
    for _, e in ipairs(exts) do
      local p = dir .. nn.path_sep .. name .. e
      if file_exists(p) then return p end
    end
  end
  return nil
end

--- Turn a command list into something nn.spawn can run on this OS.
--- On Windows, .cmd/.bat shims (npm-installed tools) must go through cmd.exe.
function nn.resolve_cmd(cmd)
  if not nn.is_windows then return cmd end
  local exe = nn.executable(cmd[1])
  if not exe then return cmd end
  local out = { exe }
  if exe:lower():match("%.cmd$") or exe:lower():match("%.bat$") then
    out = { os.getenv("COMSPEC") or "cmd.exe", "/d", "/c", exe }
  end
  for i = 2, #cmd do out[#out + 1] = cmd[i] end
  return out
end

--- The shell used by `sh`, `!` and `filter`.
function nn.shell_cmd(cmdline)
  if nn.is_windows then return { os.getenv("COMSPEC") or "cmd.exe", "/d", "/c", cmdline } end
  return { os.getenv("SHELL") or "/bin/sh", "-c", cmdline }
end

function nn.notify(msg, level) nn.message(tostring(msg), level == "error") end

-- word under / before the cursor
function nn.word_at_cursor()
  local line = nn.get_line(0, (nn.cursor())) or ""
  local _, col = nn.cursor()
  local s = col
  while s > 0 and line:sub(s, s):match("[%w_]") do s = s - 1 end
  local e = col
  while e < #line and line:sub(e + 1, e + 1):match("[%w_]") do e = e + 1 end
  return line:sub(s + 1, e), s, e
end

---------------------------------------------------------------------------
-- keymaps
---------------------------------------------------------------------------
local function norm_key(k)
  k = k:gsub("^<(.*)>$", "%1")
  if k:match("^%^.$") then k = "C-" .. k:sub(2) end          -- ^S -> C-S
  k = k:gsub("^C%-(%a)$", function(c) return "C-" .. c:lower() end)
  return k
end
nn.norm_key = norm_key

--- nn.keymap("C-s", "save")  or  nn.keymap("F5", function() ... end, "Run")
function nn.keymap(key, action, desc)
  key = norm_key(key)
  if action == nil or action == false then nn._keymaps[key] = nil; return end
  if type(action) == "string" and not desc then desc = nn.action_desc(action) or action end
  nn._keymaps[key] = { action = action, desc = desc or "" }
end

function nn._on_key(name)
  local m = nn._keymaps[name]
  if not m then
    local alt = name:match("^M%-(%u)$")
    if alt then m = nn._keymaps["M-" .. alt:lower()] end
  end
  if not m then return false end
  if type(m.action) == "string" then
    if not nn.action(m.action) then nn.cmd(m.action) end
  else
    m.action()
  end
  return true
end

---------------------------------------------------------------------------
-- commands
---------------------------------------------------------------------------
--- nn.command("name", function(args, bang) ... end, "description")
function nn.command(name, fn, desc)
  nn._commands[name] = { fn = fn, desc = desc or "" }
end

function nn.cmd(line)
  local name, rest = line:match("^%s*([^%s!]+!?)%s*(.-)%s*$")
  if not name then return end
  local bang = false
  if name:sub(-1) == "!" and #name > 1 then bang = true; name = name:sub(1, -2) end
  local c = nn._commands[name]
  if c then return c.fn(rest, bang) end
  if nn.action(name) then return end
  nn.message("Unknown command: " .. name, true)
end
nn._run_command = nn.cmd

---------------------------------------------------------------------------
-- events: BufRead BufEnter BufChanged BufWritePre BufWrite BufClose CursorMoved Start Quit
---------------------------------------------------------------------------
function nn.on(event, fn, opts)
  local list = nn._events[event]
  if not list then list = {}; nn._events[event] = list end
  local h = { fn = fn, filetype = opts and opts.filetype }
  list[#list + 1] = h
  return h
end

function nn.off(event, handle)
  local list = nn._events[event] or {}
  for i, h in ipairs(list) do if h == handle then table.remove(list, i); return end end
end

function nn._fire(event, buf)
  local list = nn._events[event]
  if not list then return end
  local ft
  for _, h in ipairs({ table.unpack(list) }) do
    if h.filetype then
      if ft == nil then
        local ok, r = pcall(nn.filetype, buf)
        ft = ok and r or false
      end
    end
    if not h.filetype or h.filetype == ft then
      local ok, err = xpcall(h.fn, debug.traceback, buf, event)
      if not ok then
        nn._log[#nn._log + 1] = err
        nn.message("Lua (" .. event .. "): " .. tostring(err):match("[^\n]*"), true)
      end
    end
  end
end

---------------------------------------------------------------------------
-- syntax definitions (kept on the Lua side too, for comment toggling etc.)
---------------------------------------------------------------------------
local c_syntax = nn.syntax
function nn.syntax(def)
  nn._syntax_defs[def.name] = def
  c_syntax(def)
end

---------------------------------------------------------------------------
-- user config & plugins
---------------------------------------------------------------------------
function nn._load_user_config(path)
  local dir = nn.config_dir
  local sep = nn.path_sep
  path = path or (dir .. sep .. "init.lua")
  local f = io.open(path, "r")
  if f then
    f:close()
    local ok, err = xpcall(dofile, debug.traceback, path)
    if not ok then
      nn._log[#nn._log + 1] = err
      nn.message("Error in " .. path .. ": " .. tostring(err):match("[^\n]*"), true)
    end
  end
  local names = nn.readdir(dir .. sep .. "plugins") or {}
  for _, name in ipairs(names) do
    if name:match("%.lua$") then
      local p = dir .. sep .. "plugins" .. sep .. name
      local ok, err = xpcall(dofile, debug.traceback, p)
      if not ok then
        nn._log[#nn._log + 1] = err
        nn.message("Error in plugin " .. name .. ": " .. tostring(err):match("[^\n]*"), true)
      end
    end
  end
end

-- load the built-in runtime
require("nn.syntax")
require("nn.defaults")
nn.lsp = require("nn.lsp")
nn.update = require("nn.update")
