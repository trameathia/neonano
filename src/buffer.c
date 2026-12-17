/* Buffers: text storage, file I/O, undo/redo, UTF-8 helpers. */
#include "nn.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- UTF-8 ---------------- */
int u8_len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

int u8_next(const char *s, int len, int i) {
    if (i >= len) return len;
    int n = u8_len((unsigned char)s[i]);
    i += n;
    return i > len ? len : i;
}

int u8_prev(const char *s, int i) {
    if (i <= 0) return 0;
    i--;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    return i;
}

/* display width of char at i; *adv = bytes consumed */
int u8_width(const char *s, int len, int i, int *adv) {
    unsigned char c = (unsigned char)s[i];
    int n = u8_len(c);
    if (i + n > len) n = len - i;
    *adv = n;
    if (c < 0x80) return (c < 32 || c == 127) ? 2 : 1; /* control shown as ^X */
    unsigned int cp;
    if (n == 2) cp = ((c & 0x1F) << 6) | (s[i+1] & 0x3F);
    else if (n == 3) cp = ((c & 0x0F) << 12) | ((s[i+1] & 0x3F) << 6) | (s[i+2] & 0x3F);
    else if (n == 4) cp = ((c & 0x07) << 18) | ((s[i+1] & 0x3F) << 12) | ((s[i+2] & 0x3F) << 6) | (s[i+3] & 0x3F);
    else return 1;
    int w = nn_wcwidth(cp);
    if (w < 0) w = 1;
    return w;
}

int cx_to_rx(Line *l, int cx) {
    int rx = 0, i = 0, adv;
    while (i < cx && i < l->len) {
        if (l->s[i] == '\t') { rx += E.opt.tabsize - (rx % E.opt.tabsize); i++; continue; }
        rx += u8_width(l->s, l->len, i, &adv);
        i += adv;
    }
    return rx;
}

int rx_to_cx(Line *l, int rx) {
    int cur = 0, i = 0, adv;
    while (i < l->len) {
        int w;
        if (l->s[i] == '\t') { w = E.opt.tabsize - (cur % E.opt.tabsize); adv = 1; }
        else w = u8_width(l->s, l->len, i, &adv);
        if (cur + w > rx) return i;
        cur += w;
        i += adv;
    }
    return l->len;
}

/* ---------------- lines ---------------- */
void line_ensure(Line *l, int need) {
    if (need + 1 > l->cap) {
        int nc = l->cap ? l->cap : 16;
        while (nc < need + 1) nc *= 2;
        l->s = realloc(l->s, (size_t)nc);
        l->cap = nc;
    }
}

static void line_set(Line *l, const char *s, int n) {
    line_ensure(l, n);
    memcpy(l->s, s, (size_t)n);
    l->len = n;
    l->s[n] = 0;
}

static void buf_ensure_lines(Buffer *b, int n) {
    if (n > b->cap) {
        int nc = b->cap ? b->cap : 64;
        while (nc < n) nc *= 2;
        b->lines = realloc(b->lines, sizeof(Line) * (size_t)nc);
        b->cap = nc;
    }
}

static void buf_insert_lines(Buffer *b, int at, int count) {
    buf_ensure_lines(b, b->nlines + count);
    memmove(&b->lines[at + count], &b->lines[at], sizeof(Line) * (size_t)(b->nlines - at));
    for (int i = 0; i < count; i++) {
        Line *l = &b->lines[at + i];
        memset(l, 0, sizeof *l);
        line_ensure(l, 0);
        l->s[0] = 0;
    }
    b->nlines += count;
}

static void buf_remove_lines(Buffer *b, int at, int count) {
    for (int i = 0; i < count; i++) free(b->lines[at + i].s);
    memmove(&b->lines[at], &b->lines[at + count], sizeof(Line) * (size_t)(b->nlines - at - count));
    b->nlines -= count;
}

/* ---------------- buffer lifecycle ---------------- */
Buffer *buf_new(void) {
    Buffer *b = calloc(1, sizeof *b);
    b->id = ++E.next_buf_id;
    buf_insert_lines(b, 0, 1);
    b->syn = -1;
    b->savedpos = 0;
    b->notified_version = 0;
    b->next = E.buffers;
    E.buffers = b;
    return b;
}

Buffer *buf_by_id(int id) {
    for (Buffer *b = E.buffers; b; b = b->next) if (b->id == id) return b;
    return NULL;
}

static void undo_clear(Buffer *b) {
    for (int i = 0; i < b->nundo; i++) free(b->undo[i].text);
    b->nundo = b->undopos = 0;
}

void buf_free(Buffer *b) {
    Buffer **pp = &E.buffers;
    while (*pp && *pp != b) pp = &(*pp)->next;
    if (*pp) *pp = b->next;
    for (int i = 0; i < b->nlines; i++) free(b->lines[i].s);
    free(b->lines);
    undo_clear(b);
    free(b->undo);
    buf_set_diags(b, NULL, 0);
    free(b->path);
    free(b);
}

int buf_modified(Buffer *b) { return b->undopos != b->savedpos; }

void buf_detect_ft(Buffer *b) {
    b->syn = -1;
    b->ft[0] = 0;
    const char *base = b->path ? nn_basename(b->path) : "";
    const char *ext = strrchr(base, '.');
    for (int i = 0; i < g_nsyn && b->syn < 0; i++) {
        Syntax *s = &g_syn[i];
        for (int j = 0; j < s->nfiles; j++)
            if (strcmp(base, s->files[j]) == 0) { b->syn = i; break; }
        if (b->syn >= 0) break;
        if (ext)
            for (int j = 0; j < s->nexts; j++)
                if (strcmp(ext + 1, s->exts[j]) == 0) { b->syn = i; break; }
    }
    if (b->syn < 0 && b->nlines > 0 && strncmp(b->lines[0].s, "#!", 2) == 0) {
        for (int i = 0; i < g_nsyn && b->syn < 0; i++)
            for (int j = 0; j < g_syn[i].nshebang; j++)
                if (strstr(b->lines[0].s, g_syn[i].shebang[j])) { b->syn = i; break; }
    }
    if (b->syn >= 0) snprintf(b->ft, sizeof b->ft, "%s", g_syn[b->syn].name);
    b->hl_valid = 0;
}

static void buf_load(Buffer *b, const char *path) {
    int isdir = nn_stat(path, NULL);
    if (isdir < 0) { editor_message(0, "New file"); return; }
    if (isdir == 1) { editor_message(1, "%s is a directory", path); return; }
    char *data = NULL; size_t n = 0;
    const char *err = NULL;
    if (nn_read_file(path, &data, &n, &err) != 0) {
        editor_message(1, "Cannot open %s: %s", path, err ? err : "error");
        return;
    }
    buf_remove_lines(b, 0, b->nlines);
    size_t start = 0;
    int crlf = 0, lf = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || data[i] == '\n') {
            if (i == n && start == n && n > 0) break; /* trailing newline */
            size_t end = i;
            if (end > start && data[end - 1] == '\r' && i < n) { end--; crlf++; }
            else if (i < n) lf++;
            buf_insert_lines(b, b->nlines, 1);
            line_set(&b->lines[b->nlines - 1], data + start, (int)(end - start));
            start = i + 1;
        }
    }
    if (b->nlines == 0) buf_insert_lines(b, 0, 1);
    b->crlf = crlf > 0 && crlf >= lf;
    if (!nn_writable(path)) b->readonly = 1;
    free(data);
}

Buffer *buf_open(const char *path) {
    char real[4096];
    const char *key = path;
    if (nn_realpath(path, real, sizeof real)) key = real;
    for (Buffer *b = E.buffers; b; b = b->next) {
        if (!b->path) continue;
        char r2[4096];
        const char *k2 = nn_realpath(b->path, r2, sizeof r2) ? r2 : b->path;
        if (strcmp(k2, key) == 0) return b;
    }
    Buffer *b = buf_new();
    b->path = strdup(path);
    buf_load(b, path);
    buf_detect_ft(b);
    return b;
}

int buf_save(Buffer *b, const char *path) {
    if (!path) path = b->path;
    if (!path) return -1;
    int lines = b->nlines;
    /* a single empty line counts as an empty file */
    int empty = (b->nlines == 1 && b->lines[0].len == 0);
    size_t cap = 0;
    for (int i = 0; i < lines; i++) cap += (size_t)b->lines[i].len + 2;
    char *out = malloc(cap + 1);
    size_t n = 0;
    for (int i = 0; i < lines && !empty; i++) {
        Line *l = &b->lines[i];
        int len = l->len;
        if (E.opt.trimtrailing) while (len > 0 && (l->s[len-1] == ' ' || l->s[len-1] == '\t')) len--;
        memcpy(out + n, l->s, (size_t)len);
        n += (size_t)len;
        if (i < lines - 1 || E.opt.finalnewline) {
            if (b->crlf) out[n++] = '\r';
            out[n++] = '\n';
        }
    }
    /* write to a temp file and rename over the original, so a failed write
     * never leaves a truncated file behind */
    int mode = 0;
    int existed = nn_stat(path, &mode) == 0;
    char tmp[4200];
    snprintf(tmp, sizeof tmp, "%s.nn~%d", path, nn_getpid());
    const char *err = NULL;
    int r = nn_write_file(tmp, out, n, existed ? mode : 0, &err);
    if (r == 0) {
        if (existed) nn_chmod(tmp, mode);
        if (nn_rename(tmp, path) != 0) { nn_unlink(tmp); r = -1; }
    } else nn_unlink(tmp);
    if (r != 0) r = nn_write_file(path, out, n, mode, &err); /* e.g. no write access to the directory */
    free(out);
    if (r != 0) { editor_message(1, "Error writing %s: %s", path, err ? err : "error"); return -1; }
    if (!b->path || strcmp(b->path, path) != 0) {
        free(b->path);
        b->path = strdup(path);
        buf_detect_ft(b);
    }
    b->readonly = 0;
    b->savedpos = b->undopos;
    editor_message(0, "Wrote %d line%s", empty ? 0 : lines, lines == 1 ? "" : "s");
    return 0;
}

/* ---------------- undo ---------------- */
static void undo_push(Buffer *b, char op, int y, int x, const char *t, int n) {
    Window *w = cur_win();
    /* drop redo tail */
    for (int i = b->undopos; i < b->nundo; i++) free(b->undo[i].text);
    if (b->savedpos > b->undopos) b->savedpos = -1;
    b->nundo = b->undopos;
    /* merge contiguous typing in the same group */
    if (b->nundo > 0) {
        UndoRec *p = &b->undo[b->nundo - 1];
        if (p->group == E.group && p->op == op && op == 'i' && p->y == y && p->x + p->len == x
            && !memchr(t, '\n', (size_t)n) && !memchr(p->text, '\n', (size_t)p->len)) {
            p->text = realloc(p->text, (size_t)(p->len + n + 1));
            memcpy(p->text + p->len, t, (size_t)n);
            p->len += n;
            p->text[p->len] = 0;
            return;
        }
        if (p->group == E.group && op == 'd' && p->op == 'd' && p->y == y && !memchr(t, '\n', (size_t)n)
            && !memchr(p->text, '\n', (size_t)p->len)) {
            if (x + n == p->x) { /* backspacing */
                char *nt = malloc((size_t)(p->len + n + 1));
                memcpy(nt, t, (size_t)n); memcpy(nt + n, p->text, (size_t)p->len);
                free(p->text); p->text = nt; p->len += n; p->text[p->len] = 0; p->x = x;
                return;
            }
            if (x == p->x) { /* forward delete */
                p->text = realloc(p->text, (size_t)(p->len + n + 1));
                memcpy(p->text + p->len, t, (size_t)n);
                p->len += n; p->text[p->len] = 0;
                return;
            }
        }
    }
    if (b->nundo + 1 > b->undocap) {
        b->undocap = b->undocap ? b->undocap * 2 : 64;
        b->undo = realloc(b->undo, sizeof(UndoRec) * (size_t)b->undocap);
    }
    UndoRec *r = &b->undo[b->nundo++];
    r->op = op; r->y = y; r->x = x;
    r->text = malloc((size_t)n + 1);
    memcpy(r->text, t, (size_t)n);
    r->text[n] = 0;
    r->len = n;
    r->group = E.group;
    r->cy = (w && w->buf == b) ? w->cy : y;
    r->cx = (w && w->buf == b) ? w->cx : x;
    b->undopos = b->nundo;
}

static void touched(Buffer *b, int y) {
    if (b->hl_valid > y) b->hl_valid = y;
    b->version++;
}

void buf_insert(Buffer *b, int y, int x, const char *t, int n, int rec, int *ey, int *ex) {
    if (y >= b->nlines) y = b->nlines - 1;
    Line *l = &b->lines[y];
    if (x > l->len) x = l->len;
    if (rec) undo_push(b, 'i', y, x, t, n);
    touched(b, y);
    const char *nl = memchr(t, '\n', (size_t)n);
    if (!nl) {
        line_ensure(l, l->len + n);
        memmove(l->s + x + n, l->s + x, (size_t)(l->len - x + 1));
        memcpy(l->s + x, t, (size_t)n);
        l->len += n;
        if (ey) *ey = y;
        if (ex) *ex = x + n;
        return;
    }
    /* count newlines */
    int k = 0;
    for (int i = 0; i < n; i++) if (t[i] == '\n') k++;
    int suflen = l->len - x;
    char *suffix = malloc((size_t)suflen + 1);
    memcpy(suffix, l->s + x, (size_t)suflen);
    l->len = x;
    int seg = (int)(nl - t);
    line_ensure(l, x + seg);
    memcpy(l->s + x, t, (size_t)seg);
    l->len = x + seg;
    l->s[l->len] = 0;
    buf_insert_lines(b, y + 1, k);
    int pos = seg + 1, ly = y + 1;
    while (ly <= y + k) {
        const char *p = memchr(t + pos, '\n', (size_t)(n - pos));
        int e = p ? (int)(p - t) : n;
        line_set(&b->lines[ly], t + pos, e - pos);
        pos = e + 1;
        ly++;
    }
    Line *last = &b->lines[y + k];
    int lastlen = last->len;
    line_ensure(last, last->len + suflen);
    memcpy(last->s + last->len, suffix, (size_t)suflen);
    last->len += suflen;
    last->s[last->len] = 0;
    free(suffix);
    if (ey) *ey = y + k;
    if (ex) *ex = lastlen;
}

char *buf_get_range(Buffer *b, int y1, int x1, int y2, int x2, int *outlen) {
    size_t cap = 64, n = 0;
    char *out = malloc(cap);
    for (int y = y1; y <= y2; y++) {
        Line *l = &b->lines[y];
        int s = (y == y1) ? x1 : 0;
        int e = (y == y2) ? x2 : l->len;
        if (s > l->len) s = l->len;
        if (e > l->len) e = l->len;
        int need = (e - s) + 1;
        while (n + (size_t)need + 1 > cap) { cap *= 2; out = realloc(out, cap); }
        if (e > s) { memcpy(out + n, l->s + s, (size_t)(e - s)); n += (size_t)(e - s); }
        if (y < y2) out[n++] = '\n';
    }
    out[n] = 0;
    if (outlen) *outlen = (int)n;
    return out;
}

char *buf_delete(Buffer *b, int y1, int x1, int y2, int x2, int rec, int *outlen) {
    if (y2 < y1 || (y2 == y1 && x2 <= x1)) { if (outlen) *outlen = 0; return strdup(""); }
    if (y2 >= b->nlines) { y2 = b->nlines - 1; x2 = b->lines[y2].len; }
    int n;
    char *text = buf_get_range(b, y1, x1, y2, x2, &n);
    if (rec) undo_push(b, 'd', y1, x1, text, n);
    touched(b, y1);
    Line *a = &b->lines[y1], *z = &b->lines[y2];
    if (x2 > z->len) x2 = z->len;
    int tail = z->len - x2;
    if (y1 == y2) {
        memmove(a->s + x1, a->s + x2, (size_t)tail + 1);
        a->len = x1 + tail;
    } else {
        line_ensure(a, x1 + tail);
        memcpy(a->s + x1, z->s + x2, (size_t)tail);
        a->len = x1 + tail;
        a->s[a->len] = 0;
        buf_remove_lines(b, y1 + 1, y2 - y1);
    }
    if (outlen) *outlen = n;
    return text;
}

static void apply(Buffer *b, UndoRec *r, int inverse, int *cy, int *cx) {
    int insert = (r->op == 'i') != inverse;
    if (insert) {
        int ey, ex;
        buf_insert(b, r->y, r->x, r->text, r->len, 0, &ey, &ex);
        *cy = ey; *cx = ex;
    } else {
        /* compute end position of text starting at y,x */
        int ey = r->y, ex = r->x;
        for (int i = 0; i < r->len; i++) {
            if (r->text[i] == '\n') { ey++; ex = 0; } else ex++;
        }
        free(buf_delete(b, r->y, r->x, ey, ex, 0, NULL));
        *cy = r->y; *cx = r->x;
    }
}

int buf_undo(Buffer *b, int *cy, int *cx) {
    if (b->undopos == 0) return 0;
    int g = b->undo[b->undopos - 1].group;
    while (b->undopos > 0 && b->undo[b->undopos - 1].group == g) {
        UndoRec *r = &b->undo[--b->undopos];
        apply(b, r, 1, cy, cx);
        if (r->op == 'd') { /* after re-inserting deleted text, cursor where it was */
            *cy = r->cy; *cx = r->cx;
        } else { *cy = r->y; *cx = r->x; }
    }
    return 1;
}

int buf_redo(Buffer *b, int *cy, int *cx) {
    if (b->undopos >= b->nundo) return 0;
    int g = b->undo[b->undopos].group;
    while (b->undopos < b->nundo && b->undo[b->undopos].group == g) {
        UndoRec *r = &b->undo[b->undopos++];
        apply(b, r, 0, cy, cx);
    }
    return 1;
}

void buf_set_diags(Buffer *b, Diag *d, int n) {
    for (int i = 0; i < b->ndiags; i++) free(b->diags[i].msg);
    free(b->diags);
    b->diags = d;
    b->ndiags = n;
}
