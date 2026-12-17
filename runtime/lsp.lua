-- Built-in Language Server Protocol client.
-- Servers start automatically when a file of a configured type is opened and
-- the server binary is on $PATH. Configure with nn.lsp.setup("python", {...}).
local json = require("nn.json")
local M = {}

M.autostart = true
M.debounce_ms = 200

M.servers = {
  c = { cmds = { { "clangd" }, { "ccls" } }, roots = { "compile_commands.json", "compile_flags.txt", ".clangd", ".git" } },
  python = { cmds = { { "pyright-langserver", "--stdio" }, { "basedpyright-langserver", "--stdio" }, { "pylsp" }, { "jedi-language-server" } },
             roots = { "pyproject.toml", "setup.py", "setup.cfg", "requirements.txt", ".git" } },
  lua = { cmds = { { "lua-language-server" } }, roots = { ".luarc.json", ".luarc.jsonc", ".git" } },
  rust = { cmds = { { "rust-analyzer" } }, roots = { "Cargo.toml", ".git" } },
  go = { cmds = { { "gopls" } }, roots = { "go.mod", "go.work", ".git" } },
  javascript = { cmds = { { "typescript-language-server", "--stdio" } }, roots = { "package.json", "tsconfig.json", "jsconfig.json", ".git" } },
  sh = { cmds = { { "bash-language-server", "start" } }, roots = { ".git" } },
  json = { cmds = { { "vscode-json-language-server", "--stdio" } }, roots = { ".git" } },
  css = { cmds = { { "vscode-css-language-server", "--stdio" } }, roots = { "package.json", ".git" } },
  html = { cmds = { { "vscode-html-language-server", "--stdio" } }, roots = { "package.json", ".git" } },
  java = { cmds = { { "jdtls" } }, roots = { "pom.xml", "build.gradle", ".git" } },
  ruby = { cmds = { { "ruby-lsp" }, { "solargraph", "stdio" } }, roots = { "Gemfile", ".git" } },
  yaml = { cmds = { { "yaml-language-server", "--stdio" } }, roots = { ".git" } },
  toml = { cmds = { { "taplo", "lsp", "stdio" } }, roots = { ".git" } },
}
M.servers.cpp = M.servers.c
M.servers.typescript = M.servers.javascript

local language_ids = { sh = "shellscript", cpp = "cpp", javascript = "javascript", typescript = "typescript" }

--- nn.lsp.setup("python", { cmd = {"pylsp"}, roots = {".git"}, settings = {...} })
--- nn.lsp.setup("python", false) disables it.
function M.setup(ft, cfg)
  if cfg == false then M.servers[ft] = nil; return end
  if cfg.cmd then cfg.cmds = { cfg.cmd } end
  local old = M.servers[ft] or {}
  for k, v in pairs(cfg) do old[k] = v end
  M.servers[ft] = old
end

---------------------------------------------------------------------------
-- helpers
---------------------------------------------------------------------------
local win = nn.is_windows

local function uri_from_path(p)
  if win then p = "/" .. p:gsub("\\", "/") end   -- C:\x\y -> /C:/x/y
  return "file://" .. p:gsub("[^%w/%._~%-:]", function(c) return string.format("%%%02X", c:byte()) end)
end

local function path_from_uri(u)
  local p = u:gsub("^file://", "")
  p = p:gsub("%%(%x%x)", function(h) return string.char(tonumber(h, 16)) end)
  if win then
    p = p:gsub("^/(%a:)", "%1"):gsub("/", "\\")
    p = p:sub(1, 1):upper() .. p:sub(2)
  end
  return p
end

-- key for comparing paths (Windows paths are case-insensitive)
local function path_key(p)
  if not p then return nil end
  if win then return p:gsub("/", "\\"):lower() end
  return p
end
M.uri_from_path, M.path_from_uri = uri_from_path, path_from_uri

local function utf16_to_byte(s, u)
  if not s or not u then return u or 0 end
  local ok, res = pcall(function()
    local units = 0
    for p, c in utf8.codes(s) do
      if units >= u then return p - 1 end
      units = units + (c >= 0x10000 and 2 or 1)
    end
    return #s
  end)
  if ok then return res end
  return math.min(u, #s)
end

local function byte_to_utf16(s, b)
  if not s then return b end
  local ok, res = pcall(function()
    local units = 0
    for p, c in utf8.codes(s) do
      if p - 1 >= b then return units end
      units = units + (c >= 0x10000 and 2 or 1)
    end
    return units
  end)
  if ok then return res end
  return b
end
M.utf16_to_byte, M.byte_to_utf16 = utf16_to_byte, byte_to_utf16

local function exists(p)
  local f = io.open(p, "r")
  if f then f:close(); return true end
  return false
end

local function dirname(p) return p:match("^(.*)[/\\][^/\\]*$") or "." end

local function find_root(path, markers)
  local dir = dirname(path)
  local d = dir
  while d and d ~= "" do
    for _, m in ipairs(markers or {}) do
      if exists(d .. nn.path_sep .. m) or nn.stat(d .. nn.path_sep .. m) then return d end
    end
    local parent = d:match("^(.*)[/\\][^/\\]+$")
    if not parent or parent == d or parent == "" then break end
    d = parent
  end
  return dir
end

local function log(client, line)
  local l = client.log
  l[#l + 1] = line
  if #l > 1000 then table.remove(l, 1) end
end

---------------------------------------------------------------------------
-- client
---------------------------------------------------------------------------
local clients = {}       -- key -> client
local buf_client = {}    -- bufid -> client
local doc = {}           -- bufid -> { uri, version, timer }
M.diagnostics = {}       -- bufid -> list
M.clients = clients

local Client = {}
Client.__index = Client

function Client:send(msg)
  local body = json.encode(msg)
  if not self.job then return end
  nn.send(self.job, "Content-Length: " .. #body .. "\r\n\r\n" .. body)
end

function Client:request(method, params, cb)
  local id = self.next_id
  self.next_id = id + 1
  self.pending[id] = { cb = cb, method = method }
  local msg = { jsonrpc = "2.0", id = id, method = method, params = params or json.object() }
  if not self.ready and method ~= "initialize" then self.queue[#self.queue + 1] = msg
  else self:send(msg) end
  return id
end

function Client:notify(method, params)
  local msg = { jsonrpc = "2.0", method = method, params = params or json.object() }
  if not self.ready and method ~= "initialized" then self.queue[#self.queue + 1] = msg
  else self:send(msg) end
end

function Client:reply(id, result, err)
  self:send({ jsonrpc = "2.0", id = id, result = err == nil and (result == nil and json.null or result) or nil, error = err })
end

local function buffers_for_uri(uri)
  local out, key = {}, path_key(path_from_uri(uri))
  for buf, d in pairs(doc) do
    if d.uri == uri or path_key(path_from_uri(d.uri)) == key then out[#out + 1] = buf end
  end
  return out
end

local function set_diagnostics(buf, items)
  local list = {}
  for _, d in ipairs(items or {}) do
    local r = d.range
    local sl = nn.get_line(buf, r.start.line + 1)
    local el = nn.get_line(buf, r["end"].line + 1)
    list[#list + 1] = {
      line = r.start.line, col = utf16_to_byte(sl, r.start.character),
      end_line = r["end"].line, end_col = utf16_to_byte(el, r["end"].character),
      severity = d.severity or 1,
      message = (d.source and (d.source .. ": ") or "") .. (d.message or ""),
    }
  end
  table.sort(list, function(a, b) return a.line < b.line or (a.line == b.line and a.col < b.col) end)
  M.diagnostics[buf] = list
  nn.set_diagnostics(buf, list)
end

local function apply_text_edits(buf, edits)
  -- convert all positions against the current text first, then apply bottom-up
  local conv = {}
  for _, e in ipairs(edits) do
    local r = e.range
    local sl = nn.get_line(buf, r.start.line + 1) or ""
    local el = nn.get_line(buf, r["end"].line + 1) or ""
    conv[#conv + 1] = {
      sl = r.start.line, sc = utf16_to_byte(sl, r.start.character),
      el = r["end"].line, ec = utf16_to_byte(el, r["end"].character),
      text = (e.newText or ""):gsub("\r\n", "\n"),
    }
  end
  table.sort(conv, function(a, b) return a.sl > b.sl or (a.sl == b.sl and a.sc > b.sc) end)
  local n = nn.line_count(buf)
  for _, e in ipairs(conv) do
    if e.el >= n then e.el = n - 1; e.ec = #(nn.get_line(buf, n) or "") end
    if e.sl >= n then e.sl = n - 1; e.sc = #(nn.get_line(buf, n) or "") end
    nn.set_text(buf, e.sl, e.sc, e.el, e.ec, e.text)
    n = nn.line_count(buf)
  end
end
M.apply_text_edits = apply_text_edits

local function buf_for_path(path, load)
  local key = path_key(path)
  for _, id in ipairs(nn.buffers()) do
    if path_key(nn.path(id)) == key then return id end
  end
  if load then return nn.load(path) end
end

function M.apply_workspace_edit(edit)
  nn.undo_group()
  local files = 0
  local function apply_uri(uri, edits)
    local buf = buf_for_path(path_from_uri(uri), true)
    if buf then apply_text_edits(buf, edits); files = files + 1 end
  end
  if edit.documentChanges then
    for _, dc in ipairs(edit.documentChanges) do
      if dc.textDocument and dc.edits then apply_uri(dc.textDocument.uri, dc.edits) end
    end
  elseif edit.changes then
    for uri, edits in pairs(edit.changes) do apply_uri(uri, edits) end
  end
  nn.undo_group()
  return files
end

function Client:handle(msg)
  if msg.method == nil and msg.id ~= nil then
    local p = self.pending[msg.id]
    self.pending[msg.id] = nil
    if p and p.cb then
      local ok, err = xpcall(p.cb, debug.traceback, msg.error, msg.result)
      if not ok then nn._log[#nn._log + 1] = err; nn.message("LSP handler error: " .. err:match("[^\n]*"), true) end
    end
    if msg.error then log(self, "error for " .. (p and p.method or "?") .. ": " .. tostring(msg.error.message)) end
    return
  end
  local m, params = msg.method, msg.params or {}
  if msg.id ~= nil then -- request from server
    if m == "workspace/configuration" then
      local res = {}
      for i, item in ipairs(params.items or {}) do
        local v = self.settings
        if v and item.section then
          for part in item.section:gmatch("[^%.]+") do v = type(v) == "table" and v[part] or nil end
        end
        res[i] = v == nil and json.null or v
      end
      self:reply(msg.id, json.array(res))
    elseif m == "workspace/applyEdit" then
      local n = M.apply_workspace_edit(params.edit or {})
      self:reply(msg.id, { applied = n > 0 })
    elseif m == "workspace/workspaceFolders" then
      self:reply(msg.id, json.array({ { uri = uri_from_path(self.root), name = self.root:match("[^/\\]*$") } }))
    elseif m == "client/registerCapability" or m == "client/unregisterCapability"
        or m == "window/workDoneProgress/create" or m == "window/showMessageRequest" then
      self:reply(msg.id, json.null)
    else
      self:reply(msg.id, nil, { code = -32601, message = "Method not found: " .. tostring(m) })
    end
    return
  end
  -- notifications
  if m == "textDocument/publishDiagnostics" then
    for _, buf in ipairs(buffers_for_uri(params.uri)) do set_diagnostics(buf, params.diagnostics) end
  elseif m == "window/showMessage" then
    log(self, "message: " .. tostring(params.message))
    if (params.type or 4) <= 2 then nn.message(self.name .. ": " .. tostring(params.message):match("[^\n]*"), params.type == 1) end
  elseif m == "window/logMessage" then
    log(self, tostring(params.message))
  end
end

function Client:on_data(data)
  self.rbuf = self.rbuf .. data
  while true do
    local hs, he = self.rbuf:find("\r\n\r\n", 1, true)
    if not hs then return end
    local header = self.rbuf:sub(1, hs - 1)
    local len = tonumber(header:match("[Cc]ontent%-[Ll]ength:%s*(%d+)"))
    if not len then
      self.rbuf = self.rbuf:sub(he + 1)
    else
      if #self.rbuf < he + len then return end
      local body = self.rbuf:sub(he + 1, he + len)
      self.rbuf = self.rbuf:sub(he + len + 1)
      local ok, msg = pcall(json.decode, body)
      if ok and type(msg) == "table" then self:handle(msg)
      else log(self, "bad message: " .. tostring(msg)) end
    end
  end
end

local function pick_cmd(cfg)
  for _, c in ipairs(cfg.cmds or {}) do
    if nn.executable(c[1]) then return nn.resolve_cmd(c), c[1] end
  end
end

local function start_client(ft, path)
  local cfg = M.servers[ft]
  if not cfg then return nil, "no language server configured for '" .. ft .. "'" end
  local cmd, name = pick_cmd(cfg)
  if not cmd then
    local names = {}
    for _, c in ipairs(cfg.cmds or {}) do names[#names + 1] = c[1] end
    return nil, "language server not found on PATH (" .. table.concat(names, ", ") .. ")"
  end
  local root = find_root(path, cfg.roots)
  local key = name .. "@" .. root
  if clients[key] then return clients[key] end
  local client = setmetatable({
    name = name, cmd = cmd, root = root, key = key, ft = ft,
    next_id = 1, pending = {}, queue = {}, ready = false, rbuf = "",
    log = {}, settings = cfg.settings, capabilities = {},
  }, Client)
  local job, err = nn.spawn(cmd, {
    cwd = root,
    on_stdout = function(d) client:on_data(d) end,
    on_stderr = function(d) for line in d:gmatch("[^\n]+") do log(client, "stderr: " .. line) end end,
    on_exit = function(code)
      clients[key] = nil
      client.job = nil
      for buf, c in pairs(buf_client) do if c == client then buf_client[buf] = nil; doc[buf] = nil end end
      if not client.stopping then nn.message(client.name .. " exited (code " .. code .. ")", code ~= 0) end
    end,
  })
  if not job then return nil, err end
  client.job = job
  clients[key] = client
  client:request("initialize", {
    processId = json.null,
    rootUri = uri_from_path(root),
    rootPath = root,
    workspaceFolders = json.array({ { uri = uri_from_path(root), name = root:match("[^/\\\\]*$") } }),
    clientInfo = { name = "neonano", version = nn.version },
    initializationOptions = cfg.init_options,
    capabilities = {
      general = { positionEncodings = json.array({ "utf-16" }) },
      workspace = { configuration = true, workspaceFolders = true, applyEdit = true,
                    workspaceEdit = { documentChanges = true } },
      textDocument = {
        synchronization = { didSave = true, dynamicRegistration = false },
        completion = { completionItem = { snippetSupport = false, documentationFormat = json.array({ "plaintext", "markdown" }) } },
        hover = { contentFormat = json.array({ "plaintext", "markdown" }) },
        definition = { linkSupport = true },
        declaration = { linkSupport = true },
        references = json.object(),
        rename = json.object(),
        formatting = json.object(),
        publishDiagnostics = { relatedInformation = false },
      },
      window = { showMessage = json.object() },
    },
  }, function(e, res)
    if e then nn.message(client.name .. " failed to initialize: " .. tostring(e.message), true); return end
    client.capabilities = res and res.capabilities or {}
    client.ready = true
    client:send({ jsonrpc = "2.0", method = "initialized", params = json.object() })
    if client.settings then
      client:send({ jsonrpc = "2.0", method = "workspace/didChangeConfiguration", params = { settings = client.settings } })
    end
    local q = client.queue
    client.queue = {}
    for _, msg in ipairs(q) do client:send(msg) end
    nn.message(client.name .. " ready")
  end)
  return client
end

---------------------------------------------------------------------------
-- document sync
---------------------------------------------------------------------------
local function send_change(buf)
  local d, c = doc[buf], buf_client[buf]
  if not d or not c then return end
  if d.timer then nn.cancel(d.timer); d.timer = nil end
  if d.sent_version == nn.version_of(buf) then return end
  d.sent_version = nn.version_of(buf)
  d.version = d.version + 1
  c:notify("textDocument/didChange", {
    textDocument = { uri = d.uri, version = d.version },
    contentChanges = json.array({ { text = nn.get_text(buf) } }),
  })
end
M.sync = send_change

function M.attach(buf, quiet)
  buf = buf or nn.buf()
  if buf_client[buf] then return buf_client[buf] end
  local path, ft = nn.path(buf), nn.filetype(buf)
  if not path or ft == "" then
    if not quiet then nn.message("LSP needs a saved file with a known type") end
    return nil
  end
  local client, err = start_client(ft, path)
  if not client then
    if not quiet then nn.message(err, true) end
    return nil
  end
  buf_client[buf] = client
  local uri = uri_from_path(path)
  doc[buf] = { uri = uri, version = 1, sent_version = nn.version_of(buf) }
  client:notify("textDocument/didOpen", {
    textDocument = { uri = uri, languageId = language_ids[ft] or ft, version = 1, text = nn.get_text(buf) },
  })
  return client
end

function M.detach(buf)
  local c, d = buf_client[buf], doc[buf]
  if c and d then c:notify("textDocument/didClose", { textDocument = { uri = d.uri } }) end
  if d and d.timer then nn.cancel(d.timer) end
  buf_client[buf], doc[buf], M.diagnostics[buf] = nil, nil, nil
end

function M.client_for(buf) return buf_client[buf or nn.buf()] end

function M.stop(client)
  if not client then return end
  client.stopping = true
  if client.ready then
    client:request("shutdown", nil, function() client:send({ jsonrpc = "2.0", method = "exit" }) end)
  end
  local job = client.job
  nn.defer(1500, function() if client.job then nn.kill(job) end end)
  for buf, c in pairs(buf_client) do
    if c == client then
      buf_client[buf] = nil; doc[buf] = nil
      nn.set_diagnostics(buf, {})
      M.diagnostics[buf] = nil
    end
  end
  clients[client.key] = nil
end

nn.on("BufRead", function(buf) if M.autostart then M.attach(buf, true) end end)
nn.on("BufWrite", function(buf)
  local c, d = buf_client[buf], doc[buf]
  if not c then
    if M.autostart then M.attach(buf, true) end
    return
  end
  send_change(buf)
  c:notify("textDocument/didSave", { textDocument = { uri = d.uri } })
end)
nn.on("BufChanged", function(buf)
  local d = doc[buf]
  if not d then return end
  if d.timer then nn.cancel(d.timer) end
  d.timer = nn.defer(M.debounce_ms, function() d.timer = nil; send_change(buf) end)
end)
nn.on("BufClose", function(buf) M.detach(buf) end)
nn.on("Quit", function()
  for _, c in pairs(clients) do
    if c.ready then
      c:send({ jsonrpc = "2.0", id = c.next_id, method = "shutdown" })
      c:send({ jsonrpc = "2.0", method = "exit" })
    end
  end
end)

---------------------------------------------------------------------------
-- features
---------------------------------------------------------------------------
local function need_client()
  local buf = nn.buf()
  local c = buf_client[buf] or M.attach(buf)
  if not c then return nil end
  send_change(buf)
  return c, buf
end

local function position_params(buf)
  local l, col = nn.cursor()
  local line = nn.get_line(buf, l) or ""
  return {
    textDocument = { uri = doc[buf].uri },
    position = { line = l - 1, character = byte_to_utf16(line, col) },
  }
end

local jumps = {}

local function jump_to(uri, pos)
  local l, c = nn.cursor()
  jumps[#jumps + 1] = { path = nn.path(), line = l, col = c }
  local path = path_from_uri(uri)
  if path_key(path) ~= path_key(nn.path()) then nn.open(path, "edit") end
  local text = nn.get_line(0, pos.line + 1) or ""
  nn.set_cursor(pos.line + 1, utf16_to_byte(text, pos.character))
end

function M.jump_back()
  local j = table.remove(jumps)
  if not j then nn.message("Jump list is empty"); return end
  if j.path and path_key(j.path) ~= path_key(nn.path()) then nn.open(j.path, "edit") end
  nn.set_cursor(j.line, j.col)
end

local function locations_menu(locs, title)
  if not locs or (locs.uri == nil and #locs == 0) then nn.message("No " .. title:lower() .. " found"); return end
  if locs.uri then locs = { locs } end
  local norm = {}
  for _, l in ipairs(locs) do
    norm[#norm + 1] = { uri = l.uri or l.targetUri, range = l.targetSelectionRange or l.range }
  end
  if #norm == 1 then return jump_to(norm[1].uri, norm[1].range.start) end
  local items = {}
  for _, l in ipairs(norm) do
    local p = path_from_uri(l.uri)
    local short = p:gsub("^" .. (os.getenv("PWD") or ""):gsub("%p", "%%%0") .. "[/\\]", "")
    local b = buf_for_path(p)
    local text = b and nn.get_line(b, l.range.start.line + 1)
    if not text then
      local f = io.open(p, "r")
      if f then
        local i = 0
        for ln in f:lines() do i = i + 1; if i == l.range.start.line + 1 then text = ln; break end end
        f:close()
      end
    end
    items[#items + 1] = string.format("%s:%d  %s", short, l.range.start.line + 1, nn.trim(text or ""))
  end
  local i = nn.menu(items, title)
  if i then jump_to(norm[i].uri, norm[i].range.start) end
end

function M.definition()
  local c, buf = need_client(); if not c then return end
  c:request("textDocument/definition", position_params(buf), function(err, res)
    if err then nn.message(err.message, true) return end
    locations_menu(res, "Definitions")
  end)
end

function M.declaration()
  local c, buf = need_client(); if not c then return end
  c:request("textDocument/declaration", position_params(buf), function(err, res)
    if err then nn.message(err.message, true) return end
    locations_menu(res, "Declarations")
  end)
end

function M.references()
  local c, buf = need_client(); if not c then return end
  local p = position_params(buf)
  p.context = { includeDeclaration = true }
  c:request("textDocument/references", p, function(err, res)
    if err then nn.message(err.message, true) return end
    locations_menu(res or {}, "References")
  end)
end

local function markup_lines(contents)
  local parts = {}
  local function add(v)
    if type(v) == "string" then parts[#parts + 1] = v
    elseif type(v) == "table" then
      if v.value then
        if v.language then parts[#parts + 1] = v.value else parts[#parts + 1] = v.value end
      else for _, x in ipairs(v) do add(x) end end
    end
  end
  add(contents)
  local text = table.concat(parts, "\n\n")
  local out = {}
  for _, l in ipairs(nn.split(text, "\n")) do
    if not l:match("^```") then out[#out + 1] = (l:gsub("\r", "")) end
  end
  while #out > 0 and out[#out] == "" do out[#out] = nil end
  return out
end

function M.hover()
  local c, buf = need_client(); if not c then return end
  c:request("textDocument/hover", position_params(buf), function(err, res)
    if err then nn.message(err.message, true) return end
    if not res or not res.contents then nn.message("No information"); return end
    local lines = markup_lines(res.contents)
    if #lines == 0 then nn.message("No information"); return end
    nn.popup(lines, "Hover")
  end)
end

local function strip_snippet(s)
  s = s:gsub("%${%d+:([^}]*)}", "%1"):gsub("%${%d+}", ""):gsub("%$%d+", "")
  return s
end

function M.complete()
  local c, buf = need_client(); if not c then return end
  local l, col = nn.cursor()
  local line = nn.get_line(buf, l) or ""
  local s = col
  while s > 0 and line:sub(s, s):match("[%w_]") do s = s - 1 end
  local prefix = line:sub(s + 1, col):lower()
  local p = position_params(buf)
  p.context = { triggerKind = 1 }
  c:request("textDocument/completion", p, function(err, res)
    if err then nn.message(err.message, true) return end
    local items = res and (res.items or res) or {}
    local l2, col2 = nn.cursor()
    if nn.buf() ~= buf or l2 ~= l or col2 < col then return end
    local cand = {}
    for _, it in ipairs(items) do
      local ft = (it.filterText or it.label or ""):lower()
      if prefix == "" or ft:sub(1, #prefix) == prefix or ft:find(prefix, 1, true) then cand[#cand + 1] = it end
    end
    local function rank(it)
      return (it.filterText or it.label or ""):lower():sub(1, #prefix) == prefix and 0 or 1
    end
    table.sort(cand, function(a, b)
      local ra, rb = rank(a), rank(b)
      if ra ~= rb then return ra < rb end
      return (a.sortText or a.label) < (b.sortText or b.label)
    end)
    if #cand == 0 then nn.message("No completions"); return end
    local max = 200
    local labels = {}
    for i = 1, math.min(#cand, max) do
      local it = cand[i]
      local label = it.label:gsub("^%s+", "")
      local detail = it.detail or (it.labelDetails and it.labelDetails.description) or ""
      detail = detail:gsub("\n.*", "")
      if #detail > 40 then detail = detail:sub(1, 37) .. "..." end
      labels[i] = detail ~= "" and string.format("%-30s %s", label, detail) or label
    end
    local i = nn.menu(labels, "Complete")
    if not i then return end
    local it = cand[i]
    local cur_l, cur_c = nn.cursor()
    nn.undo_group()
    local text
    if it.textEdit then
      local te = it.textEdit
      local r = te.range or te.replace or te.insert
      text = te.newText or it.label
      if it.insertTextFormat == 2 then text = strip_snippet(text) end
      local ltext = nn.get_line(buf, r.start.line + 1) or ""
      local sc = utf16_to_byte(ltext, r.start.character)
      local ec = utf16_to_byte(ltext, r["end"].character)
      if r.start.line == cur_l - 1 and cur_c > ec then ec = cur_c end
      local el, ecol = nn.set_text(buf, r.start.line, sc, r["end"].line, ec, text)
      nn.set_cursor(el + 1, ecol)
    else
      text = it.insertText or it.label
      if it.insertTextFormat == 2 then text = strip_snippet(text) end
      local el, ecol = nn.set_text(buf, cur_l - 1, s, cur_l - 1, cur_c, text)
      nn.set_cursor(el + 1, ecol)
    end
    if it.additionalTextEdits and #it.additionalTextEdits > 0 then
      local before = nn.line_count(buf)
      local cl, cc = nn.cursor()
      apply_text_edits(buf, it.additionalTextEdits)
      nn.set_cursor(cl + (nn.line_count(buf) - before), cc)
    end
    nn.undo_group()
  end)
end

function M.rename(new)
  local c, buf = need_client(); if not c then return end
  local word = nn.word_at_cursor()
  new = new ~= "" and new or nn.prompt("Rename '" .. word .. "' to: ", word)
  if not new or new == "" or new == word then return end
  local p = position_params(buf)
  p.newName = new
  c:request("textDocument/rename", p, function(err, res)
    if err then nn.message(err.message, true) return end
    if not res then nn.message("Nothing to rename"); return end
    local l, col = nn.cursor()
    local n = M.apply_workspace_edit(res)
    nn.set_cursor(l, col)
    nn.message("Renamed to '" .. new .. "' in " .. n .. " file(s)")
  end)
end

function M.format()
  local c, buf = need_client(); if not c then return end
  c:request("textDocument/formatting", {
    textDocument = { uri = doc[buf].uri },
    options = { tabSize = nn.opt.tabsize, insertSpaces = nn.opt.expandtab },
  }, function(err, res)
    if err then nn.message(err.message, true) return end
    if not res or #res == 0 then nn.message("Already formatted"); return end
    local l, col = nn.cursor()
    nn.undo_group()
    apply_text_edits(buf, res)
    nn.undo_group()
    nn.set_cursor(l, col)
    nn.message("Formatted")
  end)
end

local function diag_jump(dir)
  local list = M.diagnostics[nn.buf()] or {}
  if #list == 0 then nn.message("No diagnostics"); return end
  local l, col = nn.cursor()
  l = l - 1
  local target
  if dir > 0 then
    for _, d in ipairs(list) do
      if d.line > l or (d.line == l and d.col > col) then target = d; break end
    end
    target = target or list[1]
  else
    for i = #list, 1, -1 do
      local d = list[i]
      if d.line < l or (d.line == l and d.col < col) then target = d; break end
    end
    target = target or list[#list]
  end
  nn.set_cursor(target.line + 1, target.col)
end
function M.next_diagnostic() diag_jump(1) end
function M.prev_diagnostic() diag_jump(-1) end

function M.diagnostics_list()
  local list = M.diagnostics[nn.buf()] or {}
  if #list == 0 then nn.message("No diagnostics"); return end
  local sev = { "E", "W", "I", "H" }
  local items = {}
  for i, d in ipairs(list) do
    items[i] = string.format("%s %4d:%-3d %s", sev[d.severity] or "?", d.line + 1, d.col + 1, (d.message:gsub("\n.*", "")))
  end
  local i = nn.menu(items, "Diagnostics")
  if i then nn.set_cursor(list[i].line + 1, list[i].col) end
end

function M.status()
  local lines = {}
  local any = false
  for _, c in pairs(clients) do
    any = true
    lines[#lines + 1] = string.format("%s  (%s)", c.name, c.ready and "ready" or "starting")
    lines[#lines + 1] = "  root: " .. c.root
    local bufs = {}
    for b, cc in pairs(buf_client) do if cc == c then bufs[#bufs + 1] = nn.path(b) or tostring(b) end end
    for _, p in ipairs(bufs) do lines[#lines + 1] = "  file: " .. p end
    lines[#lines + 1] = ""
  end
  if not any then lines[#lines + 1] = "No language servers running." end
  lines[#lines + 1] = "Configured file types:"
  local fts = {}
  for ft, cfg in pairs(M.servers) do
    local _, name = pick_cmd(cfg)
    fts[#fts + 1] = string.format("  %-11s %s", ft, name and (name .. " (found)") or "(not installed)")
  end
  table.sort(fts)
  for _, l in ipairs(fts) do lines[#lines + 1] = l end
  nn.popup(lines, "Language servers")
end

function M.show_log()
  local c = buf_client[nn.buf()]
  if not c then for _, cc in pairs(clients) do c = cc; break end end
  if not c or #c.log == 0 then nn.message("LSP log is empty"); return end
  nn.popup(c.log, c.name .. " log")
end

---------------------------------------------------------------------------
-- keys & commands
---------------------------------------------------------------------------
nn.keymap("C-Space", M.complete, "LSP: complete")
nn.keymap("F12", M.definition, "LSP: go to definition")
nn.keymap("S-F12", M.references, "LSP: find references")
nn.keymap("M-k", M.hover, "LSP: hover info")
nn.keymap("F2", function() M.rename("") end, "LSP: rename symbol")
nn.keymap("F8", M.next_diagnostic, "Next diagnostic")
nn.keymap("S-F8", M.prev_diagnostic, "Previous diagnostic")
nn.keymap("M-j", M.jump_back, "Jump back")
nn.keymap("M-f", M.format, "LSP: format file")

nn.command("lsp", function(a)
  local sub, rest = a:match("^(%S*)%s*(.*)$")
  if sub == "" or sub == "status" then M.status()
  elseif sub == "start" then if M.attach(nn.buf()) then nn.message("Starting language server...") end
  elseif sub == "stop" then M.stop(buf_client[nn.buf()])
  elseif sub == "restart" then
    local c = buf_client[nn.buf()]
    M.stop(c)
    nn.defer(300, function() M.attach(nn.buf()) end)
  elseif sub == "log" then M.show_log()
  else nn.message("usage: lsp [status|start|stop|restart|log]", true) end
end, "Language server: status|start|stop|restart|log")
nn.command("def", M.definition, "Go to definition")
nn.command("refs", M.references, "Find references")
nn.command("hover", M.hover, "Show hover info")
nn.command("rename", function(a) M.rename(a) end, "Rename symbol [NEWNAME]")
nn.command("format", M.format, "Format file with the language server")
nn.command("diagnostics", M.diagnostics_list, "List diagnostics")
nn.command("back", M.jump_back, "Jump back after go-to-definition")

return M
