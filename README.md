# neonano

[![build](https://github.com/trameathia/neonano/actions/workflows/build.yml/badge.svg)](https://github.com/trameathia/neonano/actions/workflows/build.yml)

**nano's simplicity, Neovim's extensibility.**

neonano is a modeless terminal text editor. It opens and behaves like GNU nano: you type and the text goes in, `^S` saves, `^X` exits, and the shortcut bar sits at the bottom. Underneath, it has what made Neovim take over from Vim:

- **Lua configuration and plugins**: `~/.config/neonano/init.lua` plus a `plugins/` folder.
- **Built-in LSP client**: diagnostics, completion, hover, go-to-definition, references, rename and format.
- **Async jobs and timers**: run shell commands and language servers without freezing the UI.
- **Splits, tabs and multiple buffers**.
- **Mouse support, bracketed paste, true color, UTF-8**.
- **Syntax highlighting for [21 languages](#supported-languages)**. You can add more from Lua.
- **Runs natively on Linux, macOS, the BSDs and Windows.** It's built on libuv, the same cross-platform event-loop library Neovim uses.
- **A single binary.** Lua 5.4 and libuv are bundled and statically linked, and the Lua runtime is compiled in. The Windows build is one `neonano.exe` with no DLLs to ship.

It's written in C with embedded Lua and libuv, the same stack as Neovim.

![neonano editing Python and Lua side by side, with a pyright error shown](screenshot.png)

## Download

Get the latest [release](https://github.com/trameathia/neonano/releases):

- **Windows:** `neonano-windows-x86_64.msi` installs to Program Files, adds a Start menu entry, and puts `neonano` and `nn` on your PATH. Open a new terminal afterwards. The installer isn't code-signed yet, so SmartScreen may warn on first run; choose **More info → Run anyway**. If you'd rather not install, `neonano-windows-x86_64.zip` holds the same portable `neonano.exe` and `nn.exe`.
- **Linux (x64):** `neonano-linux-x86_64.tar.gz`. Unpack it and run `./nn`, or copy `neonano` and the `nn` link onto your PATH.
- **macOS:** build from source (see below). Unpack and run `neonano`, or `neonano.exe` on Windows. Nothing else needs installing.

## Updating

- **Inside the editor:** `^T update` checks GitHub for a newer release, then downloads and installs it.
- **From a terminal:** `nn --update` does the same, and `nn --check-update` only reports.
- **Automatically:** neonano checks once a day in the background and shows a one-line notice when a new version is out. Turn this off with `nn.update.auto_check = false` in your config, or set `NEONANO_NO_UPDATE_CHECK=1`.

How each install gets updated:

- **Windows (MSI):** neonano downloads the new installer and closes while it runs.
- **Windows (zip):** the exe files are swapped next to each other.
- **Linux:** the binary is replaced in place. If it lives somewhere you can't write to, such as `/usr/local/bin`, run `sudo nn --update`.
- **macOS:** there are no prebuilt binaries yet, so `git pull` and rebuild.

Downloads use `curl`, which is built into Windows 10 and 11.

## Building

### Any platform (CMake, recommended)

You need CMake 3.15 or newer and a C compiler. Lua and libuv are included in `deps/`, so there's nothing else to install.

```sh
cmake -S . -B build
cmake --build build --config Release
cmake --install build          # optional; or copy build/neonano wherever you like
```

### Windows

Use either of these toolchains:

- **Visual Studio 2019 or newer:** open a "Developer PowerShell" and run the three CMake commands above. The exe ends up in `build\Release\neonano.exe`.
- **MSYS2 / MinGW-w64:** `pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake`, then run the same CMake commands.

You can also cross-compile from Linux:

```sh
sudo apt install mingw-w64 cmake
cmake -S . -B build-win -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc
cmake --build build-win      # -> build-win/neonano.exe
```

Run it in **Windows Terminal** (recommended) or the regular console on Windows 10 1809 or newer. Both understand the escape sequences neonano draws with.

### Unix shortcut (Makefile with system libraries)

If you'd rather link against your system's Lua 5.4 and libuv:

| System | Install dependencies |
|---|---|
| Debian / Ubuntu | `sudo apt install build-essential pkg-config liblua5.4-dev libuv1-dev` |
| Fedora | `sudo dnf install gcc make pkgconf lua-devel libuv-devel` |
| Arch | `sudo pacman -S base-devel lua libuv` |
| macOS (Homebrew) | `brew install lua libuv pkg-config` |

```sh
make
sudo make install          # installs neonano + the nn link to /usr/local/bin (PREFIX=... to change)
```

With CMake, `-DNN_SYSTEM_DEPS=ON` does the same thing.

### Tests

`python3 tests/run_tests.py` runs the end-to-end tests. They need `pip install pyte`, and work on Unix only, because they drive the editor through a pseudo-terminal.

## Usage

`nn` is a short alias for `neonano`. Both are installed and work the same way.

```sh
neonano file.txt              # open a file
neonano a.c b.c               # each file opens in its own tab
neonano +42 file.py           # start on line 42 (+42,8 for a column too)
neonano -R notes.md           # read-only
neonano --clean               # skip your config and plugins
neonano -u my.lua file        # use a different config file
nn --update                   # update to the latest release
```

`M-` means Alt, or Esc followed by the key, the same as in nano. `S-` is Shift.

### Keys

These are nano's bindings, plus some extras:

| Key | Action | Key | Action |
|---|---|---|---|
| `^G` / `F1` | Help (lists every binding) | `^X` | Close window / exit |
| `^S` | Save | `^O` | Write out (save as) |
| `^R` | Insert a file | `M-O` | Open a file in a new tab |
| `^W` / `^F` | Search | `^Q` | Search backwards |
| `M-W` / `F3` | Next match | `M-Q` | Previous match |
| `^\` / `M-R` | Replace | `^_` / `M-G` | Go to line[,column] |
| `^K` | Cut line or selection | `^U` | Paste |
| `M-6` | Copy line or selection | `M-A` / `^^` | Set mark (start selection) |
| `M-U` / `^Z` | Undo | `M-E` | Redo |
| `Shift+arrows` | Select | `M-Shift-A` | Select all |
| `Tab` / `S-Tab` | Indent / unindent (works on selections) | `M-3` / `M-;` | Toggle comment |
| `M-Up` / `M-Down` | Move line(s) up/down | `M-D` | Duplicate line(s) |
| `^C` | Show cursor position | `^T` / `M-X` | **Command prompt** |
| `M-S` / `M-V` | Split horizontally / vertically | `M-Tab` / `F6` | Next window |
| `M-T` | New tab | `M-,` / `M-.` | Previous / next tab |
| `M-B` | Switch buffer | `M-]` | Matching bracket |
| `M-N` | Line numbers | `M-P` | Show whitespace |
| `M-M` | Mouse on/off | `M-H` | Help bar on/off |
| `^Space` | LSP completion | `F12` | Go to definition |
| `M-K` | Hover info | `S-F12` | Find references |
| `F2` | Rename symbol | `M-F` | Format file |
| `F8` / `S-F8` | Next / previous diagnostic | `M-J` | Jump back |

Prefer Ctrl-C/V/X/Z/Y/Q shortcuts? Put `nn.use_modern_keys()` in your config.

### Commands (`^T`)

| Command | What it does |
|---|---|
| `w [file]`, `q`, `q!`, `wq`, `x`, `qa`, `qa!` | Save and quit, the Vim way |
| `e file`, `tabnew file`, `sp [file]`, `vs [file]` | Open files in a window, tab or split |
| `ls` / `b N` | List or switch buffers |
| `set number tabsize=2 noautoindent mouse!` | Set options. `set` alone lists them |
| `lua <code>`, `lua =expr` | Run Lua or print a value |
| `sh <cmd>` / `! <cmd>` | Run a shell command and show its output |
| `filter <cmd>`, `sort` | Pipe the selection (or the whole buffer) through a command |
| `syntax [ft]`, `colorscheme [name]` | Change the file type or theme |
| `comment`, `trim`, `goto L,C` | Editing helpers |
| `lsp [status\|start\|stop\|restart\|log]` | Manage language servers |
| `def`, `refs`, `hover`, `rename [new]`, `format`, `diagnostics`, `back` | LSP features |
| `config`, `reload`, `messages`, `help` | Edit or reload your config, view the error log, get help |

## Supported languages

These 21 file types have built-in highlighting. The file type is picked from the file's extension or name, or from its `#!` line. `^T syntax` lets you choose one by hand, and `^T syntax python` sets it directly.

| Language | File type name | Detected from |
|---|---|---|
| C | `c` | `.c`, `.h` |
| C++ | `cpp` | `.cpp`, `.cc`, `.cxx`, `.hpp`, `.hh`, `.hxx`, `.ino` |
| Python | `python` | `.py`, `.pyw`, `.pyi`, `#!` python scripts |
| Lua | `lua` | `.lua`, `#!` lua scripts |
| JavaScript | `javascript` | `.js`, `.mjs`, `.cjs`, `.jsx`, `#!` node scripts |
| TypeScript | `typescript` | `.ts`, `.tsx`, `.mts`, `.cts` |
| Rust | `rust` | `.rs` |
| Go | `go` | `.go` |
| Shell (sh, Bash, Zsh) | `sh` | `.sh`, `.bash`, `.zsh`, `.bashrc`, `.zshrc`, `.profile`, `.bash_profile`, `#!` sh/bash/zsh scripts |
| JSON | `json` | `.json`, `.jsonc` |
| YAML | `yaml` | `.yaml`, `.yml` |
| TOML | `toml` | `.toml` |
| Makefile | `make` | `Makefile`, `makefile`, `GNUmakefile`, `.mk`, `.mak` |
| HTML / XML / SVG | `html` | `.html`, `.htm`, `.xml`, `.svg` |
| CSS / SCSS / Less | `css` | `.css`, `.scss`, `.less` |
| Java / Kotlin | `java` | `.java`, `.kt` |
| SQL | `sql` | `.sql` |
| Ruby | `ruby` | `.rb`, `#!` ruby scripts |
| Markdown | `markdown` | `.md`, `.markdown` |
| Diff / patch | `diff` | `.diff`, `.patch` |
| Dockerfile | `dockerfile` | `Dockerfile`, `Containerfile` |

The definitions live in [`runtime/syntax.lua`](runtime/syntax.lua). To add a language, or change one, call `nn.syntax{...}` in your config (see [Syntax](#syntax) under the Lua API). Language-server features (completion, diagnostics and so on) are a separate list; see [Language servers](#language-servers).

## Configuration

Run `^T config` to create and open your config file:

- **Linux and macOS:** `~/.config/neonano/init.lua` (or `$XDG_CONFIG_HOME/neonano/init.lua`)
- **Windows:** `%LOCALAPPDATA%\neonano\init.lua`
 Every `.lua` file in the `plugins/` folder next to it loads afterwards, in alphabetical order. Modules in the `lua/` folder there can be loaded with `require`.

```lua
nn.opt.number = true
nn.opt.tabsize = 4
nn.opt.expandtab = true
nn.opt.cursorline = true
nn.colorscheme("neon")              -- or "classic"

nn.keymap("F5", function() nn.cmd("sh make") end, "Build")
nn.keymap("C-p", "command")         -- bind a key to any built-in action

nn.command("now", function() nn.insert(os.date("%Y-%m-%d %H:%M")) end, "Insert timestamp")

nn.on("BufWritePre", function() nn.cmd("trim") end, { filetype = "python" })

nn.lsp.setup("python", { cmd = { "pylsp" } })
```

See `examples/init.lua` and `examples/plugins/` for more.

### Options

| Option | Default | Description |
|---|---|---|
| `tabsize` | 4 | Width of a tab |
| `expandtab` | false | Insert spaces instead of tabs |
| `autoindent` / `smartindent` | true / true | Keep indentation, and add a level after `{` `(` `[` or a Python `:` |
| `number` | false | Line numbers |
| `cursorline` | false | Highlight the current line |
| `mouse` | true | Mouse support |
| `helpbar` | true | nano-style shortcut lines |
| `syntax` | true | Syntax highlighting |
| `whitespace` | false | Show tabs and trailing spaces |
| `ignorecase` | false | Case-insensitive search |
| `scrolloff` | 2 | Lines kept visible around the cursor |
| `trimtrailing` | false | Strip trailing whitespace when saving |
| `finalnewline` | true | End files with a newline |
| `osc52` | false | Copy to the system clipboard through the terminal (works over SSH) |

## Lua API

Everything lives in the global `nn` table. In the buffer functions, `buf` is a buffer id, and `0` or `nil` means the current buffer. Lines are 1-based. Columns are 0-based byte offsets.

**Buffers and text**

```
nn.buf()                         current buffer id
nn.buffers()                     all buffer ids
nn.line_count(buf)
nn.get_line(buf, n)
nn.get_lines(buf, first, last)   inclusive; negative counts from the end (-1 = last)
nn.set_lines(buf, first, last, {lines})  replace a line range (one undo step)
nn.get_text(buf)
nn.set_text(buf, sl, sc, el, ec, text)   0-based range replace (like nvim_buf_set_text); returns end line, col
nn.insert(text)                  insert at the cursor
nn.cursor() / nn.set_cursor(line, col)
nn.selection()                   text, start_line, start_col, end_line, end_col (or nil)
nn.path(buf), nn.filetype(buf), nn.set_filetype(buf, ft)
nn.modified(buf), nn.version_of(buf)
nn.undo_group()                  start a new undo step
nn.open(path, "edit"|"tab"|"split"|"vsplit"), nn.load(path), nn.show_buffer(buf)
nn.set_diagnostics(buf, {{line=, col=, end_line=, end_col=, severity=1..4, message=}})
```

**UI**

```
nn.message(text, is_error)       message line
nn.prompt(msg, default)          returns string or nil
nn.confirm(msg)                  y/n, returns boolean
nn.menu(items, title)            selectable list, returns index or nil
nn.popup(lines_or_string, title) scrollable info box
nn.hl(group, {fg=, bg=, bold=, italic=, underline=, reverse=})   colors: 0-255, "#rrggbb", "red", "brightblue"...
nn.helpbar({{"^S", "Save"}, ...})
nn.colorscheme(name)             add your own in nn.colorschemes
nn.redraw(), nn.screen(), nn.quit(force)
```

Highlight groups: `normal comment keyword type string number preproc function constant operator selection search linenr linenr_current status status_inactive title helpkey helptext message errormsg diag_error diag_warn diag_info diag_hint tab tab_selected popup popup_selected popup_border whitespace separator cursorline`.

**Keys, commands, events and actions**

```
nn.keymap(key, action_name_or_function, desc)   keys: "C-s", "M-x", "S-Up", "C-S-Left", "F5", "Enter", "Tab", "Esc"...
nn.command(name, function(args, bang) end, desc)
nn.cmd("vs other.c")                            run a command line
nn.action(name)                                 run a built-in action; nn.actions() lists them
nn.on(event, function(buf, event) end, {filetype = "c"})   returns a handle for nn.off(event, handle)
```

Events: `Start`, `BufRead`, `BufEnter`, `BufChanged`, `BufWritePre`, `BufWrite`, `BufClose`, `CursorMoved`, `Quit`.

**Jobs and timers**

```
id = nn.spawn({"cmd", "arg"}, {on_stdout=fn(data), on_stderr=fn(data), on_exit=fn(code), cwd=dir})
nn.send(id, data), nn.close_stdin(id), nn.kill(id)
t = nn.defer(ms, fn), nn.cancel(t), nn.now()
nn.shell("cmd", function(output, code) end)     convenience wrapper (sh on Unix, cmd.exe on Windows)
nn.shell_cmd(cmdline)                           the argv used for shell commands; override to use e.g. PowerShell
nn.executable(name), nn.resolve_cmd(argv)       PATH lookup (honours PATHEXT and .cmd shims on Windows)
nn.os, nn.is_windows, nn.path_sep               platform info
nn.update.update(), nn.update.latest(cb)        self-update (see "Updating")
nn.readdir(dir), nn.stat(path), nn.realpath(path), nn.mkdirp(dir)
```

**Syntax**

```lua
nn.syntax {
  name = "zig", extensions = { "zig" },
  keywords = { "fn", "const", "var", "pub", "return", "if", "else", "while", "for" },
  types = { "u8", "i32", "usize", "bool", "void" },
  constants = { "true", "false", "null", "undefined" },
  line_comment = "//", strings = "\"'",
}
```

Other fields: `filenames`, `shebang`, `block_comment = {"/*","*/"}`, `multiline_strings = {'"""'}`, `preprocessor = "#"`, `numbers`, `functions`, `operators`, and `comment` (used by comment toggling).

## Language servers

A server starts automatically the first time you open a file of a matching type, as long as its binary is on your `PATH`:

| Language | Servers tried |
|---|---|
| C / C++ | clangd, ccls |
| Python | pyright, basedpyright, pylsp, jedi-language-server |
| Rust | rust-analyzer |
| Go | gopls |
| JS / TS | typescript-language-server |
| Lua | lua-language-server |
| Shell | bash-language-server |
| JSON / CSS / HTML | vscode-langservers-extracted |
| Others | jdtls, ruby-lsp/solargraph, yaml-language-server, taplo |

On Windows, npm-installed servers (`.cmd` shims such as `pyright-langserver.cmd`) are run through `cmd.exe` automatically. `^T lsp` shows what's running and what's installed. To configure or disable a server:

```lua
nn.lsp.setup("rust", { cmd = { "rust-analyzer" }, settings = { ["rust-analyzer"] = { check = { command = "clippy" } } } })
nn.lsp.setup("python", false)
nn.lsp.autostart = false   -- start manually with ^T lsp start
```

## Neovim features not included

This is a first release, so some of Neovim's features aren't here yet:

- **Modal editing.** This is left out on purpose: it's nano.
- **Tree-sitter.** Highlighting is keyword and regex-style per line, with multi-line comments and strings.
- **Built-in terminal emulator**, remote plugins and the msgpack-RPC API.
- **Soft wrap.** Long lines scroll horizontally.
- **Folding, macros, registers, marks beyond the selection mark, and spell checking.**
- **LSP extras**: signature help, code actions, semantic tokens and inlay hints.
- **Incremental document sync.** Neonano sends the full text after a 200 ms debounce.
- **Regex search.** Search is plain text, optionally case-insensitive.
- **Suspend (`M-Z`) on Windows**, which has no equivalent of Ctrl-Z job control.

### Windows status

The Windows build compiles cleanly and uses the same code paths as the tested Unix build: libuv for the terminal, processes, timers and files. It hasn't yet been exercised interactively on a real Windows machine, so treat it as beta and please report anything odd. One known limitation: config files are loaded through Lua's standard `io` library, which on Windows can't open paths containing non-ASCII characters. If your Windows user name has such characters, set `XDG_CONFIG_HOME` to an ASCII path.

Many of these can be added as Lua plugins on top of the API above.

## Project layout

```
src/editor.c    layout, rendering, prompts, actions, input loop, main()
src/buffer.c    text storage, file I/O, undo/redo, UTF-8
src/term.c      terminal on libuv (uv_tty): raw mode, key/mouse/paste decoding
src/syntax.c    highlighter
src/lua_api.c   the nn.* API
src/jobs.c      child processes and timers (uv_spawn, uv_timer) + the event queue
src/platform.c  files, paths, environment, wcwidth, UTF-8 entry point on Windows
runtime/*.lua   bootstrap, defaults/keymaps/commands, syntax defs, JSON, LSP client
                (compiled into the binary by cmake/embed.cmake or tools/embed.c)
deps/           bundled Lua 5.4.7 and libuv 1.52.1 (both MIT licensed)
tests/          pty-driven end-to-end tests
packaging/      Windows installer (WiX), icon and version resource
.github/        CI: builds and tests on Linux and Windows (macOS job present but disabled); publishes releases
```

## License

MIT. See `LICENSE`. The bundled Lua (`deps/lua`, license at the end of `lua.h`) and libuv (`deps/libuv/LICENSE`) are MIT licensed as well.
