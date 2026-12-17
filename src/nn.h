/* neonano - a modern, extensible take on nano.
 * Shared definitions. */
#ifndef NN_H
#define NN_H

#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include <stddef.h>
#include <lua.h>

#define NN_VERSION "0.3.0"

/* ---------- keys ---------- */
enum {
    K_NUL = 0, K_TAB = 9, K_ENTER = 13, K_ESC = 27, K_BKSP = 127,
    K_UP = 0x1000, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END,
    K_PGUP, K_PGDN, K_DEL, K_INS, K_STAB,
    K_F1 = 0x1020, /* .. K_F1+11 */
    K_MOUSE = 0x1100, K_PASTE_START, K_PASTE_END, K_NONE
};
#define KM_ALT   0x10000
#define KM_CTRL  0x20000
#define KM_SHIFT 0x40000
#define KEY_BASE(k) ((k) & 0xFFFF)

typedef struct {
    int button;   /* 0 left 1 middle 2 right 64 wheel up 65 wheel down */
    int x, y;     /* 0-based screen coords */
    int press;    /* 1 press, 0 release */
    int drag;
} MouseEvent;
extern MouseEvent g_mouse;

/* ---------- highlight groups ---------- */
enum {
    HL_NORMAL, HL_COMMENT, HL_KEYWORD, HL_TYPE, HL_STRING, HL_NUMBER,
    HL_PREPROC, HL_FUNCTION, HL_CONSTANT, HL_OPERATOR,
    HL_SELECT, HL_MATCH, HL_LINENR, HL_LINENR_CUR, HL_STATUS, HL_STATUS_NC,
    HL_TITLE, HL_HELPKEY, HL_HELPTEXT, HL_MESSAGE, HL_ERRORMSG,
    HL_DIAG_ERROR, HL_DIAG_WARN, HL_DIAG_INFO, HL_DIAG_HINT,
    HL_TAB, HL_TABSEL, HL_POPUP, HL_POPUPSEL, HL_POPUPBORDER,
    HL_WHITESPACE, HL_SEPARATOR, HL_CURLINE,
    HL_COUNT
};
extern const char *hl_names[HL_COUNT];
extern char hl_sgr[HL_COUNT][64];

/* ---------- buffers ---------- */
typedef struct {
    char *s;
    int len, cap;
    int hlstate;          /* syntax state at END of this line */
} Line;

typedef struct {
    int line, col, end_line, end_col; /* 0-based, byte columns */
    int severity;                      /* 1 error 2 warn 3 info 4 hint */
    char *msg;
} Diag;

typedef struct {
    char op;              /* 'i' insert, 'd' delete */
    int y, x;
    char *text;
    int len;
    int group;
    int cy, cx;           /* cursor before the edit */
} UndoRec;

typedef struct Buffer {
    int id;
    Line *lines;
    int nlines, cap;
    char *path;
    char ft[32];
    int crlf;
    int version, notified_version;
    UndoRec *undo;
    int nundo, undocap, undopos, savedpos;
    int hl_valid;
    int syn;
    Diag *diags;
    int ndiags;
    int refs;
    int readonly;
    int opened;
    struct Buffer *next;
} Buffer;

/* ---------- windows / tabs ---------- */
typedef struct Window {
    Buffer *buf;
    int cx, cy, want_rx;
    int rowoff, coloff;
    int mark, mx, my, shiftsel;
    /* layout (computed) */
    int top, left, height, width;   /* full rect incl. status line */
    int text_rows, gutter;
} Window;

typedef struct Node {
    int kind;                 /* 0 leaf, 1 stacked (top/bottom), 2 side by side */
    struct Node *a, *b, *parent;
    Window *w;
} Node;

typedef struct {
    Node *root;
    Window *cur;
} Tab;

/* ---------- options ---------- */
typedef struct {
    int tabsize;
    int expandtab;
    int number;
    int mouse;
    int autoindent;
    int helpbar;
    int syntax;
    int whitespace;
    int ignorecase;
    int scrolloff;
    int cursorline;
    int osc52;
    int trimtrailing;
    int finalnewline;
    int smartindent;
} Options;

/* ---------- editor state ---------- */
#define MAX_TABS 32
typedef struct {
    int rows, cols;
    Tab tabs[MAX_TABS];
    int ntabs, curtab;
    Buffer *buffers;
    int next_buf_id;
    Options opt;
    char *clip; int cliplen;
    int last_was_cut;
    char msg[512]; int msg_is_err; int msg_age;
    char search[256];
    int group;
    int quit;
    int prev_key_insert;
    /* prompt / overlay */
    int prompt_active; char prompt_msg[256]; char prompt_buf[1024]; int prompt_cur;
    int overlay;               /* 0 none, 1 popup, 2 menu */
    char **ov_lines; int ov_n; int ov_sel; int ov_scroll; char ov_title[128];
    int ov_x, ov_y, ov_w, ov_h;
    int helpbar_n; char helpbar_keys[32][16]; char helpbar_text[32][32];
    int dirty_screen;
    int last_cy, last_cx; Buffer *last_buf;
    char config_dir[512];
    int hlsearch;
    int pending_key;
    int term_ready;
    int clean;
    int cli;              /* running without a UI (nn --update) */
} Editor;

extern Editor E;

static inline Tab *cur_tab(void) { return &E.tabs[E.curtab]; }
static inline Window *cur_win(void) { return E.tabs[E.curtab].cur; }
static inline Buffer *cur_buf(void) { return E.tabs[E.curtab].cur->buf; }

/* ---------- syntax ---------- */
typedef struct {
    char name[32];
    char **exts; int nexts;
    char **files; int nfiles;
    char **shebang; int nshebang;
    char **kw; int nkw;
    char **types; int ntypes;
    char **consts; int nconsts;
    char *lc;                 /* line comment */
    char *bc_start, *bc_end;  /* block comment */
    char **mls; int nmls;     /* multi-line string delimiters, e.g. """ */
    char *strdelims;          /* e.g. "\"'" */
    char pp;                  /* preprocessor lead char or 0 */
    int numbers, functions, operators;
} Syntax;
extern Syntax *g_syn; extern int g_nsyn;

/* ---------- term.c ---------- */
void term_init(void);
void term_restore(void);
void term_suspend(void);
void term_get_size(int *r, int *c);
int  term_read_key(int timeout_ms);  /* returns K_NONE on timeout */
int  term_try_key(int *key);
int  term_force_key(int *key);
int  term_has_partial(void);
int  term_input_pending(void);
int  term_eof(void);
size_t term_buffered(void);
void term_wait(int ms);
void term_write(const char *s, size_t n);
void term_puts(const char *s);
void term_set_mouse(int on);
extern volatile int g_resized;

/* ---------- platform.c ---------- */
int  nn_is_sep(char c);
const char *nn_basename(const char *p);
char *nn_strndup(const char *s, size_t n);
int  nn_realpath(const char *path, char *out, size_t sz);
int  nn_exists(const char *path);
int  nn_writable(const char *path);
int  nn_stat(const char *path, int *mode);
int  nn_read_file(const char *path, char **data, size_t *len, const char **err);
int  nn_write_file(const char *path, const char *data, size_t len, int mode, const char **err);
int  nn_rename(const char *from, const char *to);
void nn_unlink(const char *p);
void nn_chmod(const char *p, int mode);
int  nn_mkdirp(const char *path);
int  nn_scandir(const char *dir, char ***names);
void nn_getenv(const char *name, char *out, size_t sz);
void nn_home(char *out, size_t sz);
void nn_config_dir(char *out, size_t sz);
void nn_expand(const char *in, char *out, size_t sz);
int  nn_getpid(void);
const char *nn_os_name(void);
int  nn_wcwidth(unsigned cp);

/* ---------- utf8 helpers (buffer.c) ---------- */
int  u8_len(unsigned char c);
int  u8_next(const char *s, int len, int i);
int  u8_prev(const char *s, int i);
int  u8_width(const char *s, int len, int i, int *adv);
int  cx_to_rx(Line *l, int cx);
int  rx_to_cx(Line *l, int rx);

/* ---------- buffer.c ---------- */
Buffer *buf_new(void);
Buffer *buf_open(const char *path);   /* finds existing or loads */
void    buf_free(Buffer *b);
int     buf_save(Buffer *b, const char *path);
int     buf_modified(Buffer *b);
void    buf_insert(Buffer *b, int y, int x, const char *t, int n, int rec, int *ey, int *ex);
char   *buf_delete(Buffer *b, int y1, int x1, int y2, int x2, int rec, int *outlen);
char   *buf_get_range(Buffer *b, int y1, int x1, int y2, int x2, int *outlen);
int     buf_undo(Buffer *b, int *cy, int *cx);
int     buf_redo(Buffer *b, int *cy, int *cx);
void    buf_set_diags(Buffer *b, Diag *d, int n);
Buffer *buf_by_id(int id);
void    buf_detect_ft(Buffer *b);
void    line_ensure(Line *l, int need);

/* ---------- syntax.c ---------- */
void syntax_line(Buffer *b, int y, unsigned char *hl);
void syntax_invalidate_all(void);
int  syntax_find(const char *name);
void syntax_free(Syntax *s);

/* ---------- editor.c ---------- */
void editor_message(int err, const char *fmt, ...);
int  editor_get_key(void);
int  editor_prompt(const char *msg, const char *init, char *out, int outsz);
int  editor_menu(char **items, int n, const char *title, int popup);
int  editor_ask(const char *msg, const char *choices);
int  run_action(const char *name);
int  editor_open(const char *path, const char *how);
void editor_refresh(void);
void win_clamp(Window *w);
void editor_set_cursor(Window *w, int y, int x);
void editor_quit_all(int force);

/* ---------- lua_api.c ---------- */
void lua_setup(void);
void lua_load_config(void);
int  lua_on_key(const char *name);       /* 1 if handled */
void lua_fire(const char *event, int bufid);
void lua_run_command(const char *line);
void lua_call_ref(int ref, const char *data, size_t len, int has_data);
void lua_call_ref_int(int ref, int v);
void lua_unref(int ref);
void lua_shutdown(void);
int  lua_run_cli(const char *mode);
extern lua_State *L;

/* ---------- jobs.c ---------- */
int  job_spawn(char **argv, int ref_out, int ref_err, int ref_exit, const char *cwd);
const char *job_last_error(void);
int  job_spawn_detached(char **argv, const char *cwd);
int  job_send(int id, const char *data, size_t len);
void job_close_stdin(int id);
void job_kill(int id);
int  timer_add(int ms, int ref);
void timer_cancel(int id);
int  events_pending(void);
void events_process(void);
long long now_ms(void);
void jobs_shutdown(void);

#endif
