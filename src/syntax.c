/* Syntax highlighting. Languages are defined from Lua (runtime/syntax.lua). */
#include "nn.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

Syntax *g_syn = NULL;
int g_nsyn = 0;

int syntax_find(const char *name) {
    for (int i = 0; i < g_nsyn; i++) if (strcmp(g_syn[i].name, name) == 0) return i;
    return -1;
}

static void free_list(char **l, int n) { for (int i = 0; i < n; i++) free(l[i]); free(l); }

void syntax_free(Syntax *s) {
    free_list(s->exts, s->nexts); free_list(s->files, s->nfiles);
    free_list(s->shebang, s->nshebang); free_list(s->kw, s->nkw);
    free_list(s->types, s->ntypes); free_list(s->consts, s->nconsts);
    free_list(s->mls, s->nmls);
    free(s->lc); free(s->bc_start); free(s->bc_end); free(s->strdelims);
    memset(s, 0, sizeof *s);
}

void syntax_invalidate_all(void) {
    for (Buffer *b = E.buffers; b; b = b->next) b->hl_valid = 0;
}

static int is_word(int c) { return isalnum(c) || c == '_' || c >= 0x80; }

static int in_list(char **l, int n, const char *s, int len) {
    for (int i = 0; i < n; i++)
        if ((int)strlen(l[i]) == len && memcmp(l[i], s, (size_t)len) == 0) return 1;
    return 0;
}

static int starts(const char *s, int len, int i, const char *p) {
    if (!p || !*p) return 0;
    int pl = (int)strlen(p);
    return i + pl <= len && memcmp(s + i, p, (size_t)pl) == 0;
}

/* state: 0 normal, 1 block comment, 2+k inside multi-line string k */
static int highlight(Syntax *sy, Line *l, int state, unsigned char *hl) {
    const char *s = l->s;
    int len = l->len;
    memset(hl, HL_NORMAL, (size_t)len);
    int i = 0;
    int prev_sep = 1;
    /* preprocessor: whole line */
    if (state == 0 && sy->pp) {
        int j = 0;
        while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
        if (j < len && s[j] == sy->pp) {
            /* highlight directive, but let strings/comments still work after */
            int k = j + 1;
            while (k < len && isalpha((unsigned char)s[k])) k++;
            memset(hl + j, HL_PREPROC, (size_t)(k - j));
            i = k;
        }
    }
    while (i < len) {
        if (state == 1) {
            hl[i] = HL_COMMENT;
            if (starts(s, len, i, sy->bc_end)) {
                int el = (int)strlen(sy->bc_end);
                memset(hl + i, HL_COMMENT, (size_t)el);
                i += el; state = 0; prev_sep = 1;
                continue;
            }
            i++;
            continue;
        }
        if (state >= 2) {
            const char *d = sy->mls[state - 2];
            hl[i] = HL_STRING;
            if (s[i] == '\\') { if (i + 1 < len) hl[i+1] = HL_STRING; i += 2; continue; }
            if (starts(s, len, i, d)) {
                int dl = (int)strlen(d);
                memset(hl + i, HL_STRING, (size_t)dl);
                i += dl; state = 0; prev_sep = 1;
                continue;
            }
            i++;
            continue;
        }
        char c = s[i];
        if (starts(s, len, i, sy->bc_start)) {
            int bl = (int)strlen(sy->bc_start);
            memset(hl + i, HL_COMMENT, (size_t)bl);
            i += bl; state = 1;
            continue;
        }
        if (starts(s, len, i, sy->lc)) {
            memset(hl + i, HL_COMMENT, (size_t)(len - i));
            break;
        }
        int ml = -1;
        for (int k = 0; k < sy->nmls; k++) if (starts(s, len, i, sy->mls[k])) { ml = k; break; }
        if (ml >= 0) {
            int dl = (int)strlen(sy->mls[ml]);
            memset(hl + i, HL_STRING, (size_t)dl);
            i += dl; state = 2 + ml;
            continue;
        }
        if (sy->strdelims && c && strchr(sy->strdelims, c)) {
            char q = c;
            hl[i++] = HL_STRING;
            while (i < len) {
                hl[i] = HL_STRING;
                if (s[i] == '\\' && i + 1 < len) { hl[i+1] = HL_STRING; i += 2; continue; }
                if (s[i] == q) { i++; break; }
                i++;
            }
            prev_sep = 1;
            continue;
        }
        if (sy->numbers && prev_sep && (isdigit((unsigned char)c) ||
            (c == '.' && i + 1 < len && isdigit((unsigned char)s[i+1])))) {
            int j = i;
            while (j < len && (isalnum((unsigned char)s[j]) || s[j] == '.' || s[j] == '_')) j++;
            memset(hl + i, HL_NUMBER, (size_t)(j - i));
            i = j; prev_sep = 0;
            continue;
        }
        if (prev_sep && is_word((unsigned char)c)) {
            int j = i;
            while (j < len && is_word((unsigned char)s[j])) j++;
            int wl = j - i;
            int g = HL_NORMAL;
            if (in_list(sy->kw, sy->nkw, s + i, wl)) g = HL_KEYWORD;
            else if (in_list(sy->types, sy->ntypes, s + i, wl)) g = HL_TYPE;
            else if (in_list(sy->consts, sy->nconsts, s + i, wl)) g = HL_CONSTANT;
            else if (sy->functions) {
                int k = j;
                while (k < len && s[k] == ' ') k++;
                if (k < len && s[k] == '(') g = HL_FUNCTION;
            }
            if (g != HL_NORMAL) memset(hl + i, g, (size_t)wl);
            i = j; prev_sep = 0;
            continue;
        }
        if (sy->operators && strchr("+-*/%=<>!&|^~?:", c)) hl[i] = HL_OPERATOR;
        prev_sep = !is_word((unsigned char)c);
        i++;
    }
    return state;
}

/* Fill hl for line y (length = line len). */
void syntax_line(Buffer *b, int y, unsigned char *hl) {
    Line *l = &b->lines[y];
    if (!E.opt.syntax || b->syn < 0 || b->syn >= g_nsyn) {
        memset(hl, HL_NORMAL, (size_t)l->len);
        return;
    }
    Syntax *sy = &g_syn[b->syn];
    /* bring states up to date for lines before y */
    static unsigned char *tmp = NULL; static int tmpcap = 0;
    while (b->hl_valid < y) {
        int yy = b->hl_valid;
        Line *ll = &b->lines[yy];
        if (ll->len + 1 > tmpcap) { tmpcap = ll->len + 256; tmp = realloc(tmp, (size_t)tmpcap); }
        int st = yy > 0 ? b->lines[yy - 1].hlstate : 0;
        ll->hlstate = highlight(sy, ll, st, tmp);
        b->hl_valid = yy + 1;
    }
    int st = y > 0 ? b->lines[y - 1].hlstate : 0;
    l->hlstate = highlight(sy, l, st, hl);
    if (b->hl_valid == y) b->hl_valid = y + 1;
}
