#!/usr/bin/env python3
"""End-to-end tests: drive neonano in a pseudo-terminal and check results.
Run with:  python3 tests/run_tests.py      (needs `pip install pyte`)
"""
import os, shutil, sys, tempfile, time, traceback
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import NN

TMP = tempfile.mkdtemp(prefix="nntest")
ENV = {"HOME": TMP, "XDG_CONFIG_HOME": os.path.join(TMP, "cfg"), "NEONANO_NO_UPDATE_CHECK": "1"}
passed = failed = 0


def f(name, text=""):
    p = os.path.join(TMP, name)
    with open(p, "w") as fh:
        fh.write(text)
    return p


def read(p):
    with open(p) as fh:
        return fh.read()


def test(fn):
    global passed, failed
    try:
        fn()
        passed += 1
        print(f"  ok   {fn.__name__}")
    except Exception:
        failed += 1
        print(f"  FAIL {fn.__name__}")
        traceback.print_exc()


def nn(*a, **k):
    return NN(*a, env=ENV, **k)


@test
def type_save_quit():
    p = f("a.txt")
    os.remove(p)
    n = nn(p)
    n.send("hello\rworld")
    n.keys("C-s")
    assert read(p) == "hello\nworld\n", repr(read(p))
    n.keys("C-x")
    time.sleep(0.2)
    n.pump(0.3)
    assert not n.alive()
    # the terminal must be restored exactly: leave the alternate screen,
    # turn off mouse reporting and bracketed paste
    for seq in (b"\x1b[?1049l", b"\x1b[?1000l", b"\x1b[?1006l", b"\x1b[?2004l", b"\x1b[?25h"):
        assert seq in n.raw, seq
    assert n.raw.rstrip(b"\r\n").endswith(b"\x1b[?1049l"), n.raw[-40:]


@test
def autoindent_and_tabs():
    p = f("b.py", "")
    n = nn(p)
    n.keys("C-t"); n.send("set expandtab tabsize=4\r")
    n.send("def f():\r"); n.send("x = 1\ry = 2")  # smartindent adds the indent after ":"
    n.keys("C-s")
    assert read(p) == "def f():\n    x = 1\n    y = 2\n", repr(read(p))
    n.close()


@test
def undo_redo_groups():
    p = f("c.txt", "abc\n")
    n = nn(p)
    n.keys("End"); n.send("def ghi")
    n.keys("M-u")
    assert n.line(1).strip() == "abcdef", n.line(1)
    n.keys("M-u")
    assert n.line(1).strip() == "abc", n.line(1)
    n.keys("M-e", "M-e")
    assert n.line(1).strip() == "abcdef ghi", n.line(1)
    n.close()


@test
def search_and_replace():
    p = f("d.txt", "foo bar\nbar foo\nfoo\n")
    n = nn(p)
    n.keys("C-\\"); n.send("foo\r"); n.send("baz\r"); n.send("a")
    n.keys("C-s")
    assert read(p) == "baz bar\nbar baz\nbaz\n", repr(read(p))
    n.keys("M-u")
    n.keys("C-s")
    assert read(p) == "foo bar\nbar foo\nfoo\n", repr(read(p))
    n.close()


@test
def cut_paste_lines():
    p = f("e.txt", "1\n2\n3\n4\n")
    n = nn(p)
    n.keys("C-k", "C-k", "Down", "C-u")
    n.keys("C-s")
    assert read(p) == "3\n1\n2\n4\n", repr(read(p))  # nano pastes above the cursor line
    n.close()


@test
def selection_copy_paste():
    p = f("f.txt", "hello world\n")
    n = nn(p)
    for _ in range(5):
        n.keys("S-Right")
    n.keys("M-6", "End", "C-u")
    n.keys("C-s")
    assert read(p) == "hello worldhello\n", repr(read(p))
    n.close()


@test
def bracketed_paste_is_one_undo():
    p = f("g.txt", "")
    n = nn(p)
    n.send("\x1b[200~line1\rline2\rline3\x1b[201~")
    n.keys("C-s")
    assert read(p) == "line1\nline2\nline3\n", repr(read(p))
    n.keys("M-u", "C-s")
    assert read(p) == "\n" or read(p) == "", repr(read(p))
    n.close()


@test
def utf8_editing():
    p = f("h.txt", "naïve\n")
    n = nn(p)
    n.keys("End", "Bksp", "Left", "Bksp")
    n.send("ï")
    n.keys("C-s")
    assert read(p) == "naïv\n", repr(read(p))
    n.close()


@test
def splits_and_tabs():
    p = f("i.txt", "x\n")
    q = f("j.txt", "y\n")
    n = nn(p, rows=24, cols=80)
    n.keys("M-v")
    assert "│" in n.line(2)
    n.keys("C-t"); n.send(f"tabnew {q}\r")
    assert "2:j.txt" in n.line(0), n.line(0)
    n.keys("C-x")
    assert "j.txt" not in n.line(0)
    n.close()


@test
def lua_api_and_commands():
    p = f("k.txt", "c\nb\na\n")
    n = nn(p)
    n.keys("C-t"); n.send("lua nn.set_lines(0, 1, -1, {'z', 'y'})\r")
    n.keys("C-s")
    assert read(p) == "z\ny\n", repr(read(p))
    n.keys("C-t"); n.send("sort\r"); n.pump(0.5)
    n.keys("C-s")
    assert read(p) == "y\nz\n", repr(read(p))
    n.keys("C-t"); n.send("lua =nn.line_count()\r")
    assert "[ 2 ]" in n.text()
    n.close()


@test
def comment_toggle_and_move_line():
    p = f("l.py", "a = 1\nb = 2\n")
    n = nn(p)
    n.keys("M-3", "C-s")
    assert read(p) == "# a = 1\nb = 2\n", repr(read(p))
    n.keys("M-3", "M-Down", "C-s")
    assert read(p) == "b = 2\na = 1\n", repr(read(p))
    n.close()


@test
def config_and_plugins():
    cfg = os.path.join(TMP, "cfg", "neonano")
    os.makedirs(os.path.join(cfg, "plugins"), exist_ok=True)
    with open(os.path.join(cfg, "init.lua"), "w") as fh:
        fh.write('nn.keymap("F5", function() nn.insert("F5!") end)\n')
    with open(os.path.join(cfg, "plugins", "p.lua"), "w") as fh:
        fh.write('nn.command("stamp", function() nn.insert("STAMP") end)\n')
    p = f("m.txt", "")
    n = nn(p)
    n.send("\x1b[15~")
    n.keys("C-t"); n.send("stamp\r")
    n.keys("C-s")
    assert read(p) == "F5!STAMP\n", repr(read(p))
    n.close()
    shutil.rmtree(cfg)


@test
def async_job():
    p = f("n.txt", "")
    n = nn(p)
    n.keys("C-t"); n.send("lua nn.shell('echo async-ok', function(out) nn.insert(out) end)\r")
    n.pump(0.6)
    n.keys("C-s")
    assert read(p).startswith("async-ok"), repr(read(p))
    n.close()


@test
def crlf_preserved():
    p = os.path.join(TMP, "o.txt")
    with open(p, "wb") as fh:
        fh.write(b"one\r\ntwo\r\n")
    n = nn(p)
    n.keys("End"); n.send("!")
    n.keys("C-s")
    with open(p, "rb") as fh:
        assert fh.read() == b"one!\r\ntwo\r\n"
    n.close()


@test
def resize():
    p = f("q.txt", "text\n")
    n = nn(p, rows=20, cols=60)
    import fcntl, struct, termios, signal
    fcntl.ioctl(n.fd, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 90, 0, 0))
    os.kill(n.pid, signal.SIGWINCH)
    n.screen.resize(30, 90)
    n.pump(0.4)
    n.keys("C-l")
    assert "^X Exit" in n.line(29), n.line(29)
    n.close()


@test
def large_file_speed():
    p = os.path.join(TMP, "big.c")
    with open(p, "w") as fh:
        for i in range(200000):
            fh.write(f"int v{i} = {i}; /* line {i} */\n")
    t = time.time()
    n = nn(p)
    n.send("\x1b[1;5F", 0.3)  # C-End
    assert n.wait_for("Ln 200000", 5), n.line(0)
    n.send("x")
    n.keys("C-s")
    took = time.time() - t
    assert took < 5, took
    n.close()


@test
def lsp_python():
    if not shutil.which("pyright-langserver"):
        print("       (skipped: pyright-langserver not installed)")
        return
    d = os.path.join(TMP, "proj")
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, ".git"), "w").close()
    p = os.path.join(d, "m.py")
    with open(p, "w") as fh:
        fh.write("def greet(name: str) -> str:\n    return name\n\nx: int = greet('a')\n")
    n = nn(p, rows=24, cols=100, cwd=d)
    assert n.wait_for("ready", 30)
    assert n.wait_for("E x: int", 30), n.text()
    n.keys("F8")
    assert "not assignable" in n.text() or "error" in n.text()
    n.keys("C-_"); n.send("4,10\r")
    n.keys("F12"); time.sleep(1.5); n.pump(0.3)
    assert "Ln 1," in n.line(0), n.line(0)
    n.close()


shutil.rmtree(TMP, ignore_errors=True) if failed == 0 else None
print(f"\n{passed} passed, {failed} failed")
sys.exit(1 if failed else 0)
