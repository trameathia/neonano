-- Git helpers: ^T blame shows `git blame` for the current line,
-- ^T gitdiff shows the diff of the current file in a popup.
nn.command("blame", function()
  local path = nn.path()
  if not path then return nn.message("No file", true) end
  local line = nn.cursor()
  local dir = path:match("^(.*)/") or "."
  nn.shell(string.format("cd '%s' && git blame -L %d,%d -- '%s'", dir, line, line, path), function(out, code)
    nn.message(code == 0 and (out:gsub("\n$", "")) or "git blame failed", code ~= 0)
  end)
end, "git blame the current line")

nn.command("gitdiff", function()
  local path = nn.path()
  if not path then return nn.message("No file", true) end
  local dir = path:match("^(.*)/") or "."
  nn.shell(string.format("cd '%s' && git --no-pager diff -- '%s'", dir, path), function(out)
    if out == "" then return nn.message("No changes") end
    nn.popup(out, "git diff")
  end)
end, "Show git diff for this file")
