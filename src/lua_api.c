/* The `nn` Lua API: config, plugins, keymaps, events, jobs. */
#include "nn.h"
#include <lauxlib.h>
#include <lualib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

extern uv_loop_t *g_loop;

lua_State *L = NULL;

typedef struct { const char *name; const char *data; size_t len; } Embedded;
extern const Embedded nn_runtime[];
extern char *g_user_config;
const char *action_desc(const char *name);
int action_count(void);
const char *action_name(int i);
void editor_show_buffer(Buffer *b);

/* ---------------- error handling ---------------- */
static int traceback(lua_State *l) {
    const char *msg = lua_tostring(l, 1);
    if (!msg) msg = "(error object is not a string)";
    luaL_traceback(l, l, msg, 1);
    return 1;
}

static void report_error(void) {
    const char *err = lua_tostring(L, -1);
    if (!err) err = "unknown Lua error";
    char first[400];
    snprintf(first, sizeof first, "%s", err);
    char *nl = strchr(first, '\n');
    if (nl) *nl = 0;
    editor_message(1, "Lua: %s", first);
    if (!E.term_ready) fprintf(stderr, "neonano: %s\n", err);
    /* append to nn._log */
    lua_getglobal(L, "nn");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "_log");
        if (lua_istable(L, -1)) {
            lua_Integer n = (lua_Integer)luaL_len(L, -1);
            lua_pushvalue(L, -3);
            lua_rawseti(L, -2, n + 1);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 2);
}

/* call function on stack top-nargs-1 with nargs; returns 1 on success, leaves nres results */
static int pcall(int nargs, int nres) {
    int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, traceback);
    lua_insert(L, base);
    int r = lua_pcall(L, nargs, nres, base);
    lua_remove(L, base);
    if (r != LUA_OK) { report_error(); return 0; }
    return 1;
}

static int get_nn_fn(const char *name) {
    lua_getglobal(L, "nn");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return 0; }
    lua_getfield(L, -1, name);
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return 0; }
    return 1;
}

int lua_on_key(const char *name) {
    if (!get_nn_fn("_on_key")) return 0;
    lua_pushstring(L, name);
    if (!pcall(1, 1)) return 1;
    int r = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return r;
}

void lua_fire(const char *event, int bufid) {
    if (!L || !get_nn_fn("_fire")) return;
    lua_pushstring(L, event);
    lua_pushinteger(L, bufid);
    pcall(2, 0);
}

void lua_run_command(const char *line) {
    if (!get_nn_fn("_run_command")) return;
    lua_pushstring(L, line);
    pcall(1, 0);
}

void lua_call_ref(int ref, const char *data, size_t len, int has_data) {
    if (!ref) return;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    if (has_data) { lua_pushlstring(L, data, len); pcall(1, 0); }
    else pcall(0, 0);
}

void lua_call_ref_int(int ref, int v) {
    if (!ref) return;
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    lua_pushinteger(L, v);
    pcall(1, 0);
}

void lua_unref(int ref) { if (ref && L) luaL_unref(L, LUA_REGISTRYINDEX, ref); }

static int ref_opt_fn(lua_State *l, int tidx, const char *field) {
    lua_getfield(l, tidx, field);
    if (lua_isfunction(l, -1)) return luaL_ref(l, LUA_REGISTRYINDEX);
    lua_pop(l, 1);
    return 0;
}

/* ---------------- helpers ---------------- */
static Buffer *arg_buf(lua_State *l, int idx) {
    if (lua_isnoneornil(l, idx) || lua_tointeger(l, idx) == 0) return cur_buf();
    Buffer *b = buf_by_id((int)luaL_checkinteger(l, idx));
    if (!b) luaL_error(l, "invalid buffer id %d", (int)lua_tointeger(l, idx));
    return b;
}

static void clamp_all_windows(void) {
    for (int t = 0; t < E.ntabs; t++) {
        /* walk tree iteratively */
        Node *stack[64]; int sp = 0;
        stack[sp++] = E.tabs[t].root;
        while (sp) {
            Node *n = stack[--sp];
            if (n->kind == 0) win_clamp(n->w);
            else { if (sp < 62) { stack[sp++] = n->a; stack[sp++] = n->b; } }
        }
    }
}

/* ---------------- API: actions & buffers ---------------- */
static int l_action(lua_State *l) {
    lua_pushboolean(l, run_action(luaL_checkstring(l, 1)));
    return 1;
}

static int l_actions(lua_State *l) {
    int n = action_count();
    lua_createtable(l, n, 0);
    for (int i = 0; i < n; i++) {
        lua_createtable(l, 0, 2);
        lua_pushstring(l, action_name(i)); lua_setfield(l, -2, "name");
        lua_pushstring(l, action_desc(action_name(i))); lua_setfield(l, -2, "desc");
        lua_rawseti(l, -2, i + 1);
    }
    return 1;
}

static int l_buf(lua_State *l) { lua_pushinteger(l, cur_buf()->id); return 1; }

static int l_buffers(lua_State *l) {
    lua_newtable(l);
    int i = 1;
    for (Buffer *b = E.buffers; b; b = b->next) { lua_pushinteger(l, b->id); lua_rawseti(l, -2, i++); }
    return 1;
}

static int l_line_count(lua_State *l) { lua_pushinteger(l, arg_buf(l, 1)->nlines); return 1; }

static int l_get_lines(lua_State *l) {
    Buffer *b = arg_buf(l, 1);
    lua_Integer s = luaL_optinteger(l, 2, 1), e = luaL_optinteger(l, 3, -1);
    if (s < 0) s = b->nlines + s + 1;
    if (e < 0) e = b->nlines + e + 1;
    if (s < 1) s = 1;
    if (e > b->nlines) e = b->nlines;
    lua_newtable(l);
    int k = 1;
    for (lua_Integer i = s; i <= e; i++) {
        lua_pushlstring(l, b->lines[i - 1].s, (size_t)b->lines[i - 1].len);
        lua_rawseti(l, -2, k++);
    }
    return 1;
}

static int l_get_line(lua_State *l) {
    Buffer *b = arg_buf(l, 1);
    lua_Integer n = luaL_checkinteger(l, 2);
    if (n < 1 || n > b->nlines) return 0;
    lua_pushlstring(l, b->lines[n - 1].s, (size_t)b->lines[n - 1].len);
    return 1;
}

static int l_get_text(lua_State *l) {
    Buffer *b = arg_buf(l, 1);
    luaL_Buffer lb;
    luaL_buffinit(l, &lb);
    for (int i = 0; i < b->nlines; i++) {
        luaL_addlstring(&lb, b->lines[i].s, (size_t)b->lines[i].len);
        if (i < b->nlines - 1 || E.opt.finalnewline) luaL_addchar(&lb, '\n');
    }
    luaL_pushresult(&lb);
    return 1;
}

static int l_set_lines(lua_State *l) {
    Buffer *b = arg_buf(l, 1);
    int s = (int)luaL_checkinteger(l, 2);
    int e = (int)luaL_checkinteger(l, 3);
    luaL_checktype(l, 4, LUA_TTABLE);
    int N = b->nlines;
    if (s < 0) s = N + s + 1;   /* negative indices count from the end, like get_lines */
    if (e < 0) e = N + e + 1;
    if (s < 1) s = 1;
    if (s > N + 1) s = N + 1;
    if (e > N) e = N;
    if (e < s - 1) e = s - 1;
    int s0 = s - 1, cnt = e - s + 1;
    int removed_all = (cnt == N);
    E.group++;
    if (cnt > 0) {
        if (s0 + cnt < N) free(buf_delete(b, s0, 0, s0 + cnt, 0, 1, NULL));
        else if (s0 > 0) free(buf_delete(b, s0 - 1, b->lines[s0 - 1].len, N - 1, b->lines[N - 1].len, 1, NULL));
        else free(buf_delete(b, 0, 0, N - 1, b->lines[N - 1].len, 1, NULL));
    }
    int nl = (int)luaL_len(l, 4);
    if (nl > 0) {
        luaL_Buffer lb;
        luaL_buffinit(l, &lb);
        int N2 = b->nlines;
        int mode = removed_all ? 0 : (s0 < N2 ? 1 : 2);
        if (mode == 2) luaL_addchar(&lb, '\n');
        for (int i = 1; i <= nl; i++) {
            lua_rawgeti(l, 4, i);
            size_t len; const char *str = luaL_checklstring(l, -1, &len);
            lua_pop(l, 1);
            luaL_addlstring(&lb, str, len);
            if (i < nl) luaL_addchar(&lb, '\n');
        }
        if (mode == 1) luaL_addchar(&lb, '\n');
        luaL_pushresult(&lb);
        size_t tl; const char *t = lua_tolstring(l, -1, &tl);
        if (mode == 2) buf_insert(b, N2 - 1, b->lines[N2 - 1].len, t, (int)tl, 1, NULL, NULL);
        else buf_insert(b, mode == 0 ? 0 : s0, 0, t, (int)tl, 1, NULL, NULL);
        lua_pop(l, 1);
    }
    E.group++;
    clamp_all_windows();
    return 0;
}

static int l_insert(lua_State *l) {
    size_t n; const char *t = luaL_checklstring(l, 1, &n);
    Window *w = cur_win();
    int ey, ex;
    buf_insert(w->buf, w->cy, w->cx, t, (int)n, 1, &ey, &ex);
    editor_set_cursor(w, ey, ex);
    return 0;
}

static int l_cursor(lua_State *l) {
    Window *w = cur_win();
    lua_pushinteger(l, w->cy + 1);
    lua_pushinteger(l, w->cx);
    return 2;
}

static int l_set_cursor(lua_State *l) {
    Window *w = cur_win();
    int y = (int)luaL_checkinteger(l, 1) - 1;
    int x = (int)luaL_optinteger(l, 2, 0);
    w->mark = 0;
    editor_set_cursor(w, y, x);
    return 0;
}

static int l_path(lua_State *l) {
    Buffer *b = arg_buf(l, 1);
    if (!b->path) return 0;
    char real[4096];
    lua_pushstring(l, nn_realpath(b->path, real, sizeof real) ? real : b->path);
    return 1;
}

static int l_filetype(lua_State *l) { lua_pushstring(l, arg_buf(l, 1)->ft); return 1; }

static int l_set_filetype(lua_State *l) {
    Buffer *b = arg_buf(l, 1);
    const char *ft = luaL_checkstring(l, 2);
    snprintf(b->ft, sizeof b->ft, "%s", ft);
    b->syn = syntax_find(ft);
    b->hl_valid = 0;
    return 0;
}

static int l_version(lua_State *l) { lua_pushinteger(l, arg_buf(l, 1)->version); return 1; }
static int l_modified(lua_State *l) { lua_pushboolean(l, buf_modified(arg_buf(l, 1))); return 1; }

static int l_selection(lua_State *l) {
    Window *w = cur_win();
    if (!w->mark) return 0;
    int ay = w->my, ax = w->mx, by = w->cy, bx = w->cx;
    if (ay > by || (ay == by && ax > bx)) { int t = ay; ay = by; by = t; t = ax; ax = bx; bx = t; }
    int n; char *t = buf_get_range(w->buf, ay, ax, by, bx, &n);
    lua_pushlstring(l, t, (size_t)n);
    free(t);
    lua_pushinteger(l, ay + 1); lua_pushinteger(l, ax);
    lua_pushinteger(l, by + 1); lua_pushinteger(l, bx);
    return 5;
}

static int l_set_diagnostics(lua_State *l) {
    Buffer *b = arg_buf(l, 1);
    luaL_checktype(l, 2, LUA_TTABLE);
    int n = (int)luaL_len(l, 2);
    Diag *d = n ? calloc((size_t)n, sizeof(Diag)) : NULL;
    int k = 0;
    for (int i = 1; i <= n; i++) {
        lua_rawgeti(l, 2, i);
        if (lua_istable(l, -1)) {
            Diag *g = &d[k++];
            lua_getfield(l, -1, "line"); g->line = (int)lua_tointeger(l, -1); lua_pop(l, 1);
            lua_getfield(l, -1, "col"); g->col = (int)lua_tointeger(l, -1); lua_pop(l, 1);
            lua_getfield(l, -1, "end_line"); g->end_line = lua_isnil(l, -1) ? g->line : (int)lua_tointeger(l, -1); lua_pop(l, 1);
            lua_getfield(l, -1, "end_col"); g->end_col = lua_isnil(l, -1) ? g->col + 1 : (int)lua_tointeger(l, -1); lua_pop(l, 1);
            lua_getfield(l, -1, "severity"); g->severity = lua_isnil(l, -1) ? 1 : (int)lua_tointeger(l, -1); lua_pop(l, 1);
            if (g->severity < 1) g->severity = 1;
            if (g->severity > 4) g->severity = 4;
            lua_getfield(l, -1, "message"); g->msg = strdup(lua_isstring(l, -1) ? lua_tostring(l, -1) : ""); lua_pop(l, 1);
        }
        lua_pop(l, 1);
    }
    buf_set_diags(b, d, k);
    return 0;
}


static int l_set_text(lua_State *l) {
    Buffer *b = arg_buf(l, 1);
    int sl = (int)luaL_checkinteger(l, 2), sc = (int)luaL_checkinteger(l, 3);
    int el = (int)luaL_checkinteger(l, 4), ec = (int)luaL_checkinteger(l, 5);
    size_t n; const char *t = luaL_checklstring(l, 6, &n);
    if (sl < 0) sl = 0;
    if (sl >= b->nlines) sl = b->nlines - 1;
    if (el >= b->nlines) { el = b->nlines - 1; ec = b->lines[el].len; }
    if (el < sl || (el == sl && ec < sc)) { el = sl; ec = sc; }
    if (sc > b->lines[sl].len) sc = b->lines[sl].len;
    if (ec > b->lines[el].len) ec = b->lines[el].len;
    if (sc < 0) sc = 0;
    if (ec < 0) ec = 0;
    free(buf_delete(b, sl, sc, el, ec, 1, NULL));
    int ey = sl, ex = sc;
    if (n) buf_insert(b, sl, sc, t, (int)n, 1, &ey, &ex);
    clamp_all_windows();
    lua_pushinteger(l, ey);
    lua_pushinteger(l, ex);
    return 2;
}

static int l_undo_group(lua_State *l) { (void)l; E.group++; return 0; }

static int cmpstr(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* nn.readdir(path) -> sorted names (directories end with "/"), or nil */
static int l_readdir(lua_State *l) {
    char **names = NULL;
    int n = nn_scandir(luaL_checkstring(l, 1), &names);
    if (n < 0) return 0;
    if (n) qsort(names, (size_t)n, sizeof(char *), cmpstr);
    lua_createtable(l, n, 0);
    for (int i = 0; i < n; i++) { lua_pushstring(l, names[i]); lua_rawseti(l, -2, i + 1); free(names[i]); }
    free(names);
    return 1;
}

static int l_exepath(lua_State *l) {
    char buf[4096];
    size_t n = sizeof buf;
    if (uv_exepath(buf, &n) != 0) return 0;
    lua_pushlstring(l, buf, n);
    return 1;
}

static int l_arch(lua_State *l) {
    uv_utsname_t u;
    if (uv_os_uname(&u) != 0) return 0;
    lua_pushstring(l, u.machine);
    return 1;
}

static int l_tmpdir(lua_State *l) {
    char buf[4096];
    size_t n = sizeof buf;
    if (uv_os_tmpdir(buf, &n) != 0) return 0;
    lua_pushlstring(l, buf, n);
    return 1;
}

static int l_chmod(lua_State *l) { nn_chmod(luaL_checkstring(l, 1), (int)luaL_checkinteger(l, 2)); return 0; }

static int l_spawn_detached(lua_State *l) {
    luaL_checktype(l, 1, LUA_TTABLE);
    int n = (int)luaL_len(l, 1);
    if (n < 1) return luaL_error(l, "spawn_detached: empty command");
    char **argv = calloc((size_t)n + 1, sizeof(char *));
    for (int i = 0; i < n; i++) { lua_rawgeti(l, 1, i + 1); argv[i] = strdup(luaL_checkstring(l, -1)); lua_pop(l, 1); }
    int pid = job_spawn_detached(argv, luaL_optstring(l, 2, NULL));
    for (int i = 0; i < n; i++) free(argv[i]);
    free(argv);
    if (pid < 0) { lua_pushnil(l); lua_pushstring(l, job_last_error()); return 2; }
    lua_pushinteger(l, pid);
    return 1;
}

static int l_mkdirp(lua_State *l) { lua_pushboolean(l, nn_mkdirp(luaL_checkstring(l, 1)) == 0); return 1; }

static int l_realpath(lua_State *l) {
    char out[4096];
    if (!nn_realpath(luaL_checkstring(l, 1), out, sizeof out)) return 0;
    lua_pushstring(l, out);
    return 1;
}

static int l_stat(lua_State *l) {
    int r = nn_stat(luaL_checkstring(l, 1), NULL);
    if (r < 0) return 0;
    lua_pushstring(l, r == 1 ? "directory" : "file");
    return 1;
}

static int l_load(lua_State *l) {
    Buffer *b = buf_open(luaL_checkstring(l, 1));
    lua_pushinteger(l, b->id);
    return 1;
}

/* ---------------- API: UI ---------------- */
static int l_open(lua_State *l) {
    int id = editor_open(luaL_checkstring(l, 1), luaL_optstring(l, 2, "edit"));
    if (id < 0) return 0;
    lua_pushinteger(l, id);
    return 1;
}

static int l_show_buffer(lua_State *l) { editor_show_buffer(arg_buf(l, 1)); return 0; }

static int l_message(lua_State *l) {
    editor_message(lua_toboolean(l, 2), "%s", luaL_checkstring(l, 1));
    return 0;
}

static int l_prompt(lua_State *l) {
    char out[1024];
    if (editor_prompt(luaL_checkstring(l, 1), luaL_optstring(l, 2, ""), out, sizeof out)) {
        lua_pushstring(l, out);
        return 1;
    }
    return 0;
}

static int l_confirm(lua_State *l) {
    char m[300];
    snprintf(m, sizeof m, "%s (Y/N) ", luaL_checkstring(l, 1));
    lua_pushboolean(l, editor_ask(m, "yn") == 'y');
    return 1;
}

static char **table_strings(lua_State *l, int idx, int *n) {
    if (lua_isstring(l, idx)) {
        /* split a string on newlines */
        size_t len; const char *s = lua_tolstring(l, idx, &len);
        int cnt = 1;
        for (size_t i = 0; i < len; i++) if (s[i] == '\n') cnt++;
        char **out = calloc((size_t)cnt, sizeof(char *));
        int k = 0; size_t st = 0;
        for (size_t i = 0; i <= len; i++)
            if (i == len || s[i] == '\n') { out[k++] = nn_strndup(s + st, i - st); st = i + 1; }
        *n = k;
        return out;
    }
    luaL_checktype(l, idx, LUA_TTABLE);
    int cnt = (int)luaL_len(l, idx);
    char **out = calloc((size_t)(cnt ? cnt : 1), sizeof(char *));
    for (int i = 0; i < cnt; i++) {
        lua_rawgeti(l, idx, i + 1);
        const char *s = luaL_tolstring(l, -1, NULL);
        out[i] = strdup(s);
        lua_pop(l, 2);
    }
    *n = cnt;
    return out;
}

static int l_menu(lua_State *l) {
    int n; char **items = table_strings(l, 1, &n);
    int r = editor_menu(items, n, luaL_optstring(l, 2, ""), 0);
    for (int i = 0; i < n; i++) free(items[i]);
    free(items);
    if (r < 0) return 0;
    lua_pushinteger(l, r + 1);
    return 1;
}

static int l_popup(lua_State *l) {
    int n; char **items = table_strings(l, 1, &n);
    editor_menu(items, n, luaL_optstring(l, 2, ""), 1);
    for (int i = 0; i < n; i++) free(items[i]);
    free(items);
    return 0;
}

static int l_screen(lua_State *l) { lua_pushinteger(l, E.rows); lua_pushinteger(l, E.cols); return 2; }
static int l_redraw(lua_State *l) { (void)l; E.dirty_screen = 1; return 0; }
static int l_quit(lua_State *l) { editor_quit_all(lua_toboolean(l, 1)); return 0; }

static int l_helpbar(lua_State *l) {
    luaL_checktype(l, 1, LUA_TTABLE);
    int n = (int)luaL_len(l, 1);
    if (n > 32) n = 32;
    E.helpbar_n = 0;
    for (int i = 1; i <= n; i++) {
        lua_rawgeti(l, 1, i);
        if (lua_istable(l, -1)) {
            lua_rawgeti(l, -1, 1); lua_rawgeti(l, -2, 2);
            snprintf(E.helpbar_keys[E.helpbar_n], 16, "%s", lua_tostring(l, -2) ? lua_tostring(l, -2) : "");
            snprintf(E.helpbar_text[E.helpbar_n], 32, "%s", lua_tostring(l, -1) ? lua_tostring(l, -1) : "");
            E.helpbar_n++;
            lua_pop(l, 2);
        }
        lua_pop(l, 1);
    }
    return 0;
}

/* ---------------- options ---------------- */
typedef struct { const char *name; int *ptr; int is_bool; } OptDef;
static OptDef optdefs[] = {
    {"tabsize", &E.opt.tabsize, 0}, {"expandtab", &E.opt.expandtab, 1},
    {"number", &E.opt.number, 1}, {"mouse", &E.opt.mouse, 1},
    {"autoindent", &E.opt.autoindent, 1}, {"helpbar", &E.opt.helpbar, 1},
    {"syntax", &E.opt.syntax, 1}, {"whitespace", &E.opt.whitespace, 1},
    {"ignorecase", &E.opt.ignorecase, 1}, {"scrolloff", &E.opt.scrolloff, 0},
    {"cursorline", &E.opt.cursorline, 1}, {"osc52", &E.opt.osc52, 1},
    {"trimtrailing", &E.opt.trimtrailing, 1}, {"finalnewline", &E.opt.finalnewline, 1},
    {"smartindent", &E.opt.smartindent, 1},
    {NULL, NULL, 0}
};

static int l_get_opt(lua_State *l) {
    const char *name = luaL_checkstring(l, 1);
    for (int i = 0; optdefs[i].name; i++)
        if (!strcmp(optdefs[i].name, name)) {
            if (optdefs[i].is_bool) lua_pushboolean(l, *optdefs[i].ptr);
            else lua_pushinteger(l, *optdefs[i].ptr);
            return 1;
        }
    return 0;
}

static int l_set_opt(lua_State *l) {
    const char *name = luaL_checkstring(l, 1);
    for (int i = 0; optdefs[i].name; i++)
        if (!strcmp(optdefs[i].name, name)) {
            int v;
            if (optdefs[i].is_bool) {
                if (lua_isstring(l, 2) && !lua_isnumber(l, 2)) {
                    const char *s = lua_tostring(l, 2);
                    v = !(strcmp(s, "false") == 0 || strcmp(s, "off") == 0 || strcmp(s, "no") == 0 || strcmp(s, "0") == 0);
                } else if (lua_isnumber(l, 2)) v = lua_tointeger(l, 2) != 0;
                else v = lua_toboolean(l, 2);
            } else {
                v = (int)luaL_checknumber(l, 2);
                if (!strcmp(name, "tabsize") && (v < 1 || v > 32)) return luaL_error(l, "tabsize must be 1..32");
                if (v < 0) v = 0;
            }
            int old = *optdefs[i].ptr;
            *optdefs[i].ptr = v;
            if (!strcmp(name, "mouse") && E.term_ready && old != v) term_set_mouse(v);
            if (!strcmp(name, "syntax")) syntax_invalidate_all();
            lua_pushboolean(l, 1);
            return 1;
        }
    lua_pushboolean(l, 0);
    return 1;
}

static int l_opt_names(lua_State *l) {
    lua_newtable(l);
    for (int i = 0; optdefs[i].name; i++) { lua_pushstring(l, optdefs[i].name); lua_rawseti(l, -2, i + 1); }
    return 1;
}

/* ---------------- highlights ---------------- */
static const char *color_names[] = { "black", "red", "green", "yellow", "blue", "magenta", "cyan", "white" };

static int parse_color(lua_State *l, int idx, char *out, size_t sz, int fg) {
    if (lua_isnil(l, idx)) return 0;
    if (lua_isnumber(l, idx)) {
        snprintf(out, sz, ";%d;5;%d", fg ? 38 : 48, (int)lua_tointeger(l, idx));
        return 1;
    }
    const char *s = lua_tostring(l, idx);
    if (!s) return 0;
    if (s[0] == '#' && strlen(s) == 7) {
        unsigned r, g, b;
        if (sscanf(s + 1, "%2x%2x%2x", &r, &g, &b) == 3) { snprintf(out, sz, ";%d;2;%u;%u;%u", fg ? 38 : 48, r, g, b); return 1; }
    }
    int bright = 0;
    if (!strncmp(s, "bright", 6)) { bright = 1; s += 6; }
    if (!strcmp(s, "gray") || !strcmp(s, "grey")) { snprintf(out, sz, ";%d", fg ? 90 : 100); return 1; }
    for (int i = 0; i < 8; i++)
        if (!strcmp(s, color_names[i])) {
            snprintf(out, sz, ";%d", (fg ? (bright ? 90 : 30) : (bright ? 100 : 40)) + i);
            return 1;
        }
    if (!strcmp(s, "default") || !strcmp(s, "none")) { snprintf(out, sz, ";%d", fg ? 39 : 49); return 1; }
    return 0;
}

static int l_hl(lua_State *l) {
    const char *g = luaL_checkstring(l, 1);
    int idx = -1;
    for (int i = 0; i < HL_COUNT; i++) if (!strcmp(hl_names[i], g)) { idx = i; break; }
    if (idx < 0) return luaL_error(l, "unknown highlight group '%s'", g);
    if (lua_isstring(l, 2)) { /* raw SGR params e.g. "1;31" */
        snprintf(hl_sgr[idx], 64, "\x1b[0;%sm", lua_tostring(l, 2));
        return 0;
    }
    luaL_checktype(l, 2, LUA_TTABLE);
    char sgr[64] = "\x1b[0", part[32];
    lua_getfield(l, 2, "fg");
    if (parse_color(l, -1, part, sizeof part, 1)) strncat(sgr, part, sizeof sgr - strlen(sgr) - 1);
    lua_pop(l, 1);
    lua_getfield(l, 2, "bg");
    if (parse_color(l, -1, part, sizeof part, 0)) strncat(sgr, part, sizeof sgr - strlen(sgr) - 1);
    lua_pop(l, 1);
    const char *attrs[] = { "bold", "1", "dim", "2", "italic", "3", "underline", "4", "reverse", "7", NULL };
    for (int i = 0; attrs[i]; i += 2) {
        lua_getfield(l, 2, attrs[i]);
        if (lua_toboolean(l, -1)) { strncat(sgr, ";", sizeof sgr - strlen(sgr) - 1); strncat(sgr, attrs[i+1], sizeof sgr - strlen(sgr) - 1); }
        lua_pop(l, 1);
    }
    strncat(sgr, "m", sizeof sgr - strlen(sgr) - 1);
    snprintf(hl_sgr[idx], 64, "%s", sgr);
    E.dirty_screen = 1;
    return 0;
}

/* ---------------- syntax definitions ---------------- */
static char **str_list(lua_State *l, int tidx, const char *field, int *n) {
    *n = 0;
    lua_getfield(l, tidx, field);
    if (!lua_istable(l, -1)) { lua_pop(l, 1); return NULL; }
    int cnt = (int)luaL_len(l, -1);
    char **out = calloc((size_t)(cnt ? cnt : 1), sizeof(char *));
    for (int i = 1; i <= cnt; i++) {
        lua_rawgeti(l, -1, i);
        if (lua_isstring(l, -1)) out[(*n)++] = strdup(lua_tostring(l, -1));
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    return out;
}

static char *str_field(lua_State *l, int tidx, const char *field) {
    lua_getfield(l, tidx, field);
    char *r = lua_isstring(l, -1) ? strdup(lua_tostring(l, -1)) : NULL;
    lua_pop(l, 1);
    return r;
}

static int bool_field(lua_State *l, int tidx, const char *field, int def) {
    lua_getfield(l, tidx, field);
    int r = lua_isnil(l, -1) ? def : lua_toboolean(l, -1);
    lua_pop(l, 1);
    return r;
}

static int l_syntax(lua_State *l) {
    luaL_checktype(l, 1, LUA_TTABLE);
    char *name = str_field(l, 1, "name");
    if (!name) return luaL_error(l, "syntax definition needs a name");
    Syntax s;
    memset(&s, 0, sizeof s);
    snprintf(s.name, sizeof s.name, "%s", name);
    free(name);
    s.exts = str_list(l, 1, "extensions", &s.nexts);
    s.files = str_list(l, 1, "filenames", &s.nfiles);
    s.shebang = str_list(l, 1, "shebang", &s.nshebang);
    s.kw = str_list(l, 1, "keywords", &s.nkw);
    s.types = str_list(l, 1, "types", &s.ntypes);
    s.consts = str_list(l, 1, "constants", &s.nconsts);
    s.mls = str_list(l, 1, "multiline_strings", &s.nmls);
    s.lc = str_field(l, 1, "line_comment");
    lua_getfield(l, 1, "block_comment");
    if (lua_istable(l, -1)) {
        lua_rawgeti(l, -1, 1); s.bc_start = lua_isstring(l, -1) ? strdup(lua_tostring(l, -1)) : NULL; lua_pop(l, 1);
        lua_rawgeti(l, -1, 2); s.bc_end = lua_isstring(l, -1) ? strdup(lua_tostring(l, -1)) : NULL; lua_pop(l, 1);
    }
    lua_pop(l, 1);
    s.strdelims = str_field(l, 1, "strings");
    if (!s.strdelims) s.strdelims = strdup("\"'");
    char *pp = str_field(l, 1, "preprocessor");
    s.pp = pp ? pp[0] : 0;
    free(pp);
    s.numbers = bool_field(l, 1, "numbers", 1);
    s.functions = bool_field(l, 1, "functions", 1);
    s.operators = bool_field(l, 1, "operators", 0);
    int existing = syntax_find(s.name);
    if (existing >= 0) { syntax_free(&g_syn[existing]); g_syn[existing] = s; }
    else {
        g_syn = realloc(g_syn, sizeof(Syntax) * (size_t)(g_nsyn + 1));
        g_syn[g_nsyn++] = s;
    }
    for (Buffer *b = E.buffers; b; b = b->next) buf_detect_ft(b);
    return 0;
}

/* ---------------- jobs & timers ---------------- */
static int l_spawn(lua_State *l) {
    luaL_checktype(l, 1, LUA_TTABLE);
    int n = (int)luaL_len(l, 1);
    if (n < 1) return luaL_error(l, "spawn: empty command");
    char **argv = calloc((size_t)n + 1, sizeof(char *));
    for (int i = 0; i < n; i++) {
        lua_rawgeti(l, 1, i + 1);
        argv[i] = strdup(luaL_checkstring(l, -1));
        lua_pop(l, 1);
    }
    int rout = 0, rerr = 0, rexit = 0;
    char *cwd = NULL;
    if (lua_istable(l, 2)) {
        rout = ref_opt_fn(l, 2, "on_stdout");
        rerr = ref_opt_fn(l, 2, "on_stderr");
        rexit = ref_opt_fn(l, 2, "on_exit");
        cwd = str_field(l, 2, "cwd");
    }
    int id = job_spawn(argv, rout, rerr, rexit, cwd);
    for (int i = 0; i < n; i++) free(argv[i]);
    free(argv);
    free(cwd);
    if (id < 0) {
        lua_unref(rout); lua_unref(rerr); lua_unref(rexit);
        lua_pushnil(l);
        lua_rawgeti(l, 1, 1);
        lua_pushfstring(l, "cannot run '%s': %s", lua_tostring(l, -1), job_last_error());
        lua_remove(l, -2);
        return 2;
    }
    lua_pushinteger(l, id);
    return 1;
}

static int l_send(lua_State *l) {
    size_t n; const char *d = luaL_checklstring(l, 2, &n);
    lua_pushboolean(l, job_send((int)luaL_checkinteger(l, 1), d, n) == 0);
    return 1;
}
static int l_close_stdin(lua_State *l) { job_close_stdin((int)luaL_checkinteger(l, 1)); return 0; }
static int l_kill(lua_State *l) { job_kill((int)luaL_checkinteger(l, 1)); return 0; }

static int l_defer(lua_State *l) {
    int ms = (int)luaL_checkinteger(l, 1);
    luaL_checktype(l, 2, LUA_TFUNCTION);
    lua_pushvalue(l, 2);
    int ref = luaL_ref(l, LUA_REGISTRYINDEX);
    lua_pushinteger(l, timer_add(ms, ref));
    return 1;
}
static int l_cancel(lua_State *l) { timer_cancel((int)luaL_checkinteger(l, 1)); return 0; }

static int l_now(lua_State *l) { lua_pushinteger(l, now_ms()); return 1; }

/* ---------------- setup ---------------- */
static const luaL_Reg api[] = {
    {"action", l_action}, {"actions", l_actions},
    {"buf", l_buf}, {"buffers", l_buffers}, {"line_count", l_line_count},
    {"get_lines", l_get_lines}, {"get_line", l_get_line}, {"get_text", l_get_text},
    {"set_lines", l_set_lines}, {"insert", l_insert}, {"set_text", l_set_text},
    {"undo_group", l_undo_group}, {"readdir", l_readdir}, {"load", l_load},
    {"mkdirp", l_mkdirp}, {"realpath", l_realpath}, {"stat", l_stat},
    {"exepath", l_exepath}, {"arch", l_arch}, {"tmpdir", l_tmpdir}, {"chmod", l_chmod},
    {"spawn_detached", l_spawn_detached},
    {"cursor", l_cursor}, {"set_cursor", l_set_cursor},
    {"path", l_path}, {"filetype", l_filetype}, {"set_filetype", l_set_filetype},
    {"version_of", l_version}, {"modified", l_modified}, {"selection", l_selection},
    {"set_diagnostics", l_set_diagnostics},
    {"open", l_open}, {"show_buffer", l_show_buffer}, {"message", l_message},
    {"prompt", l_prompt}, {"confirm", l_confirm}, {"menu", l_menu}, {"popup", l_popup},
    {"screen", l_screen}, {"redraw", l_redraw}, {"quit", l_quit}, {"helpbar", l_helpbar},
    {"get_opt", l_get_opt}, {"set_opt", l_set_opt}, {"opt_names", l_opt_names},
    {"hl", l_hl}, {"syntax", l_syntax},
    {"spawn", l_spawn}, {"send", l_send}, {"close_stdin", l_close_stdin}, {"kill", l_kill},
    {"defer", l_defer}, {"cancel", l_cancel}, {"now", l_now},
    {NULL, NULL}
};

static int embedded_searcher(lua_State *l) {
    const char *name = luaL_checkstring(l, 1);
    for (int i = 0; nn_runtime[i].name; i++) {
        if (strcmp(nn_runtime[i].name, name) == 0) {
            char chunk[128];
            snprintf(chunk, sizeof chunk, "=[runtime %s]", name);
            if (luaL_loadbuffer(l, nn_runtime[i].data, nn_runtime[i].len, chunk) != LUA_OK)
                return lua_error(l);
            lua_pushstring(l, name);
            return 2;
        }
    }
    lua_pushfstring(l, "\n\tno embedded module '%s'", name);
    return 1;
}

void lua_setup(void) {
    L = luaL_newstate();
    luaL_openlibs(L);
    /* nn table */
    lua_newtable(L);
    luaL_setfuncs(L, api, 0);
    lua_pushstring(L, NN_VERSION); lua_setfield(L, -2, "version");
    lua_pushstring(L, E.config_dir); lua_setfield(L, -2, "config_dir");
    lua_pushstring(L, nn_os_name()); lua_setfield(L, -2, "os");
#ifdef _WIN32
    lua_pushboolean(L, 1); lua_setfield(L, -2, "is_windows");
    lua_pushstring(L, "\\"); lua_setfield(L, -2, "path_sep");
#else
    lua_pushboolean(L, 0); lua_setfield(L, -2, "is_windows");
    lua_pushstring(L, "/"); lua_setfield(L, -2, "path_sep");
#endif
    lua_newtable(L); lua_setfield(L, -2, "_log");
    lua_setglobal(L, "nn");
    /* package.path: user lua dir first; embedded searcher after preload */
    lua_getglobal(L, "package");
    lua_getfield(L, -1, "path");
    char path[2048];
    snprintf(path, sizeof path, "%s/lua/?.lua;%s/lua/?/init.lua;%s", E.config_dir, E.config_dir, lua_tostring(L, -1));
    lua_pop(L, 1);
    lua_pushstring(L, path);
    lua_setfield(L, -2, "path");
    lua_getfield(L, -1, "searchers");
    int n = (int)luaL_len(L, -1);
    for (int i = n; i >= 2; i--) { lua_rawgeti(L, -1, i); lua_rawseti(L, -2, i + 1); }
    lua_pushcfunction(L, embedded_searcher);
    lua_rawseti(L, -2, 2);
    lua_pop(L, 2);
    /* boot runtime */
    lua_getglobal(L, "require");
    lua_pushstring(L, "nn.init");
    pcall(1, 0);
}

void lua_load_config(void) {
    if (E.clean) return;
    if (!get_nn_fn("_load_user_config")) return;
    if (g_user_config) lua_pushstring(L, g_user_config); else lua_pushnil(L);
    pcall(1, 0);
}

/* Headless mode for `nn --update`: run nn.update.cli(mode) and pump the event
 * loop until it sets nn._cli_done. Returns the exit code it sets. */
int lua_run_cli(const char *mode) {
    if (!get_nn_fn("_cli")) return 1;
    lua_pushstring(L, mode);
    if (!pcall(1, 0)) return 1;
    for (;;) {
        events_process();
        lua_getglobal(L, "nn");
        lua_getfield(L, -1, "_cli_done");
        int done = lua_toboolean(L, -1);
        lua_pop(L, 2);
        if (done) break;
        uv_run(g_loop, UV_RUN_ONCE);
    }
    lua_getglobal(L, "nn");
    lua_getfield(L, -1, "_cli_status");
    int rc = (int)lua_tointeger(L, -1);
    lua_pop(L, 2);
    uv_run(g_loop, UV_RUN_NOWAIT);
    return rc;
}

void lua_shutdown(void) {
    if (L) lua_close(L);
    L = NULL;
}
