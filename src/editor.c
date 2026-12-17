/* Editor core: layout, rendering, prompts, actions, input loop, main(). */
#include "nn.h"
#include <ctype.h>
#include <locale.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

extern uv_loop_t *g_loop;

Editor E;

const char *hl_names[HL_COUNT] = {
    "normal", "comment", "keyword", "type", "string", "number",
    "preproc", "function", "constant", "operator",
    "selection", "search", "linenr", "linenr_current", "status", "status_inactive",
    "title", "helpkey", "helptext", "message", "errormsg",
    "diag_error", "diag_warn", "diag_info", "diag_hint",
    "tab", "tab_selected", "popup", "popup_selected", "popup_border",
    "whitespace", "separator", "cursorline",
};
char hl_sgr[HL_COUNT][64];

static void hl_defaults(void) {
    for (int i = 0; i < HL_COUNT; i++) strcpy(hl_sgr[i], "\x1b[0m");
    strcpy(hl_sgr[HL_COMMENT], "\x1b[0;36m");
    strcpy(hl_sgr[HL_KEYWORD], "\x1b[0;1;33m");
    strcpy(hl_sgr[HL_TYPE], "\x1b[0;32m");
    strcpy(hl_sgr[HL_STRING], "\x1b[0;35m");
    strcpy(hl_sgr[HL_NUMBER], "\x1b[0;31m");
    strcpy(hl_sgr[HL_PREPROC], "\x1b[0;34m");
    strcpy(hl_sgr[HL_SELECT], "\x1b[0;7m");
    strcpy(hl_sgr[HL_MATCH], "\x1b[0;30;43m");
    strcpy(hl_sgr[HL_LINENR], "\x1b[0;90m");
    strcpy(hl_sgr[HL_STATUS], "\x1b[0;7m");
    strcpy(hl_sgr[HL_STATUS_NC], "\x1b[0;90;7m");
    strcpy(hl_sgr[HL_TITLE], "\x1b[0;7m");
    strcpy(hl_sgr[HL_HELPKEY], "\x1b[0;7m");
    strcpy(hl_sgr[HL_MESSAGE], "\x1b[0;7m");
    strcpy(hl_sgr[HL_ERRORMSG], "\x1b[0;1;37;41m");
    strcpy(hl_sgr[HL_DIAG_ERROR], "\x1b[0;31m");
    strcpy(hl_sgr[HL_DIAG_WARN], "\x1b[0;33m");
    strcpy(hl_sgr[HL_DIAG_INFO], "\x1b[0;34m");
    strcpy(hl_sgr[HL_DIAG_HINT], "\x1b[0;90m");
    strcpy(hl_sgr[HL_TAB], "\x1b[0;7m");
    strcpy(hl_sgr[HL_TABSEL], "\x1b[0;1m");
    strcpy(hl_sgr[HL_POPUP], "\x1b[0;7m");
    strcpy(hl_sgr[HL_POPUPSEL], "\x1b[0;1;30;46m");
    strcpy(hl_sgr[HL_POPUPBORDER], "\x1b[0;7m");
    strcpy(hl_sgr[HL_WHITESPACE], "\x1b[0;90m");
    strcpy(hl_sgr[HL_SEPARATOR], "\x1b[0;90m");
}

/* ======================= messages ======================= */
void editor_message(int err, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(E.msg, sizeof E.msg, fmt, ap);
    va_end(ap);
    E.msg_is_err = err;
    E.msg_age = 0;
    if (E.cli) { fprintf(err ? stderr : stdout, "%s\n", E.msg); fflush(stdout); E.msg[0] = 0; }
}

/* ======================= append buffer ======================= */
typedef struct { char *b; size_t n, cap; } ABuf;
static void ab_add(ABuf *a, const char *s, size_t n) {
    if (a->n + n + 1 > a->cap) {
        size_t nc = a->cap ? a->cap : 16384;
        while (nc < a->n + n + 1) nc *= 2;
        a->b = realloc(a->b, nc);
        a->cap = nc;
    }
    memcpy(a->b + a->n, s, n);
    a->n += n;
}
static void ab_str(ABuf *a, const char *s) { ab_add(a, s, strlen(s)); }
static void ab_goto(ABuf *a, int row, int col) {
    char t[32];
    int n = snprintf(t, sizeof t, "\x1b[%d;%dH", row + 1, col + 1);
    ab_add(a, t, (size_t)n);
}
static void ab_spaces(ABuf *a, int n) { while (n-- > 0) ab_add(a, " ", 1); }

/* Write a UTF-8 string, at most maxw display columns; returns columns used. */
static int ab_text(ABuf *a, const char *s, int maxw) {
    int len = (int)strlen(s), i = 0, used = 0, adv;
    while (i < len) {
        unsigned char c = (unsigned char)s[i];
        if (c < 32 || c == 127) { if (used + 1 > maxw) break; ab_add(a, " ", 1); used++; i++; continue; }
        int w = u8_width(s, len, i, &adv);
        if (used + w > maxw) break;
        ab_add(a, s + i, (size_t)adv);
        used += w; i += adv;
    }
    return used;
}
static int text_width(const char *s) {
    int len = (int)strlen(s), i = 0, used = 0, adv;
    while (i < len) { used += u8_width(s, len, i, &adv); i += adv; }
    return used;
}

/* ======================= layout ======================= */
static Node *node_leaf(Window *w) {
    Node *n = calloc(1, sizeof *n);
    n->w = w;
    return n;
}

static Window *win_new(Buffer *b) {
    Window *w = calloc(1, sizeof *w);
    w->buf = b;
    b->refs++;
    return w;
}

static Node *find_leaf(Node *n, Window *w) {
    if (!n) return NULL;
    if (n->kind == 0) return n->w == w ? n : NULL;
    Node *r = find_leaf(n->a, w);
    return r ? r : find_leaf(n->b, w);
}

static int count_leaves(Node *n) {
    if (!n) return 0;
    if (n->kind == 0) return 1;
    return count_leaves(n->a) + count_leaves(n->b);
}

static void collect_leaves(Node *n, Window **out, int *k, int max) {
    if (!n) return;
    if (n->kind == 0) { if (*k < max) out[(*k)++] = n->w; return; }
    collect_leaves(n->a, out, k, max);
    collect_leaves(n->b, out, k, max);
}

static int gutter_width(Window *w) {
    Buffer *b = w->buf;
    if (!E.opt.number) return b->ndiags ? 2 : 0;
    int d = 1, n = b->nlines;
    while (n >= 10) { n /= 10; d++; }
    if (d < 3) d = 3;
    return d + 2;
}

static void layout(Node *n, int top, int left, int h, int w, int multi) {
    if (n->kind == 0) {
        Window *win = n->w;
        win->top = top; win->left = left; win->height = h; win->width = w;
        win->text_rows = multi ? h - 1 : h;
        if (win->text_rows < 1) win->text_rows = 1;
        win->gutter = gutter_width(win);
        if (win->gutter > w - 2) win->gutter = 0;
        return;
    }
    if (n->kind == 1) {
        int ha = h / 2;
        layout(n->a, top, left, ha, w, multi);
        layout(n->b, top + ha, left, h - ha, w, multi);
    } else {
        int wa = (w - 1) / 2;
        layout(n->a, top, left, h, wa, multi);
        layout(n->b, top, left + wa + 1, h, w - wa - 1, multi);
    }
}

static int area_top(void) { return 1; }
static int area_height(void) {
    int h = E.rows - 2 - (E.opt.helpbar ? 2 : 0);
    return h < 1 ? 1 : h;
}

static void do_layout(void) {
    Tab *t = cur_tab();
    layout(t->root, area_top(), 0, area_height(), E.cols, count_leaves(t->root) > 1);
}

/* ======================= cursor / scrolling ======================= */
void win_clamp(Window *w) {
    Buffer *b = w->buf;
    if (w->cy >= b->nlines) w->cy = b->nlines - 1;
    if (w->cy < 0) w->cy = 0;
    Line *l = &b->lines[w->cy];
    if (w->cx > l->len) w->cx = l->len;
    if (w->cx < 0) w->cx = 0;
    /* keep on a character boundary */
    while (w->cx > 0 && w->cx < l->len && ((unsigned char)l->s[w->cx] & 0xC0) == 0x80) w->cx--;
    if (w->mark) {
        if (w->my >= b->nlines) w->my = b->nlines - 1;
        if (w->mx > b->lines[w->my].len) w->mx = b->lines[w->my].len;
    }
}

static void win_scroll(Window *w) {
    win_clamp(w);
    int so = E.opt.scrolloff;
    if (so > (w->text_rows - 1) / 2) so = (w->text_rows - 1) / 2;
    if (w->cy < w->rowoff + so) w->rowoff = w->cy - so;
    if (w->cy >= w->rowoff + w->text_rows - so) w->rowoff = w->cy - w->text_rows + so + 1;
    if (w->rowoff > w->buf->nlines - 1) w->rowoff = w->buf->nlines - 1;
    if (w->rowoff < 0) w->rowoff = 0;
    int rx = cx_to_rx(&w->buf->lines[w->cy], w->cx);
    int tw = w->width - w->gutter;
    if (tw < 1) tw = 1;
    if (rx < w->coloff) w->coloff = rx;
    if (rx >= w->coloff + tw) w->coloff = rx - tw + 1;
}

static void set_want(Window *w) { w->want_rx = cx_to_rx(&w->buf->lines[w->cy], w->cx); }

void editor_set_cursor(Window *w, int y, int x) {
    w->cy = y; w->cx = x;
    win_clamp(w);
    set_want(w);
}

static int sel_range(Window *w, int *y1, int *x1, int *y2, int *x2) {
    if (!w->mark) return 0;
    int ay = w->my, ax = w->mx, by = w->cy, bx = w->cx;
    if (ay > by || (ay == by && ax > bx)) { int t = ay; ay = by; by = t; t = ax; ax = bx; bx = t; }
    *y1 = ay; *x1 = ax; *y2 = by; *x2 = bx;
    return !(ay == by && ax == bx);
}

/* ======================= rendering ======================= */
static int tab_x0[MAX_TABS], tab_x1[MAX_TABS];
static char *last_frame = NULL; static size_t last_frame_n = 0;

static const char *basename_of(Buffer *b) {
    if (!b->path) return "New Buffer";
    return nn_basename(b->path);
}

static int ci_match(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    return 1;
}

static void draw_window(ABuf *a, Window *w, int active) {
    Buffer *b = w->buf;
    static unsigned char *hl = NULL; static int hlcap = 0;
    static int *attr = NULL; static int attrcap = 0;
    int tw = w->width - w->gutter;
    int sy1 = 0, sx1 = 0, sy2 = 0, sx2 = 0;
    int has_sel = sel_range(w, &sy1, &sx1, &sy2, &sx2);
    int slen = (int)strlen(E.search);
    char nfmt[16];
    snprintf(nfmt, sizeof nfmt, "%%%dd ", w->gutter - 2);
    for (int r = 0; r < w->text_rows; r++) {
        int y = w->rowoff + r;
        ab_goto(a, w->top + r, w->left);
        if (y >= b->nlines) {
            ab_str(a, hl_sgr[HL_NORMAL]);
            ab_spaces(a, w->width);
            continue;
        }
        Line *l = &b->lines[y];
        int curline = active && E.opt.cursorline && y == w->cy;
        int base = curline ? HL_CURLINE : HL_NORMAL;
        /* gutter */
        if (w->gutter > 0) {
            int sev = 0;
            for (int i = 0; i < b->ndiags; i++)
                if (b->diags[i].line == y && (sev == 0 || b->diags[i].severity < sev)) sev = b->diags[i].severity;
            if (sev) {
                ab_str(a, hl_sgr[HL_DIAG_ERROR + sev - 1]);
                ab_add(a, sev == 1 ? "E" : sev == 2 ? "W" : sev == 3 ? "I" : "H", 1);
            } else { ab_str(a, hl_sgr[HL_LINENR]); ab_add(a, " ", 1); }
            if (E.opt.number) {
                char num[32];
                ab_str(a, hl_sgr[y == w->cy ? HL_LINENR_CUR : HL_LINENR]);
                int n = snprintf(num, sizeof num, nfmt, y + 1);
                ab_add(a, num, (size_t)n);
            } else ab_add(a, " ", 1);
        }
        if (l->len + 1 > hlcap) { hlcap = l->len + 256; hl = realloc(hl, (size_t)hlcap); }
        if (l->len + 1 > attrcap) { attrcap = l->len + 256; attr = realloc(attr, sizeof(int) * (size_t)attrcap); }
        syntax_line(b, y, hl);
        for (int i = 0; i < l->len; i++) attr[i] = (hl[i] == HL_NORMAL) ? base : hl[i];
        /* search matches */
        if (E.hlsearch && slen > 0) {
            for (int i = 0; i + slen <= l->len; i++) {
                int m = E.opt.ignorecase ? ci_match(l->s + i, E.search, slen) : memcmp(l->s + i, E.search, (size_t)slen) == 0;
                if (m) { for (int k = 0; k < slen; k++) attr[i + k] = HL_MATCH; i += slen - 1; }
            }
        }
        /* diagnostics underline */
        for (int d = 0; d < b->ndiags; d++) {
            Diag *dg = &b->diags[d];
            if (y < dg->line || y > dg->end_line) continue;
            int s = (y == dg->line) ? dg->col : 0;
            int e = (y == dg->end_line) ? dg->end_col : l->len;
            if (e <= s) e = s + 1;
            if (s > l->len) s = l->len;
            if (e > l->len) e = l->len;
            for (int i = s; i < e; i++) attr[i] |= (dg->severity << 8);
        }
        /* selection */
        if (has_sel && y >= sy1 && y <= sy2) {
            int s = (y == sy1) ? sx1 : 0, e = (y == sy2) ? sx2 : l->len;
            for (int i = s; i < e && i < l->len; i++) attr[i] = HL_SELECT;
        }
        int rx = 0, i = 0, cur_attr = -1, out = 0, adv;
        int trail = l->len;
        if (E.opt.whitespace) while (trail > 0 && (l->s[trail-1] == ' ' || l->s[trail-1] == '\t')) trail--;
        while (i < l->len && out < tw) {
            unsigned char c = (unsigned char)l->s[i];
            int wdt; char glyph[16]; int gl;
            int at = attr[i];
            if (c == '\t') {
                wdt = E.opt.tabsize - (rx % E.opt.tabsize); adv = 1;
                if (E.opt.whitespace) { memcpy(glyph, "\xe2\x86\x92", 3); gl = 3; if ((at & 0xff) == base) at = HL_WHITESPACE; }
                else { glyph[0] = ' '; gl = 1; }
            } else if (c < 32 || c == 127) {
                wdt = 2; adv = 1; glyph[0] = '^'; glyph[1] = (char)(c == 127 ? '?' : c + 64); gl = 2;
            } else {
                wdt = u8_width(l->s, l->len, i, &adv);
                if (c == ' ' && E.opt.whitespace && i >= trail) {
                    memcpy(glyph, "\xc2\xb7", 2); gl = 2; if ((at & 0xff) == base) at = HL_WHITESPACE;
                } else { memcpy(glyph, l->s + i, (size_t)adv); gl = adv; }
            }
            if (rx + wdt <= w->coloff) { rx += wdt; i += adv; continue; }
            if (at != cur_attr) {
                ab_str(a, hl_sgr[at & 0xff]);
                if (at >> 8) ab_str(a, "\x1b[4m");
                cur_attr = at;
            }
            if (rx < w->coloff || out + wdt > tw) {
                /* partially visible wide char / tab */
                int vis = wdt - (rx < w->coloff ? w->coloff - rx : 0);
                if (out + vis > tw) vis = tw - out;
                ab_spaces(a, vis); out += vis;
            } else if (c == '\t') {
                ab_add(a, glyph, (size_t)gl); ab_spaces(a, wdt - 1); out += wdt;
            } else {
                ab_add(a, glyph, (size_t)gl); out += wdt;
            }
            rx += wdt; i += adv;
        }
        ab_str(a, hl_sgr[base]);
        ab_spaces(a, tw - out);
    }
    /* status line for split windows */
    if (w->height > w->text_rows) {
        char left[512], right[128];
        snprintf(left, sizeof left, " %s%s%s", b->path ? b->path : "New Buffer",
                 buf_modified(b) ? " [+]" : "", b->readonly ? " [RO]" : "");
        snprintf(right, sizeof right, "%s  %d:%d ", b->ft, w->cy + 1, cx_to_rx(&b->lines[w->cy], w->cx) + 1);
        ab_goto(a, w->top + w->text_rows, w->left);
        ab_str(a, hl_sgr[active ? HL_STATUS : HL_STATUS_NC]);
        int rw = text_width(right);
        int lw = ab_text(a, left, w->width - rw > 0 ? w->width - rw : 0);
        ab_spaces(a, w->width - rw - lw);
        if (rw <= w->width) ab_text(a, right, rw);
    }
}

static void draw_separators(ABuf *a, Node *n, int top, int left, int h, int w) {
    if (!n || n->kind == 0) return;
    if (n->kind == 1) {
        int ha = h / 2;
        draw_separators(a, n->a, top, left, ha, w);
        draw_separators(a, n->b, top + ha, left, h - ha, w);
    } else {
        int wa = (w - 1) / 2;
        ab_str(a, hl_sgr[HL_SEPARATOR]);
        for (int r = 0; r < h; r++) { ab_goto(a, top + r, left + wa); ab_str(a, "\xe2\x94\x82"); }
        draw_separators(a, n->a, top, left, h, wa);
        draw_separators(a, n->b, top, left + wa + 1, h, w - wa - 1);
    }
}

static void draw_title(ABuf *a) {
    Window *w = cur_win();
    Buffer *b = w->buf;
    ab_goto(a, 0, 0);
    ab_str(a, hl_sgr[HL_TITLE]);
    char head[64];
    snprintf(head, sizeof head, " neonano %s ", NN_VERSION);
    int used = ab_text(a, head, E.cols);
    char right[128];
    snprintf(right, sizeof right, " %s%sLn %d, Col %d ", b->ft, b->ft[0] ? "  " : "",
             w->cy + 1, cx_to_rx(&b->lines[w->cy], w->cx) + 1);
    int rw = text_width(right);
    int avail = E.cols - rw;
    if (E.ntabs > 1) {
        for (int t = 0; t < E.ntabs && used < avail; t++) {
            Buffer *tb = E.tabs[t].cur->buf;
            char name[300];
            snprintf(name, sizeof name, " %d:%s%s ", t + 1, basename_of(tb), buf_modified(tb) ? "*" : "");
            ab_str(a, hl_sgr[t == E.curtab ? HL_TABSEL : HL_TAB]);
            tab_x0[t] = used;
            used += ab_text(a, name, avail - used);
            tab_x1[t] = used;
        }
        ab_str(a, hl_sgr[HL_TITLE]);
    } else {
        char name[600];
        snprintf(name, sizeof name, "  %s%s%s", b->path ? b->path : "New Buffer",
                 buf_modified(b) ? "  Modified" : "", b->readonly ? "  [Read-only]" : "");
        used += ab_text(a, name, avail - used > 0 ? avail - used : 0);
    }
    if (used < avail) ab_spaces(a, avail - used);
    if (rw <= E.cols) ab_text(a, right, rw);
}

static void draw_message(ABuf *a, int row, int *cur_row, int *cur_col) {
    ab_goto(a, row, 0);
    ab_str(a, hl_sgr[HL_NORMAL]);
    if (E.prompt_active) {
        ab_str(a, hl_sgr[HL_MESSAGE]);
        int used = ab_text(a, E.prompt_msg, E.cols);
        /* scroll prompt text if long */
        int plen = (int)strlen(E.prompt_buf);
        char save = E.prompt_buf[E.prompt_cur];
        E.prompt_buf[E.prompt_cur] = 0;
        int before = text_width(E.prompt_buf);
        E.prompt_buf[E.prompt_cur] = save;
        int start = 0;
        int room = E.cols - used - 1;
        if (room < 1) room = 1;
        if (before > room) {
            /* skip leading chars so cursor stays visible */
            int skip = before - room, wsum = 0, adv;
            while (start < plen && wsum < skip) { wsum += u8_width(E.prompt_buf, plen, start, &adv); start += adv; }
            before -= wsum;
        }
        int u2 = ab_text(a, E.prompt_buf + start, E.cols - used);
        ab_spaces(a, E.cols - used - u2);
        *cur_row = row; *cur_col = used + before;
        if (*cur_col >= E.cols) *cur_col = E.cols - 1;
        return;
    }
    if (E.msg[0]) {
        char m[600];
        snprintf(m, sizeof m, "[ %s ]", E.msg);
        int w = text_width(m);
        if (w > E.cols) w = E.cols;
        int pad = (E.cols - w) / 2;
        ab_spaces(a, pad);
        ab_str(a, hl_sgr[E.msg_is_err ? HL_ERRORMSG : HL_MESSAGE]);
        int u = ab_text(a, m, E.cols - pad);
        ab_str(a, hl_sgr[HL_NORMAL]);
        ab_spaces(a, E.cols - pad - u);
        return;
    }
    /* diagnostic under the cursor line */
    Window *w = cur_win();
    Buffer *b = w->buf;
    Diag *best = NULL;
    for (int i = 0; i < b->ndiags; i++) {
        Diag *d = &b->diags[i];
        if (w->cy >= d->line && w->cy <= d->end_line && (!best || d->severity < best->severity)) best = d;
    }
    if (best && best->msg) {
        ab_str(a, hl_sgr[HL_DIAG_ERROR + best->severity - 1]);
        char m[1024];
        snprintf(m, sizeof m, " %s: %s", best->severity == 1 ? "error" : best->severity == 2 ? "warning" : best->severity == 3 ? "info" : "hint", best->msg);
        for (char *p = m; *p; p++) if (*p == '\n') *p = ' ';
        int u = ab_text(a, m, E.cols);
        ab_str(a, hl_sgr[HL_NORMAL]);
        ab_spaces(a, E.cols - u);
        return;
    }
    ab_spaces(a, E.cols);
}

static void draw_helpbar(ABuf *a, int row) {
    int n = E.helpbar_n;
    int per = (n + 1) / 2;
    if (per < 1) per = 1;
    int colw = E.cols / per;
    for (int r = 0; r < 2; r++) {
        ab_goto(a, row + r, 0);
        int used = 0;
        for (int k = 0; k < per; k++) {
            int idx = r * per + k;
            int start = k * colw;
            if (used < start) { ab_str(a, hl_sgr[HL_NORMAL]); ab_spaces(a, start - used); used = start; }
            if (idx >= n) continue;
            ab_str(a, hl_sgr[HL_HELPKEY]);
            int u = ab_text(a, E.helpbar_keys[idx], colw);
            ab_str(a, hl_sgr[HL_HELPTEXT]);
            ab_add(a, " ", 1);
            u += 1;
            u += ab_text(a, E.helpbar_text[idx], colw - u > 0 ? colw - u : 0);
            used += u;
        }
        ab_str(a, hl_sgr[HL_NORMAL]);
        if (used < E.cols) ab_spaces(a, E.cols - used);
    }
}

static void draw_overlay(ABuf *a) {
    int n = E.ov_n, maxw = text_width(E.ov_title) + 4;
    for (int i = 0; i < n; i++) { int w = text_width(E.ov_lines[i]); if (w > maxw) maxw = w; }
    int boxw = maxw + 4;
    if (boxw > E.cols - 2) boxw = E.cols - 2;
    if (boxw < 10) boxw = E.cols < 10 ? E.cols : 10;
    int maxh = E.rows - 4;
    int boxh = n + 2;
    if (boxh > maxh) boxh = maxh;
    if (boxh < 3) boxh = 3;
    int x, y;
    if (E.overlay == 2) {
        Window *w = cur_win();
        int cy = w->top + (w->cy - w->rowoff);
        int cx = w->left + w->gutter + cx_to_rx(&w->buf->lines[w->cy], w->cx) - w->coloff;
        int bottom = E.rows - 1 - (E.opt.helpbar ? 2 : 0); /* first row we may not cover */
        int below = bottom - (cy + 1), above = cy - 1;
        if (boxh <= below) y = cy + 1;
        else if (boxh <= above) y = cy - boxh;
        else if (below >= above) { boxh = below < 3 ? 3 : below; y = cy + 1; }
        else { boxh = above < 3 ? 3 : above; y = cy - boxh; }
        if (y < 1) y = 1;
        x = cx - 1;
        if (x + boxw > E.cols) x = E.cols - boxw;
        if (x < 0) x = 0;
    } else {
        x = (E.cols - boxw) / 2;
        y = (E.rows - boxh) / 2;
        if (y < 1) y = 1;
    }
    E.ov_x = x; E.ov_y = y; E.ov_w = boxw; E.ov_h = boxh;
    int inner = boxh - 2;
    if (E.ov_sel < E.ov_scroll) E.ov_scroll = E.ov_sel;
    if (E.ov_sel >= E.ov_scroll + inner) E.ov_scroll = E.ov_sel - inner + 1;
    if (E.ov_scroll > n - inner) E.ov_scroll = n - inner;
    if (E.ov_scroll < 0) E.ov_scroll = 0;
    /* top border with title */
    ab_goto(a, y, x);
    ab_str(a, hl_sgr[HL_POPUPBORDER]);
    ab_str(a, "\xe2\x94\x8c");
    int used = 1;
    if (E.ov_title[0]) {
        char t[160]; snprintf(t, sizeof t, " %s ", E.ov_title);
        used += ab_text(a, t, boxw - 2);
    }
    while (used < boxw - 1) { ab_str(a, "\xe2\x94\x80"); used++; }
    ab_str(a, "\xe2\x94\x90");
    for (int r = 0; r < inner; r++) {
        int idx = E.ov_scroll + r;
        ab_goto(a, y + 1 + r, x);
        ab_str(a, hl_sgr[HL_POPUPBORDER]);
        ab_str(a, "\xe2\x94\x82");
        int sel = (E.overlay == 2 && idx == E.ov_sel);
        ab_str(a, hl_sgr[sel ? HL_POPUPSEL : HL_POPUP]);
        ab_add(a, " ", 1);
        int u = 1;
        if (idx < n) u += ab_text(a, E.ov_lines[idx], boxw - 3);
        ab_spaces(a, boxw - 2 - u);
        ab_str(a, hl_sgr[HL_POPUPBORDER]);
        ab_str(a, "\xe2\x94\x82");
    }
    ab_goto(a, y + boxh - 1, x);
    ab_str(a, "\xe2\x94\x94");
    char info[64] = "";
    if (n > inner) snprintf(info, sizeof info, " %d/%d ", (E.overlay == 2 ? E.ov_sel : E.ov_scroll) + 1, n);
    int iw = (int)strlen(info);
    for (int i = 1; i < boxw - 1 - iw; i++) ab_str(a, "\xe2\x94\x80");
    ab_str(a, info);
    ab_str(a, "\xe2\x94\x98");
}

void editor_refresh(void) {
    if (E.rows < 3 || E.cols < 10) return;
    Tab *t = cur_tab();
    do_layout();
    Window *wins[64]; int nw = 0;
    collect_leaves(t->root, wins, &nw, 64);
    for (int i = 0; i < nw; i++) win_scroll(wins[i]);
    do_layout(); /* gutter may change after scroll clamp */
    ABuf a = {0};
    ab_str(&a, "\x1b[?25l");
    if (E.dirty_screen) { ab_str(&a, "\x1b[0m\x1b[2J"); E.dirty_screen = 0; free(last_frame); last_frame = NULL; }
    draw_title(&a);
    for (int i = 0; i < nw; i++) draw_window(&a, wins[i], wins[i] == t->cur);
    draw_separators(&a, t->root, area_top(), 0, area_height(), E.cols);
    int crow = -1, ccol = -1;
    draw_message(&a, E.rows - 1 - (E.opt.helpbar ? 2 : 0), &crow, &ccol);
    if (E.opt.helpbar) draw_helpbar(&a, E.rows - 2);
    if (E.overlay) draw_overlay(&a);
    ab_str(&a, "\x1b[0m");
    if (!E.overlay) {
        if (crow < 0) {
            Window *w = t->cur;
            crow = w->top + (w->cy - w->rowoff);
            ccol = w->left + w->gutter + cx_to_rx(&w->buf->lines[w->cy], w->cx) - w->coloff;
        }
        ab_goto(&a, crow, ccol);
        ab_str(&a, "\x1b[?25h");
    }
    if (!last_frame || last_frame_n != a.n || memcmp(last_frame, a.b, a.n) != 0) {
        term_write(a.b, a.n);
        free(last_frame);
        last_frame = a.b; last_frame_n = a.n;
    } else free(a.b);
}

/* ======================= input loop ======================= */
static void fire_changes(void) {
    for (Buffer *b = E.buffers; b; b = b->next) {
        if (b->version != b->notified_version) {
            b->notified_version = b->version;
            lua_fire("BufChanged", b->id);
            /* the callback may free buffers; restart conservatively */
            break;
        }
    }
    Window *w = cur_win();
    if (w->buf != E.last_buf || w->cy != E.last_cy || w->cx != E.last_cx) {
        E.last_buf = w->buf; E.last_cy = w->cy; E.last_cx = w->cx;
        lua_fire("CursorMoved", w->buf->id);
    }
}

int editor_get_key(void) {
    if (E.pending_key) { int k = E.pending_key; E.pending_key = 0; return k; }
    for (;;) {
        if (g_resized) { g_resized = 0; term_get_size(&E.rows, &E.cols); E.dirty_screen = 1; }
        events_process();                 /* Lua callbacks from jobs and timers */
        if (E.quit) return K_NONE;        /* e.g. the updater closed the editor */
        int k;
        if (term_try_key(&k)) { if (k != K_NONE) return k; continue; }
        if (term_eof()) { E.quit = 1; return K_NONE; }
        fire_changes();
        if (events_pending()) continue;
        if (term_has_partial()) {
            /* lone ESC or a split escape sequence: wait briefly for the rest */
            size_t before = term_buffered();
            term_wait(25);
            if (term_buffered() == before && !events_pending() && term_force_key(&k) && k != K_NONE) return k;
            continue;
        }
#ifdef _WIN32
        /* consoles don't always deliver resize events; check before drawing */
        { int r, c; term_get_size(&r, &c); if (r != E.rows || c != E.cols) { E.rows = r; E.cols = c; E.dirty_screen = 1; } }
#endif
        editor_refresh();
#ifdef _WIN32
        term_wait(250);                   /* wake up periodically to notice resizes */
#else
        term_wait(-1);                    /* sleep until input, a job, a timer or a resize */
#endif
    }
}

/* ======================= prompts ======================= */
#define HIST 50
static char *history[HIST]; static int nhist = 0;

static void hist_add(const char *s) {
    if (!*s) return;
    if (nhist > 0 && strcmp(history[nhist - 1], s) == 0) return;
    if (nhist == HIST) { free(history[0]); memmove(history, history + 1, sizeof(char *) * (HIST - 1)); nhist--; }
    history[nhist++] = strdup(s);
}

static void prompt_insert(const char *s, int n) {
    int len = (int)strlen(E.prompt_buf);
    if (len + n >= (int)sizeof E.prompt_buf - 1) return;
    memmove(E.prompt_buf + E.prompt_cur + n, E.prompt_buf + E.prompt_cur, (size_t)(len - E.prompt_cur + 1));
    memcpy(E.prompt_buf + E.prompt_cur, s, (size_t)n);
    E.prompt_cur += n;
}

static void prompt_complete_path(void) {
    E.prompt_buf[E.prompt_cur] = 0; /* complete what's before the cursor */
    char typed[1100], exp[4200], dir[4200];
    snprintf(typed, sizeof typed, "%s", E.prompt_buf);
    nn_expand(typed, exp, sizeof exp);
    const char *base = nn_basename(exp);
    size_t dirlen = (size_t)(base - exp);
    if (dirlen == 0) snprintf(dir, sizeof dir, ".");
    else { memcpy(dir, exp, dirlen); dir[dirlen] = 0; }
    size_t bl = strlen(base);
    char **names = NULL;
    int n = nn_scandir(dir, &names);
    if (n <= 0) { free(names); return; }
    char common[1024] = "";
    int matches = 0;
    for (int i = 0; i < n; i++) {
        if (strncmp(names[i], base, bl) == 0 && (bl > 0 || names[i][0] != '.')) {
            if (!matches++) snprintf(common, sizeof common, "%s", names[i]);
            else { int k = 0; while (common[k] && common[k] == names[i][k]) k++; common[k] = 0; }
        }
        free(names[i]);
    }
    free(names);
    if (!matches) return;
    /* keep what the user typed (including a leading ~) and append the completion */
    size_t tl = strlen(typed) - bl;
    snprintf(E.prompt_buf + tl, sizeof E.prompt_buf - tl, "%s", common);
    E.prompt_cur = (int)strlen(E.prompt_buf);
    if (matches > 1) editor_message(0, "%d matches", matches);
}

int editor_prompt(const char *msg, const char *init, char *out, int outsz) {
    if (E.prompt_active) return 0;
    E.prompt_active = 1;
    snprintf(E.prompt_msg, sizeof E.prompt_msg, "%s", msg);
    snprintf(E.prompt_buf, sizeof E.prompt_buf, "%s", init ? init : "");
    E.prompt_cur = (int)strlen(E.prompt_buf);
    int hpos = nhist, ok = 0;
    int pathish = strstr(msg, "File") != NULL || strstr(msg, "file") != NULL;
    for (;;) {
        int k = editor_get_key();
        E.msg[0] = 0;
        int len = (int)strlen(E.prompt_buf);
        if (k == K_ENTER || k == 10) { ok = 1; break; }
        if (k == K_ESC || k == 3 || k == 7) break;
        if (k == K_BKSP || k == 8) {
            if (E.prompt_cur > 0) {
                int p = u8_prev(E.prompt_buf, E.prompt_cur);
                memmove(E.prompt_buf + p, E.prompt_buf + E.prompt_cur, (size_t)(len - E.prompt_cur + 1));
                E.prompt_cur = p;
            }
        } else if (k == K_DEL || k == 4) {
            if (E.prompt_cur < len) {
                int nx = u8_next(E.prompt_buf, len, E.prompt_cur);
                memmove(E.prompt_buf + E.prompt_cur, E.prompt_buf + nx, (size_t)(len - nx + 1));
            }
        } else if (k == K_LEFT || k == 2) { E.prompt_cur = u8_prev(E.prompt_buf, E.prompt_cur); }
        else if (k == K_RIGHT || k == 6) { E.prompt_cur = u8_next(E.prompt_buf, len, E.prompt_cur); }
        else if (k == K_HOME || k == 1) E.prompt_cur = 0;
        else if (k == K_END || k == 5) E.prompt_cur = len;
        else if (k == 21) { E.prompt_buf[0] = 0; E.prompt_cur = 0; }
        else if (k == K_UP) {
            if (hpos > 0) { hpos--; snprintf(E.prompt_buf, sizeof E.prompt_buf, "%s", history[hpos]); E.prompt_cur = (int)strlen(E.prompt_buf); }
        } else if (k == K_DOWN) {
            if (hpos < nhist - 1) { hpos++; snprintf(E.prompt_buf, sizeof E.prompt_buf, "%s", history[hpos]); }
            else { hpos = nhist; E.prompt_buf[0] = 0; }
            E.prompt_cur = (int)strlen(E.prompt_buf);
        } else if (k == K_TAB && pathish) {
            prompt_complete_path();
        } else if (k == K_PASTE_START) {
            for (;;) {
                int c = term_read_key(200);
                if (c == K_PASTE_END || c == K_NONE) break;
                if (c >= 32 && c < 0x100 && c != 127) { char ch = (char)c; prompt_insert(&ch, 1); }
            }
        } else if (k == K_TAB || (k >= 32 && k < 0x100 && k != 127)) {
            char ch = (char)k;
            prompt_insert(&ch, 1);
        }
    }
    E.prompt_active = 0;
    if (ok) {
        snprintf(out, (size_t)outsz, "%s", E.prompt_buf);
        hist_add(E.prompt_buf);
    }
    return ok;
}

/* returns chosen char (lowercase) or 0 when cancelled */
int editor_ask(const char *msg, const char *choices) {
    if (E.prompt_active) return 0;
    E.prompt_active = 1;
    snprintf(E.prompt_msg, sizeof E.prompt_msg, "%s", msg);
    E.prompt_buf[0] = 0; E.prompt_cur = 0;
    int r = 0;
    for (;;) {
        int k = editor_get_key();
        if (k == K_ESC || k == 3) break;
        if (k < 0x100 && k > 0 && strchr(choices, tolower(k))) { r = tolower(k); break; }
    }
    E.prompt_active = 0;
    return r;
}

/* popup=1: read-only scrollable box; popup=0: selectable menu. Returns index or -1. */
int editor_menu(char **items, int n, const char *title, int popup) {
    if (E.overlay || n <= 0) return -1;
    E.overlay = popup ? 1 : 2;
    E.ov_lines = items; E.ov_n = n; E.ov_sel = 0; E.ov_scroll = 0;
    snprintf(E.ov_title, sizeof E.ov_title, "%s", title ? title : "");
    int result = -1;
    for (;;) {
        int k = editor_get_key();
        int inner = E.ov_h - 2 > 0 ? E.ov_h - 2 : 1;
        if (popup) {
            if (k == K_UP || k == 16) { if (E.ov_scroll > 0) E.ov_scroll--; continue; }
            if (k == K_DOWN || k == 14) { if (E.ov_scroll < n - inner) E.ov_scroll++; continue; }
            if (k == K_PGUP || k == 25) { E.ov_scroll -= inner; if (E.ov_scroll < 0) E.ov_scroll = 0; continue; }
            if (k == K_PGDN || k == 22) { E.ov_scroll += inner; if (E.ov_scroll > n - inner) E.ov_scroll = n - inner; if (E.ov_scroll < 0) E.ov_scroll = 0; continue; }
            if (k == K_MOUSE) {
                if (g_mouse.button == 64 && E.ov_scroll > 0) E.ov_scroll--;
                else if (g_mouse.button == 65 && E.ov_scroll < n - inner) E.ov_scroll++;
                else if (g_mouse.press && g_mouse.button == 0) break;
                continue;
            }
            break;
        }
        if (k == K_UP || k == 16 || k == K_STAB) { E.ov_sel = (E.ov_sel - 1 + n) % n; continue; }
        if (k == K_DOWN || k == 14 || k == K_TAB) { E.ov_sel = (E.ov_sel + 1) % n; continue; }
        if (k == K_PGUP) { E.ov_sel -= inner; if (E.ov_sel < 0) E.ov_sel = 0; continue; }
        if (k == K_PGDN) { E.ov_sel += inner; if (E.ov_sel >= n) E.ov_sel = n - 1; continue; }
        if (k == K_ENTER || k == 10) { result = E.ov_sel; break; }
        if (k == K_ESC || k == 3) break;
        if (k == K_MOUSE) {
            if (g_mouse.button == 64) { if (E.ov_sel > 0) E.ov_sel--; continue; }
            if (g_mouse.button == 65) { if (E.ov_sel < n - 1) E.ov_sel++; continue; }
            if (g_mouse.press && g_mouse.button == 0) {
                int r = g_mouse.y - E.ov_y - 1;
                if (g_mouse.x >= E.ov_x && g_mouse.x < E.ov_x + E.ov_w && r >= 0 && r < inner && E.ov_scroll + r < n) {
                    result = E.ov_scroll + r; break;
                }
                break;
            }
            continue;
        }
        /* any other key closes the menu and is processed normally */
        E.pending_key = k;
        break;
    }
    E.overlay = 0;
    E.ov_lines = NULL;
    return result;
}

/* ======================= window / tab management ======================= */
static void buf_release(Buffer *b) {
    b->refs--;
    if (b->refs <= 0) {
        lua_fire("BufClose", b->id);
        buf_free(b);
    }
}

static void attach(Window *w, Buffer *b) {
    Buffer *old = w->buf;
    if (old == b) return;
    b->refs++;
    w->buf = b;
    w->cx = w->cy = w->rowoff = w->coloff = w->want_rx = 0;
    w->mark = 0;
    if (old) {
        if (old->refs == 1 && buf_modified(old)) old->refs++; /* keep modified buffers alive (hidden) */
        buf_release(old);
    }
}

static void announce(Buffer *b) {
    if (!b->opened) { b->opened = 1; lua_fire("BufRead", b->id); }
    lua_fire("BufEnter", b->id);
}

static int tab_new_with(Buffer *b) {
    if (E.ntabs >= MAX_TABS) { editor_message(1, "Too many tabs"); return -1; }
    Window *w = win_new(b);
    Tab *t = &E.tabs[E.ntabs];
    t->root = node_leaf(w);
    t->cur = w;
    E.curtab = E.ntabs++;
    return 0;
}

static void split_cur(int kind) {
    Tab *t = cur_tab();
    Window *w = t->cur;
    Node *leaf = find_leaf(t->root, w);
    if (count_leaves(t->root) >= 16) { editor_message(1, "Too many windows"); return; }
    Window *nw = win_new(w->buf);
    nw->cx = w->cx; nw->cy = w->cy; nw->rowoff = w->rowoff; nw->want_rx = w->want_rx;
    Node *a = node_leaf(w), *b = node_leaf(nw);
    leaf->kind = kind; leaf->w = NULL; leaf->a = a; leaf->b = b;
    a->parent = leaf; b->parent = leaf;
    t->cur = nw;
}

static void close_window(Window *w) {
    Tab *t = cur_tab();
    Node *leaf = find_leaf(t->root, w);
    Buffer *b = w->buf;
    if (leaf == t->root) {
        free(leaf);
        free(w);
        buf_release(b);
        int ti = E.curtab;
        memmove(&E.tabs[ti], &E.tabs[ti + 1], sizeof(Tab) * (size_t)(E.ntabs - ti - 1));
        E.ntabs--;
        if (E.ntabs == 0) { E.quit = 1; return; }
        if (E.curtab >= E.ntabs) E.curtab = E.ntabs - 1;
        return;
    }
    Node *p = leaf->parent;
    Node *sib = p->a == leaf ? p->b : p->a;
    /* replace parent with sibling */
    p->kind = sib->kind; p->a = sib->a; p->b = sib->b; p->w = sib->w;
    if (p->a) p->a->parent = p;
    if (p->b) p->b->parent = p;
    free(sib); free(leaf);
    Window *ws[64]; int n = 0;
    collect_leaves(p, ws, &n, 64);
    t->cur = ws[0];
    free(w);
    buf_release(b);
}

int editor_open(const char *path, const char *how) {
    if (!path || !*path) return -1;
    char exp[4096];
    nn_expand(path, exp, sizeof exp);
    path = exp;
    Buffer *b = buf_open(path);
    if (!how) how = "edit";
    if (strcmp(how, "tab") == 0) { if (tab_new_with(b) < 0) return -1; }
    else if (strcmp(how, "split") == 0) { split_cur(1); attach(cur_win(), b); }
    else if (strcmp(how, "vsplit") == 0) { split_cur(2); attach(cur_win(), b); }
    else attach(cur_win(), b);
    announce(b);
    return b->id;
}

/* ======================= editing helpers ======================= */
static int delete_selection(Window *w) {
    int y1, x1, y2, x2;
    if (!sel_range(w, &y1, &x1, &y2, &x2)) { w->mark = 0; return 0; }
    free(buf_delete(w->buf, y1, x1, y2, x2, 1, NULL));
    w->mark = 0; w->shiftsel = 0;
    editor_set_cursor(w, y1, x1);
    return 1;
}

static void insert_text(const char *t, int n) {
    Window *w = cur_win();
    if (w->mark && w->shiftsel) delete_selection(w);
    int ey, ex;
    buf_insert(w->buf, w->cy, w->cx, t, n, 1, &ey, &ex);
    w->cy = ey; w->cx = ex;
    set_want(w);
    E.hlsearch = 0;
}

static void set_clip(const char *t, int n, int append) {
    if (append && E.clip) {
        E.clip = realloc(E.clip, (size_t)(E.cliplen + n + 1));
        memcpy(E.clip + E.cliplen, t, (size_t)n);
        E.cliplen += n;
    } else {
        free(E.clip);
        E.clip = malloc((size_t)n + 1);
        memcpy(E.clip, t, (size_t)n);
        E.cliplen = n;
    }
    E.clip[E.cliplen] = 0;
    if (E.opt.osc52) {
        static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        size_t on = 4 * ((size_t)E.cliplen + 2) / 3 + 16;
        char *o = malloc(on + 16);
        size_t k = 0;
        k += (size_t)sprintf(o, "\x1b]52;c;");
        const unsigned char *s = (const unsigned char *)E.clip;
        for (int i = 0; i < E.cliplen; i += 3) {
            unsigned v = (unsigned)s[i] << 16;
            if (i + 1 < E.cliplen) v |= (unsigned)s[i+1] << 8;
            if (i + 2 < E.cliplen) v |= s[i+2];
            o[k++] = b64[(v >> 18) & 63];
            o[k++] = b64[(v >> 12) & 63];
            o[k++] = i + 1 < E.cliplen ? b64[(v >> 6) & 63] : '=';
            o[k++] = i + 2 < E.cliplen ? b64[v & 63] : '=';
        }
        o[k++] = '\a';
        term_write(o, k);
        free(o);
    }
}

static int is_wordc(int c) { return isalnum(c) || c == '_' || c >= 0x80; }

/* ======================= actions ======================= */
#define W (cur_win())
#define B (cur_win()->buf)
static int cut_chain = 0;

static void before_move(Window *w, int selecting) {
    if (selecting) {
        if (!w->mark) { w->mark = 1; w->my = w->cy; w->mx = w->cx; w->shiftsel = 1; }
    } else if (w->shiftsel) { w->mark = 0; w->shiftsel = 0; }
}

static void mv_left(void) {
    Window *w = W;
    if (w->cx > 0) w->cx = u8_prev(B->lines[w->cy].s, w->cx);
    else if (w->cy > 0) { w->cy--; w->cx = B->lines[w->cy].len; }
    set_want(w);
}
static void mv_right(void) {
    Window *w = W; Line *l = &B->lines[w->cy];
    if (w->cx < l->len) w->cx = u8_next(l->s, l->len, w->cx);
    else if (w->cy < B->nlines - 1) { w->cy++; w->cx = 0; }
    set_want(w);
}
static void mv_vert(int d) {
    Window *w = W;
    w->cy += d;
    if (w->cy < 0) w->cy = 0;
    if (w->cy >= B->nlines) w->cy = B->nlines - 1;
    w->cx = rx_to_cx(&B->lines[w->cy], w->want_rx);
}
static void mv_home(void) {
    Window *w = W; Line *l = &B->lines[w->cy];
    int fnb = 0;
    while (fnb < l->len && (l->s[fnb] == ' ' || l->s[fnb] == '\t')) fnb++;
    w->cx = (w->cx == fnb) ? 0 : fnb;
    set_want(w);
}
static void mv_end(void) { W->cx = B->lines[W->cy].len; set_want(W); }
static void mv_word_right(void) {
    Window *w = W; Line *l = &B->lines[w->cy];
    if (w->cx >= l->len) { mv_right(); return; }
    while (w->cx < l->len && !is_wordc((unsigned char)l->s[w->cx])) w->cx++;
    while (w->cx < l->len && is_wordc((unsigned char)l->s[w->cx])) w->cx++;
    set_want(w);
}
static void mv_word_left(void) {
    Window *w = W; Line *l = &B->lines[w->cy];
    if (w->cx == 0) { mv_left(); return; }
    while (w->cx > 0 && !is_wordc((unsigned char)l->s[w->cx - 1])) w->cx--;
    while (w->cx > 0 && is_wordc((unsigned char)l->s[w->cx - 1])) w->cx--;
    set_want(w);
}

static void a_left(void) { Window *w = W; int had = w->mark && w->shiftsel; int y1,x1,y2,x2;
    if (had && sel_range(w,&y1,&x1,&y2,&x2)) { before_move(w,0); editor_set_cursor(w,y1,x1); return; }
    before_move(w, 0); mv_left(); }
static void a_right(void) { Window *w = W; int had = w->mark && w->shiftsel; int y1,x1,y2,x2;
    if (had && sel_range(w,&y1,&x1,&y2,&x2)) { before_move(w,0); editor_set_cursor(w,y2,x2); return; }
    before_move(w, 0); mv_right(); }
static void a_up(void) { before_move(W, 0); mv_vert(-1); }
static void a_down(void) { before_move(W, 0); mv_vert(1); }
static void a_home(void) { before_move(W, 0); mv_home(); }
static void a_end(void) { before_move(W, 0); mv_end(); }
static void a_word_left(void) { before_move(W, 0); mv_word_left(); }
static void a_word_right(void) { before_move(W, 0); mv_word_right(); }
static void a_top(void) { before_move(W, 0); editor_set_cursor(W, 0, 0); }
static void a_bottom(void) { before_move(W, 0); editor_set_cursor(W, B->nlines - 1, B->lines[B->nlines - 1].len); }
static void a_pageup(void) { Window *w = W; before_move(w, 0); int d = w->text_rows - 2; if (d < 1) d = 1; w->rowoff -= d; if (w->rowoff < 0) w->rowoff = 0; mv_vert(-d); }
static void a_pagedown(void) { Window *w = W; before_move(w, 0); int d = w->text_rows - 2; if (d < 1) d = 1; w->rowoff += d; mv_vert(d); }
static void s_left(void) { before_move(W, 1); mv_left(); }
static void s_right(void) { before_move(W, 1); mv_right(); }
static void s_up(void) { before_move(W, 1); mv_vert(-1); }
static void s_down(void) { before_move(W, 1); mv_vert(1); }
static void s_home(void) { before_move(W, 1); mv_home(); }
static void s_end(void) { before_move(W, 1); mv_end(); }
static void s_word_left(void) { before_move(W, 1); mv_word_left(); }
static void s_word_right(void) { before_move(W, 1); mv_word_right(); }
static void s_top(void) { before_move(W, 1); editor_set_cursor(W, 0, 0); }
static void s_bottom(void) { before_move(W, 1); editor_set_cursor(W, B->nlines - 1, B->lines[B->nlines - 1].len); }
static void s_pageup(void) { Window *w = W; before_move(w, 1); int d = w->text_rows - 2; if (d < 1) d = 1; mv_vert(-d); }
static void s_pagedown(void) { Window *w = W; before_move(w, 1); int d = w->text_rows - 2; if (d < 1) d = 1; mv_vert(d); }
static void a_select_all(void) {
    Window *w = W;
    w->mark = 1; w->shiftsel = 1; w->my = 0; w->mx = 0;
    editor_set_cursor(w, B->nlines - 1, B->lines[B->nlines - 1].len);
}

static void a_newline(void) {
    Window *w = W;
    if (w->mark && w->shiftsel) delete_selection(w);
    Line *l = &B->lines[w->cy];
    char buf[1024]; int n = 0;
    buf[n++] = '\n';
    if (E.opt.autoindent) {
        for (int i = 0; i < l->len && i < w->cx && n < (int)sizeof buf - 1 && (l->s[i] == ' ' || l->s[i] == '\t'); i++)
            buf[n++] = l->s[i];
    }
    if (E.opt.smartindent && E.opt.autoindent) {
        int k = w->cx - 1;
        while (k >= 0 && (l->s[k] == ' ' || l->s[k] == '\t')) k--;
        char last = k >= 0 ? l->s[k] : 0;
        int open = last == '{' || last == '(' || last == '[' || (last == ':' && strcmp(B->ft, "python") == 0);
        if (open) {
            int indent_end = n; /* remember where the copied indent ends */
            if (E.opt.expandtab) for (int i = 0; i < E.opt.tabsize && n < (int)sizeof buf - 1; i++) buf[n++] = ' ';
            else if (n < (int)sizeof buf - 1) buf[n++] = '\t';
            /* cursor sits between a pair like {} : put the closer on its own line */
            char next = w->cx < l->len ? l->s[w->cx] : 0;
            if ((last == '{' && next == '}') || (last == '(' && next == ')') || (last == '[' && next == ']')) {
                insert_text(buf, n);
                int cy = w->cy, cx = w->cx;
                char tail[1024]; int tn = 0;
                tail[tn++] = '\n';
                for (int i = 1; i < indent_end; i++) tail[tn++] = buf[i];
                insert_text(tail, tn);
                editor_set_cursor(w, cy, cx);
                return;
            }
        }
    }
    insert_text(buf, n);
}

static void a_backspace(void) {
    Window *w = W;
    if (w->mark && w->shiftsel) { delete_selection(w); return; }
    if (w->cx > 0) {
        Line *l = &B->lines[w->cy];
        int p = u8_prev(l->s, w->cx);
        /* soft tab: remove a whole indent level of spaces */
        if (E.opt.expandtab && l->s[p] == ' ') {
            int allsp = 1;
            for (int i = 0; i < w->cx; i++) if (l->s[i] != ' ') { allsp = 0; break; }
            if (allsp) { int k = (w->cx - 1) % E.opt.tabsize + 1; p = w->cx - k; }
        }
        free(buf_delete(B, w->cy, p, w->cy, w->cx, 1, NULL));
        w->cx = p;
    } else if (w->cy > 0) {
        int px = B->lines[w->cy - 1].len;
        free(buf_delete(B, w->cy - 1, px, w->cy, 0, 1, NULL));
        w->cy--; w->cx = px;
    }
    set_want(w);
    E.hlsearch = 0;
}

static void a_delete(void) {
    Window *w = W;
    if (w->mark && w->shiftsel) { delete_selection(w); return; }
    Line *l = &B->lines[w->cy];
    if (w->cx < l->len) free(buf_delete(B, w->cy, w->cx, w->cy, u8_next(l->s, l->len, w->cx), 1, NULL));
    else if (w->cy < B->nlines - 1) free(buf_delete(B, w->cy, w->cx, w->cy + 1, 0, 1, NULL));
    E.hlsearch = 0;
}

static void a_delete_word_left(void) {
    Window *w = W;
    int ey = w->cy, ex = w->cx;
    mv_word_left();
    free(buf_delete(B, w->cy, w->cx, ey, ex, 1, NULL));
    set_want(w);
}
static void a_delete_word_right(void) {
    Window *w = W;
    int sy = w->cy, sx = w->cx;
    mv_word_right();
    int ey = w->cy, ex = w->cx;
    w->cy = sy; w->cx = sx;
    free(buf_delete(B, sy, sx, ey, ex, 1, NULL));
    set_want(w);
}

static void indent_lines(int y1, int y2, int dir) {
    Buffer *b = B;
    Window *w = W;
    for (int y = y1; y <= y2; y++) {
        Line *l = &b->lines[y];
        if (dir > 0) {
            if (l->len == 0) continue;
            char sp[64]; int n;
            if (E.opt.expandtab) { n = E.opt.tabsize; memset(sp, ' ', (size_t)n); } else { sp[0] = '\t'; n = 1; }
            buf_insert(b, y, 0, sp, n, 1, NULL, NULL);
            if (w->cy == y) w->cx += n;
            if (w->mark && w->my == y) w->mx += n;
        } else {
            int n = 0;
            if (l->len > 0 && l->s[0] == '\t') n = 1;
            else while (n < l->len && n < E.opt.tabsize && l->s[n] == ' ') n++;
            if (!n) continue;
            free(buf_delete(b, y, 0, y, n, 1, NULL));
            if (w->cy == y) { w->cx -= n; if (w->cx < 0) w->cx = 0; }
            if (w->mark && w->my == y) { w->mx -= n; if (w->mx < 0) w->mx = 0; }
        }
    }
    set_want(w);
}

static void a_indent(void) {
    Window *w = W; int y1, x1, y2, x2;
    if (sel_range(w, &y1, &x1, &y2, &x2)) { if (x2 == 0 && y2 > y1) y2--; indent_lines(y1, y2, 1); }
    else indent_lines(w->cy, w->cy, 1);
}
static void a_unindent(void) {
    Window *w = W; int y1, x1, y2, x2;
    if (sel_range(w, &y1, &x1, &y2, &x2)) { if (x2 == 0 && y2 > y1) y2--; indent_lines(y1, y2, -1); }
    else indent_lines(w->cy, w->cy, -1);
}

static void a_tab(void) {
    Window *w = W; int y1, x1, y2, x2;
    if (sel_range(w, &y1, &x1, &y2, &x2) && y2 > y1) { a_indent(); return; }
    if (E.opt.expandtab) {
        int rx = cx_to_rx(&B->lines[w->cy], w->cx);
        int n = E.opt.tabsize - rx % E.opt.tabsize;
        char sp[64]; memset(sp, ' ', (size_t)n);
        insert_text(sp, n);
    } else insert_text("\t", 1);
}

static void a_cut(void) {
    Window *w = W; Buffer *b = B;
    int y1, x1, y2, x2;
    if (sel_range(w, &y1, &x1, &y2, &x2)) {
        int n; char *t = buf_delete(b, y1, x1, y2, x2, 1, &n);
        set_clip(t, n, 0); free(t);
        w->mark = 0; w->shiftsel = 0;
        editor_set_cursor(w, y1, x1);
        return;
    }
    w->mark = 0;
    if (w->cy < b->nlines - 1) {
        int n; char *t = buf_delete(b, w->cy, 0, w->cy + 1, 0, 1, &n);
        set_clip(t, n, cut_chain); free(t);
    } else {
        Line *l = &b->lines[w->cy];
        if (l->len == 0 && b->nlines == 1) return;
        int n; char *t = buf_delete(b, w->cy, 0, w->cy, l->len, 1, &n);
        t = realloc(t, (size_t)n + 2); t[n++] = '\n'; t[n] = 0;
        set_clip(t, n, cut_chain); free(t);
        if (w->cy > 0) { free(buf_delete(b, w->cy - 1, b->lines[w->cy - 1].len, w->cy, 0, 1, NULL)); w->cy--; }
    }
    w->cx = 0;
    set_want(w);
    E.last_was_cut = 1;
}

static void a_copy(void) {
    Window *w = W;
    int y1, x1, y2, x2;
    if (sel_range(w, &y1, &x1, &y2, &x2)) {
        int n; char *t = buf_get_range(B, y1, x1, y2, x2, &n);
        set_clip(t, n, 0); free(t);
        w->mark = 0; w->shiftsel = 0;
        editor_message(0, "Copied %d byte%s", n, n == 1 ? "" : "s");
        return;
    }
    Line *l = &B->lines[w->cy];
    char *t = malloc((size_t)l->len + 2);
    memcpy(t, l->s, (size_t)l->len); t[l->len] = '\n';
    set_clip(t, l->len + 1, cut_chain); free(t);
    if (w->cy < B->nlines - 1) { w->cy++; w->cx = 0; }
    E.last_was_cut = 1;
}

static void a_paste(void) {
    if (!E.clip || E.cliplen == 0) { editor_message(0, "Cutbuffer is empty"); return; }
    Window *w = W;
    if (w->mark && w->shiftsel) delete_selection(w);
    /* whole-line clips paste at the start of the line, like nano */
    if (E.clip[E.cliplen - 1] == '\n' && !w->mark) w->cx = 0;
    insert_text(E.clip, E.cliplen);
}

static void a_mark(void) {
    Window *w = W;
    if (w->mark && !w->shiftsel) { w->mark = 0; editor_message(0, "Mark Unset"); }
    else { w->mark = 1; w->shiftsel = 0; w->my = w->cy; w->mx = w->cx; editor_message(0, "Mark Set"); }
}

static void a_undo(void) {
    int cy, cx;
    if (buf_undo(B, &cy, &cx)) { W->mark = 0; editor_set_cursor(W, cy, cx); }
    else editor_message(0, "Nothing to undo");
}
static void a_redo(void) {
    int cy, cx;
    if (buf_redo(B, &cy, &cx)) { W->mark = 0; editor_set_cursor(W, cy, cx); }
    else editor_message(0, "Nothing to redo");
}

static int do_save_as(Buffer *b) {
    char path[4096];
    if (!editor_prompt("File Name to Write: ", b->path ? b->path : "", path, sizeof path) || !*path) {
        editor_message(0, "Cancelled");
        return -1;
    }
    char exp[4096];
    nn_expand(path, exp, sizeof exp);
    snprintf(path, sizeof path, "%s", exp);
    if ((!b->path || strcmp(path, b->path) != 0) && nn_exists(path)) {
        if (editor_ask("File exists -- overwrite? (Y/N) ", "yn") != 'y') { editor_message(0, "Cancelled"); return -1; }
    }
    lua_fire("BufWritePre", b->id);
    int r = buf_save(b, path);
    if (r == 0) lua_fire("BufWrite", b->id);
    return r;
}

static int do_save(Buffer *b) {
    if (!b->path) return do_save_as(b);
    lua_fire("BufWritePre", b->id);
    int r = buf_save(b, NULL);
    if (r == 0) lua_fire("BufWrite", b->id);
    return r;
}

static void a_save(void) { do_save(B); }
static void a_saveas(void) { do_save_as(B); }

static int windows_showing(Buffer *b) {
    int n = 0;
    for (int t = 0; t < E.ntabs; t++) {
        Window *ws[64]; int k = 0;
        collect_leaves(E.tabs[t].root, ws, &k, 64);
        for (int i = 0; i < k; i++) if (ws[i]->buf == b) n++;
    }
    return n;
}

static void a_quit(void) {
    Window *w = W; Buffer *b = w->buf;
    if (buf_modified(b) && windows_showing(b) == 1) {
        int c = editor_ask("Save modified buffer?  (Y)es  (N)o  ^C Cancel ", "yn");
        if (c == 0) { editor_message(0, "Cancelled"); return; }
        if (c == 'y' && do_save(b) != 0) return;
        if (c == 'n') b->savedpos = b->undopos; /* discard */
    }
    close_window(w);
}

void editor_quit_all(int force) {
    for (Buffer *b = E.buffers; b && !force; b = b->next) {
        if (!buf_modified(b)) continue;
        char m[600];
        snprintf(m, sizeof m, "Save modified buffer %s?  (Y)es  (N)o  ^C Cancel ", b->path ? b->path : "New Buffer");
        int c = editor_ask(m, "yn");
        if (c == 0) { editor_message(0, "Cancelled"); return; }
        if (c == 'y' && do_save(b) != 0) return;
    }
    E.quit = 1;
}
static void a_quit_all(void) { editor_quit_all(0); }

static void a_open(void) {
    char p[1024];
    if (editor_prompt("File to open (new tab): ", "", p, sizeof p) && *p) editor_open(p, "tab");
}
static void a_open_here(void) {
    char p[1024];
    if (editor_prompt("File to open: ", "", p, sizeof p) && *p) editor_open(p, "edit");
}

static void a_insert_file(void) {
    char p[1024], exp[4096];
    if (!editor_prompt("File to insert: ", "", p, sizeof p) || !*p) return;
    nn_expand(p, exp, sizeof exp);
    char *data = NULL; size_t n = 0; const char *err = NULL;
    if (nn_read_file(exp, &data, &n, &err) != 0) { editor_message(1, "Cannot open %s: %s", p, err ? err : "error"); return; }
    size_t k = 0; /* strip CR of CRLF */
    for (size_t i = 0; i < n; i++) if (!(data[i] == '\r' && i + 1 < n && data[i+1] == '\n')) data[k++] = data[i];
    if (k) insert_text(data, (int)k);
    free(data);
    editor_message(0, "Inserted %s", p);
}

static int find_text(Buffer *b, const char *q, int sy, int sx, int dir, int *my, int *mx) {
    int ql = (int)strlen(q);
    if (!ql) return 0;
    int n = b->nlines;
    for (int step = 0; step <= n; step++) {
        int y = ((sy + dir * step) % n + n) % n;
        Line *l = &b->lines[y];
        if (dir > 0) {
            int start = step == 0 ? sx : 0;
            for (int i = start; i + ql <= l->len; i++) {
                int m = E.opt.ignorecase ? ci_match(l->s + i, q, ql) : memcmp(l->s + i, q, (size_t)ql) == 0;
                if (m) { *my = y; *mx = i; return 1; }
            }
        } else {
            int end = step == 0 ? sx - 1 : l->len - ql;
            for (int i = end; i >= 0; i--) {
                if (i + ql > l->len) continue;
                int m = E.opt.ignorecase ? ci_match(l->s + i, q, ql) : memcmp(l->s + i, q, (size_t)ql) == 0;
                if (m) { *my = y; *mx = i; return 1; }
            }
        }
    }
    return 0;
}

static void search_dir(int dir) {
    Window *w = W;
    if (!E.search[0]) { editor_message(0, "No current search pattern"); return; }
    int my, mx;
    int sx = dir > 0 ? w->cx + 1 : w->cx;
    int sy = w->cy;
    if (dir > 0 && sx > B->lines[sy].len) { sy = (sy + 1) % B->nlines; sx = 0; }
    if (find_text(B, E.search, sy, sx, dir, &my, &mx)) {
        if (my == w->cy && mx == w->cx) editor_message(0, "This is the only occurrence");
        else if ((dir > 0 && (my < w->cy || (my == w->cy && mx < w->cx))) ||
                 (dir < 0 && (my > w->cy || (my == w->cy && mx > w->cx))))
            editor_message(0, "Search Wrapped");
        before_move(w, 0);
        editor_set_cursor(w, my, mx);
        E.hlsearch = 1;
    } else editor_message(0, "\"%s\" not found", E.search);
}

static void a_search(void) {
    char p[256], m[300];
    if (E.search[0]) snprintf(m, sizeof m, "Search [%s]: ", E.search); else snprintf(m, sizeof m, "Search: ");
    if (!editor_prompt(m, "", p, sizeof p)) { editor_message(0, "Cancelled"); return; }
    if (p[0]) snprintf(E.search, sizeof E.search, "%s", p);
    search_dir(1);
}
static void a_search_back(void) {
    char p[256], m[300];
    if (E.search[0]) snprintf(m, sizeof m, "Search Backwards [%s]: ", E.search); else snprintf(m, sizeof m, "Search Backwards: ");
    if (!editor_prompt(m, "", p, sizeof p)) { editor_message(0, "Cancelled"); return; }
    if (p[0]) snprintf(E.search, sizeof E.search, "%s", p);
    search_dir(-1);
}
static void a_search_next(void) { search_dir(1); }
static void a_search_prev(void) { search_dir(-1); }

static void a_replace(void) {
    char p[256], r[256], m[300];
    Window *w = W; Buffer *b = B;
    if (E.search[0]) snprintf(m, sizeof m, "Search (to replace) [%s]: ", E.search); else snprintf(m, sizeof m, "Search (to replace): ");
    if (!editor_prompt(m, "", p, sizeof p)) { editor_message(0, "Cancelled"); return; }
    if (p[0]) snprintf(E.search, sizeof E.search, "%s", p);
    if (!E.search[0]) return;
    snprintf(m, sizeof m, "Replace with: ");
    if (!editor_prompt(m, "", r, sizeof r)) { editor_message(0, "Cancelled"); return; }
    int ql = (int)strlen(E.search), rl = (int)strlen(r);
    int y = w->cy, x = w->cx, count = 0, all = 0;
    int start_y = y, start_x = x, wrapped = 0;
    int oy = w->cy, ox = w->cx;
    for (;;) {
        int my, mx;
        if (!find_text(b, E.search, y, x, 1, &my, &mx)) break;
        if (my < y || (my == y && mx < x)) {
            if (wrapped) break;
            wrapped = 1;
        }
        if (wrapped && (my > start_y || (my == start_y && mx >= start_x))) break;
        int doit = all;
        if (!all) {
            w->mark = 1; w->shiftsel = 1; w->my = my; w->mx = mx;
            editor_set_cursor(w, my, mx + ql);
            int c = editor_ask("Replace this instance?  (Y)es  (N)o  (A)ll  ^C Cancel ", "yna");
            w->mark = 0; w->shiftsel = 0;
            if (c == 0) break;
            if (c == 'a') { all = 1; doit = 1; }
            if (c == 'y') doit = 1;
        }
        if (doit) {
            free(buf_delete(b, my, mx, my, mx + ql, 1, NULL));
            buf_insert(b, my, mx, r, rl, 1, NULL, NULL);
            if (wrapped && my == start_y && mx < start_x) start_x += rl - ql;
            count++;
            y = my; x = mx + rl;
            oy = my; ox = mx + rl;
        } else { y = my; x = mx + 1; }
        if (x > b->lines[y].len) { y++; x = 0; if (y >= b->nlines) { y = 0; if (wrapped) break; wrapped = 1; } }
    }
    editor_set_cursor(w, oy, ox);
    editor_message(0, "Replaced %d occurrence%s", count, count == 1 ? "" : "s");
}

static void a_goto_line(void) {
    char p[64];
    if (!editor_prompt("Enter line number, column number: ", "", p, sizeof p) || !*p) { editor_message(0, "Cancelled"); return; }
    int l = 0, c = 1;
    if (sscanf(p, "%d,%d", &l, &c) < 1 && sscanf(p, "%d %d", &l, &c) < 1) { editor_message(1, "Invalid line or column number"); return; }
    if (l < 0) l = B->nlines + l + 1;
    before_move(W, 0);
    W->cy = l - 1;
    win_clamp(W);
    W->cx = rx_to_cx(&B->lines[W->cy], c - 1);
    set_want(W);
}

static void a_cursor_pos(void) {
    Window *w = W; Buffer *b = w->buf;
    long total = 0, before = 0;
    for (int i = 0; i < b->nlines; i++) {
        if (i < w->cy) before += b->lines[i].len + 1;
        total += b->lines[i].len + 1;
    }
    before += w->cx;
    Line *l = &b->lines[w->cy];
    editor_message(0, "line %d/%d (%d%%), col %d/%d, char %ld/%ld (%d%%)",
                   w->cy + 1, b->nlines, (w->cy + 1) * 100 / b->nlines,
                   cx_to_rx(l, w->cx) + 1, cx_to_rx(l, l->len) + 1, before + 1, total,
                   total ? (int)(before * 100 / total) : 0);
}

static void a_command(void) {
    char p[1024];
    if (!editor_prompt("Command: ", "", p, sizeof p) || !*p) return;
    lua_run_command(p);
}

static void a_refresh(void) { E.dirty_screen = 1; }

static void a_suspend(void) {
#ifdef _WIN32
    editor_message(0, "Suspend is not available on Windows");
#else
    term_suspend();
    if (E.opt.mouse) term_set_mouse(1);
    E.dirty_screen = 1;
#endif
}

static void a_split(void) { split_cur(1); }
static void a_vsplit(void) { split_cur(2); }
static void a_window_next(void) {
    Tab *t = cur_tab(); Window *ws[64]; int n = 0;
    collect_leaves(t->root, ws, &n, 64);
    for (int i = 0; i < n; i++) if (ws[i] == t->cur) { t->cur = ws[(i + 1) % n]; break; }
    announce(B);
}
static void a_window_prev(void) {
    Tab *t = cur_tab(); Window *ws[64]; int n = 0;
    collect_leaves(t->root, ws, &n, 64);
    for (int i = 0; i < n; i++) if (ws[i] == t->cur) { t->cur = ws[(i + n - 1) % n]; break; }
    announce(B);
}
static void a_tab_new(void) { Buffer *b = buf_new(); if (tab_new_with(b) < 0) buf_free(b); }
static void a_tab_next(void) { if (E.ntabs > 1) { E.curtab = (E.curtab + 1) % E.ntabs; announce(B); } else editor_message(0, "No more open tabs"); }
static void a_tab_prev(void) { if (E.ntabs > 1) { E.curtab = (E.curtab + E.ntabs - 1) % E.ntabs; announce(B); } else editor_message(0, "No more open tabs"); }

static void a_toggle_numbers(void) { E.opt.number = !E.opt.number; }
static void a_toggle_helpbar(void) { E.opt.helpbar = !E.opt.helpbar; }
static void a_toggle_mouse(void) { E.opt.mouse = !E.opt.mouse; term_set_mouse(E.opt.mouse); editor_message(0, "Mouse support %s", E.opt.mouse ? "enabled" : "disabled"); }
static void a_toggle_syntax(void) { E.opt.syntax = !E.opt.syntax; syntax_invalidate_all(); editor_message(0, "Syntax highlighting %s", E.opt.syntax ? "enabled" : "disabled"); }
static void a_toggle_whitespace(void) { E.opt.whitespace = !E.opt.whitespace; }
static void a_toggle_autoindent(void) { E.opt.autoindent = !E.opt.autoindent; editor_message(0, "Auto indent %s", E.opt.autoindent ? "enabled" : "disabled"); }

static void a_matching_bracket(void) {
    Window *w = W; Buffer *b = B;
    Line *l = &b->lines[w->cy];
    if (w->cx >= l->len) { editor_message(0, "Not a bracket"); return; }
    const char *open = "([{", *close = ")]}";
    char c = l->s[w->cx];
    const char *p;
    int dir; char want, self;
    if ((p = strchr(open, c)) && c) { dir = 1; want = close[p - open]; self = c; }
    else if ((p = strchr(close, c)) && c) { dir = -1; want = open[p - close]; self = c; }
    else { editor_message(0, "Not a bracket"); return; }
    int depth = 0, y = w->cy, x = w->cx;
    for (;;) {
        Line *ll = &b->lines[y];
        if (x >= 0 && x < ll->len) {
            if (ll->s[x] == self) depth++;
            else if (ll->s[x] == want) { if (--depth == 0) { editor_set_cursor(w, y, x); return; } }
        }
        x += dir;
        if (x < 0) { if (--y < 0) break; x = b->lines[y].len - 1; }
        else if (x >= ll->len) { if (++y >= b->nlines) break; x = 0; }
    }
    editor_message(0, "No matching bracket");
}

static void a_scroll_up(void) { Window *w = W; if (w->rowoff > 0) { w->rowoff--; if (w->cy >= w->rowoff + w->text_rows) mv_vert(-1); } }
static void a_scroll_down(void) { Window *w = W; if (w->rowoff < B->nlines - 1) { w->rowoff++; if (w->cy < w->rowoff) mv_vert(1); } }
static void a_escape(void) { Window *w = W; w->mark = 0; w->shiftsel = 0; E.hlsearch = 0; }

typedef struct { const char *name; void (*fn)(void); const char *desc; } Action;
static const Action actions[] = {
    {"left", a_left, "Go back one character"}, {"right", a_right, "Go forward one character"},
    {"up", a_up, "Go to previous line"}, {"down", a_down, "Go to next line"},
    {"home", a_home, "Go to beginning of line"}, {"end", a_end, "Go to end of line"},
    {"word_left", a_word_left, "Go back one word"}, {"word_right", a_word_right, "Go forward one word"},
    {"top", a_top, "Go to first line"}, {"bottom", a_bottom, "Go to last line"},
    {"pageup", a_pageup, "Go one screen up"}, {"pagedown", a_pagedown, "Go one screen down"},
    {"select_left", s_left, "Extend selection left"}, {"select_right", s_right, "Extend selection right"},
    {"select_up", s_up, "Extend selection up"}, {"select_down", s_down, "Extend selection down"},
    {"select_home", s_home, "Select to line start"}, {"select_end", s_end, "Select to line end"},
    {"select_word_left", s_word_left, "Select word left"}, {"select_word_right", s_word_right, "Select word right"},
    {"select_top", s_top, "Select to start of file"}, {"select_bottom", s_bottom, "Select to end of file"},
    {"select_pageup", s_pageup, "Select one screen up"}, {"select_pagedown", s_pagedown, "Select one screen down"},
    {"select_all", a_select_all, "Select everything"},
    {"newline", a_newline, "Insert a newline"}, {"backspace", a_backspace, "Delete character before cursor"},
    {"delete", a_delete, "Delete character under cursor"},
    {"delete_word_left", a_delete_word_left, "Delete word before cursor"},
    {"delete_word_right", a_delete_word_right, "Delete word after cursor"},
    {"tab", a_tab, "Insert a tab / indent selection"}, {"indent", a_indent, "Indent line(s)"},
    {"unindent", a_unindent, "Unindent line(s)"},
    {"cut", a_cut, "Cut line or selection"}, {"copy", a_copy, "Copy line or selection"},
    {"paste", a_paste, "Paste"}, {"mark", a_mark, "Set or unset the mark"},
    {"undo", a_undo, "Undo"}, {"redo", a_redo, "Redo"},
    {"save", a_save, "Save the file"}, {"saveas", a_saveas, "Write out under a name"},
    {"quit", a_quit, "Close window / exit"}, {"quit_all", a_quit_all, "Exit neonano"},
    {"open", a_open, "Open a file in a new tab"}, {"open_here", a_open_here, "Open a file in this window"},
    {"insert_file", a_insert_file, "Insert a file at the cursor"},
    {"search", a_search, "Search forward"}, {"search_back", a_search_back, "Search backward"},
    {"search_next", a_search_next, "Next match"}, {"search_prev", a_search_prev, "Previous match"},
    {"replace", a_replace, "Replace"}, {"goto_line", a_goto_line, "Go to line, column"},
    {"cursor_pos", a_cursor_pos, "Report cursor position"}, {"command", a_command, "Run a command"},
    {"refresh", a_refresh, "Redraw the screen"}, {"suspend", a_suspend, "Suspend neonano"},
    {"split", a_split, "Split window horizontally"}, {"vsplit", a_vsplit, "Split window vertically"},
    {"window_next", a_window_next, "Next window"}, {"window_prev", a_window_prev, "Previous window"},
    {"tab_new", a_tab_new, "New tab"}, {"tab_next", a_tab_next, "Next tab"}, {"tab_prev", a_tab_prev, "Previous tab"},
    {"toggle_numbers", a_toggle_numbers, "Toggle line numbers"}, {"toggle_helpbar", a_toggle_helpbar, "Toggle help lines"},
    {"toggle_mouse", a_toggle_mouse, "Toggle mouse support"}, {"toggle_syntax", a_toggle_syntax, "Toggle syntax colors"},
    {"toggle_whitespace", a_toggle_whitespace, "Toggle whitespace display"},
    {"toggle_autoindent", a_toggle_autoindent, "Toggle auto indent"},
    {"matching_bracket", a_matching_bracket, "Go to matching bracket"},
    {"scroll_up", a_scroll_up, "Scroll up one line"}, {"scroll_down", a_scroll_down, "Scroll down one line"},
    {"escape", a_escape, "Clear selection and search highlight"},
    {NULL, NULL, NULL}
};

int run_action(const char *name) {
    for (int i = 0; actions[i].name; i++)
        if (strcmp(actions[i].name, name) == 0) {
            actions[i].fn();
            if (E.ntabs > 0) win_clamp(cur_win());
            return 1;
        }
    return 0;
}

const char *action_desc(const char *name);
const char *action_desc(const char *name) {
    for (int i = 0; actions[i].name; i++) if (strcmp(actions[i].name, name) == 0) return actions[i].desc;
    return NULL;
}
int action_count(void);
int action_count(void) { int n = 0; while (actions[n].name) n++; return n; }
const char *action_name(int i);
const char *action_name(int i) { return actions[i].name; }

/* ======================= mouse ======================= */
static int drag_active = 0;

static Window *window_at(int x, int y) {
    Window *ws[64]; int n = 0;
    collect_leaves(cur_tab()->root, ws, &n, 64);
    for (int i = 0; i < n; i++) {
        Window *w = ws[i];
        if (x >= w->left && x < w->left + w->width && y >= w->top && y < w->top + w->height) return w;
    }
    return NULL;
}

static void handle_mouse(void) {
    MouseEvent *m = &g_mouse;
    if (m->y == 0 && m->press && m->button == 0 && !m->drag && E.ntabs > 1) {
        for (int t = 0; t < E.ntabs; t++)
            if (m->x >= tab_x0[t] && m->x < tab_x1[t]) { E.curtab = t; announce(B); return; }
        return;
    }
    if (m->button == 64 || m->button == 65) {
        Window *w = window_at(m->x, m->y);
        if (!w) return;
        int d = m->button == 64 ? -3 : 3;
        w->rowoff += d;
        if (w->rowoff > w->buf->nlines - 1) w->rowoff = w->buf->nlines - 1;
        if (w->rowoff < 0) w->rowoff = 0;
        if (w->cy < w->rowoff + E.opt.scrolloff) w->cy = w->rowoff + E.opt.scrolloff;
        if (w->cy >= w->rowoff + w->text_rows - E.opt.scrolloff) w->cy = w->rowoff + w->text_rows - E.opt.scrolloff - 1;
        if (w->cy >= w->buf->nlines) w->cy = w->buf->nlines - 1;
        if (w->cy < 0) w->cy = 0;
        w->cx = rx_to_cx(&w->buf->lines[w->cy], w->want_rx);
        return;
    }
    if (m->button != 0) return;
    if (!m->press) { drag_active = 0; return; }
    Window *w = m->drag && drag_active ? W : window_at(m->x, m->y);
    if (!w) return;
    if (m->y >= w->top + w->text_rows && !m->drag) { cur_tab()->cur = w; return; } /* status line */
    if (w != W) { cur_tab()->cur = w; announce(w->buf); }
    int row = m->y - w->top;
    if (row < 0) row = 0;
    if (row >= w->text_rows) row = w->text_rows - 1;
    int y = w->rowoff + row;
    if (y >= w->buf->nlines) y = w->buf->nlines - 1;
    int col = m->x - w->left - w->gutter + w->coloff;
    if (col < 0) col = 0;
    int x = rx_to_cx(&w->buf->lines[y], col);
    if (m->drag) {
        if (!w->mark) { w->mark = 1; w->shiftsel = 1; w->my = w->cy; w->mx = w->cx; }
    } else {
        w->mark = 0; w->shiftsel = 0;
        drag_active = 1;
    }
    editor_set_cursor(w, y, x);
}

/* ======================= key processing ======================= */
static void key_name(int k, char *out, size_t sz) {
    int base = KEY_BASE(k);
    char pre[16] = "";
    if (k & KM_CTRL) strcat(pre, "C-");
    if (k & KM_ALT) strcat(pre, "M-");
    if (k & KM_SHIFT) strcat(pre, "S-");
    const char *nm = NULL;
    char tmp[8];
    switch (base) {
    case 0: nm = "C-Space"; break;
    case K_TAB: nm = "Tab"; break;
    case K_ENTER: nm = "Enter"; break;
    case 10: nm = "C-j"; break;
    case K_ESC: nm = "Esc"; break;
    case K_BKSP: nm = "Bksp"; break;
    case 28: nm = "C-\\"; break;
    case 29: nm = "C-]"; break;
    case 30: nm = "C-^"; break;
    case 31: nm = "C-_"; break;
    case K_UP: nm = "Up"; break; case K_DOWN: nm = "Down"; break;
    case K_LEFT: nm = "Left"; break; case K_RIGHT: nm = "Right"; break;
    case K_HOME: nm = "Home"; break; case K_END: nm = "End"; break;
    case K_PGUP: nm = "PgUp"; break; case K_PGDN: nm = "PgDn"; break;
    case K_DEL: nm = "Del"; break; case K_INS: nm = "Ins"; break;
    case K_STAB: nm = "S-Tab"; break;
    default:
        if (base >= K_F1 && base < K_F1 + 12) { snprintf(tmp, sizeof tmp, "F%d", base - K_F1 + 1); nm = tmp; }
        else if (base >= 1 && base <= 26) { snprintf(tmp, sizeof tmp, "C-%c", 'a' + base - 1); nm = tmp; }
        else if (base >= 32 && base < 127) { tmp[0] = (char)base; tmp[1] = 0; nm = tmp; }
        else nm = "?";
    }
    snprintf(out, sz, "%s%s", pre, nm);
}

static void handle_paste(void) {
    size_t cap = 4096, n = 0;
    char *buf = malloc(cap);
    for (;;) {
        int c = term_read_key(500);
        if (c == K_PASTE_END || c == K_NONE) break;
        if (c == K_ENTER) c = '\n';
        if (c >= 0x100 && !(c & KM_ALT)) continue;
        if (c & KM_ALT) { /* ESC + byte inside paste: keep both */
            if (n + 2 >= cap) { cap *= 2; buf = realloc(buf, cap); }
            buf[n++] = 27; buf[n++] = (char)(c & 0xff);
            continue;
        }
        if (n + 1 >= cap) { cap *= 2; buf = realloc(buf, cap); }
        buf[n++] = (char)c;
    }
    if (n) {
        Window *w = W;
        if (w->mark) delete_selection(w);
        insert_text(buf, (int)n);
    }
    free(buf);
}

static void process_key(int k) {
    E.msg[0] = 0;
    cut_chain = E.last_was_cut;
    E.last_was_cut = 0;
    if (k == K_MOUSE) { E.group++; E.prev_key_insert = 0; handle_mouse(); return; }
    if (k == K_PASTE_START) { E.group++; E.prev_key_insert = 0; handle_paste(); return; }
    if (k == K_PASTE_END || k == K_NONE) return;
    /* self-insert */
    if ((k >= 32 && k < 127) || (k >= 0x80 && k < 0x100)) {
        int cont = (k & 0xC0) == 0x80; /* UTF-8 continuation byte */
        if (!E.prev_key_insert || (!cont && (k == ' '))) E.group++;
        E.prev_key_insert = 1;
        char c = (char)k;
        insert_text(&c, 1);
        return;
    }
    E.group++;
    E.prev_key_insert = 0;
    char name[64];
    key_name(k, name, sizeof name);
    if (lua_on_key(name)) return;
    if (k == K_ESC) { a_escape(); return; }
    editor_message(0, "Unbound key: %s", name);
}

/* ======================= main ======================= */
static void usage(void) {
    printf("Usage: neonano [options] [[+LINE[,COL]] file]...\n"
           "       (installed as `nn` too)\n\n"
           "Options:\n"
           "  -h, --help       Show this help\n"
           "  -v, --version    Show version\n"
           "  --clean          Don't load the user config or plugins\n"
           "  -u FILE          Use FILE as the config instead of init.lua\n"
           "  -R, --view       Open files read-only\n"
           "  --update         Download and install the latest release\n"
           "  --check-update   Only report whether a newer release exists\n\n"
#ifdef _WIN32
           "Config: %%LOCALAPPDATA%%\\neonano\\init.lua\n");
#else
           "Config: $XDG_CONFIG_HOME/neonano/init.lua (default ~/.config/neonano/init.lua)\n");
#endif
}

static void on_fatal(int sig) {
    term_restore();
    signal(sig, SIG_DFL);
    raise(sig);
}

extern char *g_user_config;
char *g_user_config = NULL;

int nn_main(int argc, char **argv);
int nn_main(int argc, char **argv) {
    setlocale(LC_ALL, "");
    memset(&E, 0, sizeof E);
    E.opt.tabsize = 4; E.opt.expandtab = 0; E.opt.number = 0; E.opt.mouse = 1;
    E.opt.autoindent = 1; E.opt.helpbar = 1; E.opt.syntax = 1; E.opt.scrolloff = 2;
    E.opt.finalnewline = 1; E.opt.smartindent = 1;
    hl_defaults();
    g_loop = uv_default_loop();
    nn_config_dir(E.config_dir, sizeof E.config_dir);

    char *files[256]; int lines[256], cols[256], nfiles = 0;
    int readonly = 0, pend_line = 0, pend_col = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        if (!strcmp(a, "-v") || !strcmp(a, "--version")) { printf("neonano %s (%s, libuv %s, %s)\n", NN_VERSION, LUA_RELEASE, uv_version_string(), nn_os_name()); return 0; }
        if (!strcmp(a, "--clean")) { E.clean = 1; continue; }
        if (!strcmp(a, "--update") || !strcmp(a, "--check-update")) {
            E.cli = 1;
            lua_setup();
            int rc = lua_run_cli(!strcmp(a, "--update") ? "update" : "check");
            lua_shutdown();
            return rc;
        }
        if (!strcmp(a, "-R") || !strcmp(a, "--view")) { readonly = 1; continue; }
        if (!strcmp(a, "-u") && i + 1 < argc) { g_user_config = argv[++i]; continue; }
        if (a[0] == '+' && a[1]) { pend_line = 0; pend_col = 0; sscanf(a + 1, "%d,%d", &pend_line, &pend_col); continue; }
        if (nfiles < 256) { files[nfiles] = a; lines[nfiles] = pend_line; cols[nfiles] = pend_col; nfiles++; }
        pend_line = pend_col = 0;
    }

    lua_setup();
    lua_load_config();

    term_init();
    E.term_ready = 1;
    signal(SIGSEGV, on_fatal);
    signal(SIGABRT, on_fatal);
    signal(SIGTERM, on_fatal);
#ifdef SIGHUP
    signal(SIGHUP, on_fatal);
#endif
    term_get_size(&E.rows, &E.cols);
    if (E.opt.mouse) term_set_mouse(1);

    if (nfiles == 0) {
        Buffer *b = buf_new();
        tab_new_with(b);
        announce(b);
    } else {
        for (int i = 0; i < nfiles; i++) {
            Buffer *b = buf_open(files[i]);
            if (readonly) b->readonly = 1;
            tab_new_with(b);
            if (lines[i]) {
                Window *w = cur_win();
                w->cy = lines[i] > 0 ? lines[i] - 1 : b->nlines + lines[i];
                win_clamp(w);
                w->cx = cols[i] > 0 ? rx_to_cx(&b->lines[w->cy], cols[i] - 1) : 0;
                set_want(w);
            }
            announce(b);
        }
        E.curtab = 0;
    }
    lua_fire("Start", cur_buf()->id);

    while (!E.quit) {
        int k = editor_get_key();
        process_key(k);
        if (E.ntabs > 0 && !E.quit) win_clamp(cur_win());
    }
    lua_fire("Quit", 0);
    events_process();
    jobs_shutdown();
    term_restore();
    uv_run(g_loop, UV_RUN_NOWAIT);   /* flush pending writes to language servers */
    lua_shutdown();
    return 0;
}

void editor_show_buffer(Buffer *b);
void editor_show_buffer(Buffer *b) {
    attach(cur_win(), b);
    announce(b);
}
