"""Drive neonano inside a pseudo-terminal and inspect the rendered screen."""
import os, pty, select, time, signal, struct, fcntl, termios
import pyte

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "neonano")


class NN:
    def __init__(self, *args, rows=30, cols=100, env=None, cwd=None):
        self.screen = pyte.Screen(cols, rows)
        self.stream = pyte.ByteStream(self.screen)
        pid, fd = pty.fork()
        if pid == 0:
            if cwd:
                os.chdir(cwd)
            e = dict(os.environ)
            e["TERM"] = "xterm-256color"
            e.update(env or {})
            os.execve(BIN, [BIN, *args], e)
        self.pid, self.fd = pid, fd
        fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
        os.kill(pid, signal.SIGWINCH)
        self.raw = b""
        self.pump(0.4)

    def pump(self, t=0.15):
        end = time.time() + t
        while True:
            left = end - time.time()
            if left <= 0:
                break
            r, _, _ = select.select([self.fd], [], [], left)
            if r:
                try:
                    data = os.read(self.fd, 65536)
                except OSError:
                    break
                if not data:
                    break
                self.raw += data
                self.stream.feed(data)

    def send(self, s, t=0.15):
        if isinstance(s, str):
            s = s.encode()
        os.write(self.fd, s)
        self.pump(t)

    def keys(self, *seq, t=0.12):
        for k in seq:
            self.send(KEYS.get(k, k), t)

    def text(self):
        return "\n".join(self.screen.display)

    def line(self, i):
        return self.screen.display[i]

    def wait_for(self, needle, timeout=5.0):
        end = time.time() + timeout
        while time.time() < end:
            if needle in self.text():
                return True
            self.pump(0.1)
        return False

    def alive(self):
        try:
            pid, _ = os.waitpid(self.pid, os.WNOHANG)
            return pid == 0
        except ChildProcessError:
            return False

    def close(self):
        if self.alive():
            os.kill(self.pid, signal.SIGKILL)
            os.waitpid(self.pid, 0)


def ctrl(c):
    return bytes([ord(c.lower()) - 96])


KEYS = {
    "Up": b"\x1b[A", "Down": b"\x1b[B", "Right": b"\x1b[C", "Left": b"\x1b[D",
    "Home": b"\x1b[H", "End": b"\x1b[F", "Del": b"\x1b[3~", "PgUp": b"\x1b[5~", "PgDn": b"\x1b[6~",
    "S-Right": b"\x1b[1;2C", "S-Left": b"\x1b[1;2D", "S-Down": b"\x1b[1;2B", "S-End": b"\x1b[1;2F",
    "Enter": b"\r", "Tab": b"\t", "Bksp": b"\x7f", "Esc": b"\x1b",
    "F12": b"\x1b[24~", "F2": b"\x1b[12~", "F8": b"\x1b[19~",
    "C-Space": b"\x00",
}
for ch in "abcdefghijklmnopqrstuvwxyz":
    KEYS["C-" + ch] = ctrl(ch)
    KEYS["M-" + ch] = b"\x1b" + ch.encode()
KEYS["C-\\"] = b"\x1c"
KEYS["C-_"] = b"\x1f"
for ch in "0123456789,.;/{}#^<>=-":
    KEYS["M-" + ch] = b"\x1b" + ch.encode()
KEYS["M-Tab"] = b"\x1b\t"
KEYS["M-Up"] = b"\x1b[1;3A"
KEYS["M-Down"] = b"\x1b[1;3B"
