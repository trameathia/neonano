-- Self-update from GitHub releases.
--   ^T update          check, download and install the latest release
--   nn --update        the same, from a terminal
--   nn --check-update  only report whether a newer release exists
-- Downloads use curl (built into Windows 10/11 and most Unix systems), with
-- PowerShell or wget as fallbacks. Set nn.update.auto_check = false to turn
-- off the once-a-day background check, or set NEONANO_NO_UPDATE_CHECK=1.
local json = require("nn.json")
local M = {}

M.repo = "trameathia/neonano"
M.auto_check = os.getenv("NEONANO_NO_UPDATE_CHECK") == nil
M.interval = 24 * 60 * 60

local function vparse(s)
  local a, b, c = tostring(s or ""):match("(%d+)%.(%d+)%.?(%d*)")
  if not a then return nil end
  return { tonumber(a), tonumber(b), tonumber(c) or 0 }
end

local function newer(a, b)
  if not a or not b then return false end
  for i = 1, 3 do if a[i] ~= b[i] then return a[i] > b[i] end end
  return false
end
M.vparse, M.newer = vparse, newer

local function first_line(s) return (tostring(s or ""):match("[^\r\n]+") or "") end

local function run(cmd, cb)
  local out, err = {}, {}
  local id, e = nn.spawn(nn.resolve_cmd(cmd), {
    on_stdout = function(d) out[#out + 1] = d end,
    on_stderr = function(d) err[#err + 1] = d end,
    on_exit = function(code) cb(code, table.concat(out), table.concat(err)) end,
  })
  if not id then cb(-1, "", e) end
end

local function download_cmd(url, dest)
  if nn.executable("curl") then
    local c = { "curl", "-fsSL", "--retry", "2", "--max-time", "300",
                "-H", "User-Agent: neonano/" .. nn.version, url }
    if dest then c[#c + 1] = "-o"; c[#c + 1] = dest end
    return c
  end
  if nn.is_windows then
    local ps = "$ProgressPreference='SilentlyContinue'; [Net.ServicePointManager]::SecurityProtocol='Tls12'; "
    if dest then ps = ps .. string.format("Invoke-WebRequest -UseBasicParsing -Uri '%s' -OutFile '%s'", url, dest)
    else ps = ps .. string.format("(Invoke-WebRequest -UseBasicParsing -Uri '%s').Content", url) end
    return { "powershell", "-NoProfile", "-NonInteractive", "-Command", ps }
  end
  if nn.executable("wget") then return { "wget", "-q", "-O", dest or "-", url } end
end

local function tmpfile(name)
  return (nn.tmpdir() or ".") .. nn.path_sep .. "neonano-update-" .. name
end

local function copy_file(src, dst)
  local i, e = io.open(src, "rb")
  if not i then return false, e end
  local data = i:read("a")
  i:close()
  local o, e2 = io.open(dst, "wb")
  if not o then return false, e2 end
  o:write(data)
  o:close()
  return true
end

local function dir_of(p) return p:match("^(.*)[/\\]") or "." end

--- Fetch the latest release: cb(err, { tag, version, assets = { name = url }, url })
function M.latest(cb)
  local cmd = download_cmd("https://api.github.com/repos/" .. M.repo .. "/releases/latest")
  if not cmd then return cb("curl (or wget/PowerShell) is needed to check for updates") end
  run(cmd, function(code, out, err)
    if code ~= 0 then return cb("could not reach GitHub" .. (err ~= "" and (": " .. first_line(err)) or "")) end
    local ok, rel = pcall(json.decode, out)
    if not ok or type(rel) ~= "table" or not rel.tag_name then return cb("unexpected answer from GitHub") end
    local assets = {}
    for _, a in ipairs(rel.assets or {}) do assets[a.name] = a.browser_download_url end
    cb(nil, { tag = rel.tag_name, version = vparse(rel.tag_name), assets = assets, url = rel.html_url })
  end)
end

function M.installed_by_msi()
  local exe = (nn.exepath() or ""):lower()
  local pf = (os.getenv("ProgramFiles") or "C:\\Program Files"):lower()
  return exe:sub(1, #pf) == pf
end

--- Which download fits this machine: name, kind ("msi" | "zip" | "tar") or nil, reason
function M.platform_asset()
  local arch = (nn.arch() or ""):lower()
  local x64 = arch == "x86_64" or arch == "amd64" or arch == "x64"
  if nn.is_windows then
    if not x64 then return nil, "there's no prebuilt Windows build for " .. arch end
    if M.installed_by_msi() then return "neonano-windows-x86_64.msi", "msi" end
    return "neonano-windows-x86_64.zip", "zip"
  elseif nn.os == "linux" then
    if not x64 then return nil, "there's no prebuilt Linux build for " .. arch end
    return "neonano-linux-x86_64.tar.gz", "tar"
  end
  return nil, "there's no prebuilt download for " .. nn.os .. "; update your clone and rebuild (git pull && cmake --build build)"
end

-- Linux: unpack, then atomically replace the running binary (safe on Unix).
local function install_tar(file, done)
  local dir = tmpfile("unpacked")
  nn.mkdirp(dir)
  run({ "tar", "-xzf", file, "-C", dir }, function(code, _, err)
    if code ~= 0 then return done("could not unpack the download: " .. first_line(err)) end
    local new = dir .. "/neonano-linux-x86_64/neonano"
    local target = nn.realpath(nn.exepath()) or nn.exepath()
    local staged = target .. ".new"
    if not copy_file(new, staged) then
      return done("no permission to replace " .. target .. ". Run:  sudo nn --update")
    end
    nn.chmod(staged, 493) -- 0755
    local ok, e = os.rename(staged, target)
    if not ok then os.remove(staged); return done("could not replace " .. target .. ": " .. tostring(e)) end
    -- make sure the short `nn` name exists next to it
    local link = dir_of(target) .. "/nn"
    if not nn.stat(link) then os.execute("ln -s neonano '" .. link .. "' 2>/dev/null") end
    done(nil)
  end)
end

-- Windows portable (zip): a running .exe can't be overwritten but can be
-- renamed, so move the old ones aside and copy the new ones in.
local function install_zip(file, done)
  local dir = tmpfile("unpacked")
  nn.mkdirp(dir)
  -- Windows 10+ ships bsdtar as tar.exe, which reads zip files
  run({ "tar", "-xf", file, "-C", dir }, function(code, _, err)
    if code ~= 0 then return done("could not unpack the download: " .. first_line(err)) end
    local src = dir .. "\\neonano-windows-x86_64\\"
    local bindir = dir_of(nn.exepath())
    for _, name in ipairs({ "neonano.exe", "nn.exe" }) do
      local target = bindir .. "\\" .. name
      os.remove(target .. ".old")
      os.rename(target, target .. ".old")
      local ok, e = copy_file(src .. name, target)
      if not ok then
        os.rename(target .. ".old", target)
        return done("could not write " .. target .. ": " .. tostring(e))
      end
    end
    done(nil)
  end)
end

-- Windows installed (MSI): hand over to the installer; it replaces the files
-- after neonano exits.
local function install_msi(file, done)
  local msiexec = (os.getenv("SystemRoot") or "C:\\Windows") .. "\\System32\\msiexec.exe"
  local pid, err = nn.spawn_detached({ msiexec, "/i", file, "/passive" })
  if not pid then return done("could not start the installer: " .. tostring(err)) end
  done(nil)
end

local function cleanup(...)
  for _, p in ipairs({ ... }) do
    if nn.stat(p) == "directory" then
      local cmd = nn.is_windows and nn.shell_cmd('rmdir /s /q "' .. p .. '"') or { "rm", "-rf", p }
      nn.spawn(cmd, {})
    elseif p then
      os.remove(p)
    end
  end
end

local function any_modified()
  for _, id in ipairs(nn.buffers()) do if nn.modified(id) then return true end end
  return false
end

--- Check for, download and install the latest release.
--- opts.cli: running as `nn --update` (no prompts); opts.on_done(err_or_nil, msg)
function M.update(opts)
  opts = opts or {}
  local function finish(msg, is_err)
    nn.message(msg, is_err)
    if opts.on_done then opts.on_done(is_err, msg) end
  end
  nn.message("Checking for updates...")
  M.latest(function(err, rel)
    if err then return finish(err, true) end
    if not newer(rel.version, vparse(nn.version)) then
      return finish("neonano " .. nn.version .. " is up to date")
    end
    local asset, kind = M.platform_asset()
    if not asset then return finish("neonano " .. rel.tag .. " is available, but " .. kind, true) end
    local url = rel.assets[asset]
    if not url then return finish("release " .. rel.tag .. " has no " .. asset .. " download yet", true) end
    if not opts.cli then
      if kind == "msi" and any_modified() then
        return finish("neonano " .. rel.tag .. " is available. Save your files, then run update again (it closes neonano).", true)
      end
      local q = kind == "msi" and ("Install neonano " .. rel.tag .. "? neonano will close while the installer runs.")
                or ("Install neonano " .. rel.tag .. "?")
      if not nn.confirm(q) then return finish("Update cancelled") end
    end
    nn.message("Downloading " .. asset .. "...")
    local file = tmpfile(asset)
    local cmd = download_cmd(url, file)
    if not cmd then return finish("curl (or wget/PowerShell) is needed to download updates", true) end
    run(cmd, function(code, _, e)
      if code ~= 0 then return finish("download failed: " .. first_line(e), true) end
      local install = kind == "msi" and install_msi or kind == "zip" and install_zip or install_tar
      install(file, function(ierr)
        if kind ~= "msi" then cleanup(file, tmpfile("unpacked")) end  -- the MSI is still needed by msiexec
        if ierr then return finish(ierr, true) end
        if kind == "msi" then
          finish("Installing neonano " .. rel.tag .. " (approve the Windows prompt if asked)")
          if not opts.cli then nn.defer(300, function() nn.quit(true) end) end
        else
          finish("Updated to neonano " .. rel.tag .. (opts.cli and "" or ". Restart neonano to use it."))
        end
      end)
    end)
  end)
end

--- Quiet background check, at most once per M.interval.
function M.maybe_check()
  if not M.auto_check then return end
  local stamp = nn.config_dir .. nn.path_sep .. "update-check"
  local f = io.open(stamp, "r")
  local last = f and tonumber(f:read("l")) or 0
  if f then f:close() end
  if os.time() - last < M.interval then return end
  nn.mkdirp(nn.config_dir)
  local w = io.open(stamp, "w")
  if w then w:write(tostring(os.time())); w:close() end
  M.latest(function(err, rel)
    if err or not newer(rel.version, vparse(nn.version)) then return end
    nn.message("neonano " .. rel.tag .. " is available. Run ^T update to install it.")
  end)
end

-- headless entry point used by `nn --update` / `nn --check-update`
function nn._cli(mode)
  nn._cli_done, nn._cli_status = false, 0
  local function done(is_err) nn._cli_status = is_err and 1 or 0; nn._cli_done = true end
  if mode == "check" then
    M.latest(function(err, rel)
      if err then nn.message(err, true); return done(true) end
      if newer(rel.version, vparse(nn.version)) then
        nn.message("neonano " .. rel.tag .. " is available (you have " .. nn.version .. "). Run: nn --update")
      else
        nn.message("neonano " .. nn.version .. " is up to date")
      end
      done(false)
    end)
  else
    M.update({ cli = true, on_done = function(is_err) done(is_err) end })
  end
end

-- leftovers from a previous portable update on Windows
if nn.is_windows then
  local exe = nn.exepath()
  if exe then
    local bindir = dir_of(exe)
    os.remove(bindir .. "\\neonano.exe.old")
    os.remove(bindir .. "\\nn.exe.old")
  end
end

nn.on("Start", function() nn.defer(1500, M.maybe_check) end)
nn.command("update", function() M.update() end, "Download and install the latest neonano")

return M
