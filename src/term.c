/* Terminal handling on top of libuv: raw mode, input decoding (keys, SGR mouse,
 * bracketed paste), output, and resize. Works on Unix and Windows 10+. */
#include "nn.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

uv_loop_t *g_loop = NULL;
static uv_tty_t tty_in, tty_out;
static uv_signal_t sig_winch;
static uv_timer_t wait_timer;
static int handles_ready = 0, raw_on = 0, input_eof = 0;
volatile int g_resized = 0;
MouseEvent g_mouse;

static unsigned char *inbuf = NULL;
static size_t inlen = 0, incap = 0;

/* ---------------- output ---------------- */
void term_write(const char *s, size_t n) {
    if (!handles_ready) { fwrite(s, 1, n, stdout); fflush(stdout); return; }
    uv_buf_t b = uv_buf_init((char *)s, (unsigned int)n);
    int spins = 0;
    while (b.len > 0) {
        int r = uv_try_write((uv_stream_t *)&tty_out, &b, 1);
        if (r == UV_EAGAIN) { if (++spins > 100000) return; continue; }
        if (r < 0) return;
        b.base += r;
        b.len -= (size_t)r;
    }
}

void term_puts(const char *s) { term_write(s, strlen(s)); }

void term_set_mouse(int on) {
    if (on) term_puts("\x1b[?1000h\x1b[?1002h\x1b[?1006h");
    else    term_puts("\x1b[?1006l\x1b[?1002l\x1b[?1000l");
}

/* ---------------- input plumbing ---------------- */
static void alloc_cb(uv_handle_t *h, size_t sz, uv_buf_t *b) {
    static char buf[65536];
    (void)h; (void)sz;
    b->base = buf;
    b->len = sizeof buf;
}

static void read_cb(uv_stream_t *s, ssize_t n, const uv_buf_t *b) {
    if (n > 0) {
        if (inlen + (size_t)n > incap) {
            incap = (inlen + (size_t)n) * 2;
            inbuf = realloc(inbuf, incap);
        }
        memcpy(inbuf + inlen, b->base, (size_t)n);
        inlen += (size_t)n;
    } else if (n < 0) {
        input_eof = 1;
        uv_read_stop(s);
    }
}

static void winch_cb(uv_signal_t *h, int sig) { (void)h; (void)sig; g_resized = 1; }
static void wait_timer_cb(uv_timer_t *t) { (void)t; }

static void set_raw(int on) {
    if (on) {
#ifdef _WIN32
        uv_tty_set_mode(&tty_in, UV_TTY_MODE_RAW_VT);
#else
        uv_tty_set_mode(&tty_in, UV_TTY_MODE_RAW);
#endif
    } else {
        uv_tty_set_mode(&tty_in, UV_TTY_MODE_NORMAL);
        uv_tty_reset_mode();
    }
    raw_on = on;
}

void term_init(void) {
    if (!handles_ready) {
        g_loop = uv_default_loop();
        if (uv_guess_handle(0) != UV_TTY || uv_guess_handle(1) != UV_TTY) {
            fprintf(stderr, "neonano: stdin and stdout must be a terminal\n");
            exit(1);
        }
        uv_tty_init(g_loop, &tty_in, 0, 1);
        uv_tty_init(g_loop, &tty_out, 1, 0);
#ifndef _WIN32
        uv_stream_set_blocking((uv_stream_t *)&tty_out, 1);
#endif
        uv_signal_init(g_loop, &sig_winch);
        uv_signal_start(&sig_winch, winch_cb, SIGWINCH);
        uv_timer_init(g_loop, &wait_timer);
        handles_ready = 1;
    }
    set_raw(1);
    uv_read_start((uv_stream_t *)&tty_in, alloc_cb, read_cb);
    /* alt screen, bracketed paste, clear */
    term_puts("\x1b[?1049h\x1b[?2004h\x1b[H\x1b[2J");
}

void term_restore(void) {
    if (!raw_on) return;
    term_set_mouse(0);
    term_puts("\x1b[0m\x1b[?2004l\x1b[?25h\x1b[?1049l");
    uv_read_stop((uv_stream_t *)&tty_in);
    set_raw(0);
}

void term_get_size(int *r, int *c) {
    int w = 0, h = 0;
    if (!handles_ready || uv_tty_get_winsize(&tty_out, &w, &h) != 0 || w <= 0 || h <= 0) {
        *r = 24; *c = 80;
        return;
    }
    *r = h; *c = w;
}

/* Run the event loop once. ms < 0 waits for any event; otherwise at most ms. */
void term_wait(int ms) {
    if (ms >= 0) uv_timer_start(&wait_timer, wait_timer_cb, (uint64_t)ms, 0);
    uv_run(g_loop, ms == 0 ? UV_RUN_NOWAIT : UV_RUN_ONCE);
    if (ms >= 0) uv_timer_stop(&wait_timer);
}

int term_eof(void) { return input_eof && inlen == 0; }
size_t term_buffered(void) { return inlen; }

/* ---------------- key decoding ---------------- */
static int mods_from_param(int m) {
    int r = 0;
    if (m < 2) return 0;
    m -= 1;
    if (m & 1) r |= KM_SHIFT;
    if (m & 2) r |= KM_ALT;
    if (m & 4) r |= KM_CTRL;
    return r;
}

static int csi_key(int intro, const char *buf, int c) {
    if (intro == 'O') {
        switch (c) {
        case 'A': return K_UP; case 'B': return K_DOWN;
        case 'C': return K_RIGHT; case 'D': return K_LEFT;
        case 'H': return K_HOME; case 'F': return K_END;
        case 'P': return K_F1; case 'Q': return K_F1 + 1;
        case 'R': return K_F1 + 2; case 'S': return K_F1 + 3;
        }
        return K_NONE;
    }
    if (buf[0] == '<') { /* SGR mouse */
        int b = 0, x = 0, y = 0;
        sscanf(buf + 1, "%d;%d;%d", &b, &x, &y);
        g_mouse.x = x - 1; g_mouse.y = y - 1;
        g_mouse.drag = (b & 32) != 0;
        g_mouse.button = b & ~(32 | 4 | 8 | 16);
        g_mouse.press = (c == 'M');
        return K_MOUSE;
    }
    int p1 = 0, p2 = 0;
    sscanf(buf, "%d;%d", &p1, &p2);
    int mods = mods_from_param(p2);
    switch (c) {
    case 'A': return K_UP | mods;
    case 'B': return K_DOWN | mods;
    case 'C': return K_RIGHT | mods;
    case 'D': return K_LEFT | mods;
    case 'H': return K_HOME | mods;
    case 'F': return K_END | mods;
    case 'Z': return K_STAB;
    case 'P': return K_F1 | mods;
    case 'Q': return (K_F1 + 1) | mods;
    case 'R': return (K_F1 + 2) | mods;
    case 'S': return (K_F1 + 3) | mods;
    case '~':
        switch (p1) {
        case 1: case 7: return K_HOME | mods;
        case 4: case 8: return K_END | mods;
        case 2: return K_INS | mods;
        case 3: return K_DEL | mods;
        case 5: return K_PGUP | mods;
        case 6: return K_PGDN | mods;
        case 11: return K_F1 | mods; case 12: return (K_F1 + 1) | mods;
        case 13: return (K_F1 + 2) | mods; case 14: return (K_F1 + 3) | mods;
        case 15: return (K_F1 + 4) | mods; case 17: return (K_F1 + 5) | mods;
        case 18: return (K_F1 + 6) | mods; case 19: return (K_F1 + 7) | mods;
        case 20: return (K_F1 + 8) | mods; case 21: return (K_F1 + 9) | mods;
        case 23: return (K_F1 + 10) | mods; case 24: return (K_F1 + 11) | mods;
        case 200: return K_PASTE_START;
        case 201: return K_PASTE_END;
        }
    }
    return K_NONE;
}

/* Decode one key from b[0..n). Returns bytes consumed, or 0 if the input is an
 * incomplete escape sequence. With force=1, incomplete input is resolved
 * (a lone ESC becomes K_ESC). */
static size_t decode(const unsigned char *b, size_t n, int *key, int force) {
    if (n == 0) return 0;
    if (b[0] != 27) { *key = b[0]; return 1; }
    if (n == 1) { if (force) { *key = K_ESC; return 1; } return 0; }
    unsigned char d = b[1];
    if (d == '[' || d == 'O') {
        if (d == 'O') {
            if (n < 3) { if (force) { *key = K_NONE; return n; } return 0; }
            *key = csi_key('O', "", b[2]);
            return 3;
        }
        size_t i = 2;
        while (i < n && !(b[i] >= 0x40 && b[i] <= 0x7e)) i++;
        if (i >= n) {
            if (force) { *key = K_NONE; return n; }
            return 0;
        }
        char params[64];
        size_t pl = i - 2;
        if (pl > sizeof params - 1) pl = sizeof params - 1;
        memcpy(params, b + 2, pl);
        params[pl] = 0;
        *key = csi_key('[', params, b[i]);
        return i + 1;
    }
    if (d == 27) { *key = K_ESC; return 1; }
    if (d == 127 || d == 8) { *key = K_BKSP | KM_ALT; return 2; }
    *key = d | KM_ALT;
    return 2;
}

static int take(int force, int *key) {
    size_t used = decode(inbuf, inlen, key, force);
    if (!used) return 0;
    memmove(inbuf, inbuf + used, inlen - used);
    inlen -= used;
    return 1;
}

int term_try_key(int *key) { return take(0, key); }
int term_force_key(int *key) { return take(1, key); }
int term_has_partial(void) { int k; return inlen > 0 && decode(inbuf, inlen, &k, 0) == 0; }

int term_input_pending(void) {
    if (inlen) return 1;
    term_wait(0);
    return inlen > 0;
}

/* Blocking read with timeout, used while reading pasted text. */
int term_read_key(int timeout_ms) {
    long long deadline = now_ms() + timeout_ms;
    for (;;) {
        int k;
        if (term_try_key(&k)) return k;
        long long left = deadline - now_ms();
        if (left <= 0 || input_eof) {
            if (inlen && term_force_key(&k)) return k;
            return K_NONE;
        }
        size_t before = inlen;
        term_wait(inlen ? (left < 30 ? (int)left : 30) : (int)left);
        if (inlen && inlen == before && term_force_key(&k)) return k;
    }
}

#ifndef _WIN32
#include <signal.h>
#include <unistd.h>
void term_suspend(void) {
    term_restore();
    kill(getpid(), SIGTSTP);
    term_init();
}
#else
void term_suspend(void) {}
#endif
