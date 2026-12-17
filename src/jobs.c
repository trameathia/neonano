/* Async jobs (child processes) and timers on libuv.
 *
 * libuv callbacks never call into Lua directly: they push events onto a queue
 * that the editor drains between iterations of the event loop (the same idea as
 * Neovim's multiqueue). That keeps uv_run() from being re-entered when a Lua
 * callback opens a prompt or menu, which itself waits for input. */
#include "nn.h"
#include <stdlib.h>
#include <string.h>
#include <uv.h>

extern uv_loop_t *g_loop;

/* ---------------- event queue ---------------- */
enum { EV_DATA, EV_TIMER, EV_EXIT };
typedef struct Ev {
    int type, ref, code;
    int unref[3];
    char *data;
    size_t len;
    struct Ev *next;
} Ev;
static Ev *qhead = NULL, *qtail = NULL;

static Ev *ev_push(int type, int ref) {
    Ev *e = calloc(1, sizeof *e);
    e->type = type;
    e->ref = ref;
    if (qtail) qtail->next = e; else qhead = e;
    qtail = e;
    return e;
}

int events_pending(void) { return qhead != NULL; }

void events_process(void) {
    /* process only what is queued now; callbacks may queue more */
    Ev *tail = qtail;
    while (qhead) {
        Ev *e = qhead;
        qhead = e->next;
        if (!qhead) qtail = NULL;
        switch (e->type) {
        case EV_DATA: lua_call_ref(e->ref, e->data, e->len, 1); break;
        case EV_TIMER: lua_call_ref(e->ref, NULL, 0, 0); lua_unref(e->ref); break;
        case EV_EXIT:
            if (e->ref) lua_call_ref_int(e->ref, e->code);
            for (int i = 0; i < 3; i++) lua_unref(e->unref[i]);
            break;
        }
        int last = (e == tail);
        free(e->data);
        free(e);
        if (last) break;
    }
}

long long now_ms(void) { return (long long)(uv_hrtime() / 1000000); }

/* ---------------- jobs ---------------- */
#define MAX_JOBS 64
typedef struct Job {
    int id;
    uv_process_t proc;
    uv_pipe_t in, out, err;
    uv_timer_t grace;
    int ref_out, ref_err, ref_exit;
    int in_open, out_open, err_open, exited, finished;
    int open_handles;
    int64_t status;
    int termsig;
} Job;

static Job *jobs[MAX_JOBS];
static int next_job_id = 1;

static Job *job_get(int id) {
    for (int i = 0; i < MAX_JOBS; i++) if (jobs[i] && jobs[i]->id == id) return jobs[i];
    return NULL;
}

static void handle_closed(uv_handle_t *h) {
    Job *j = h->data;
    if (--j->open_handles == 0) free(j);
}

static void close_handle(Job *j, uv_handle_t *h) {
    if (!uv_is_closing(h)) uv_close(h, handle_closed);
    (void)j;
}

static void maybe_finish(Job *j) {
    if (j->finished || !j->exited || j->out_open || j->err_open) return;
    j->finished = 1;
    for (int i = 0; i < MAX_JOBS; i++) if (jobs[i] == j) jobs[i] = NULL;
    int code = j->termsig ? 128 + j->termsig : (int)j->status;
    Ev *e = ev_push(EV_EXIT, j->ref_exit);
    e->code = code;
    e->unref[0] = j->ref_exit; e->unref[1] = j->ref_out; e->unref[2] = j->ref_err;
    if (j->in_open) { j->in_open = 0; close_handle(j, (uv_handle_t *)&j->in); }
    close_handle(j, (uv_handle_t *)&j->grace);
    close_handle(j, (uv_handle_t *)&j->proc);
}

static void job_alloc(uv_handle_t *h, size_t sz, uv_buf_t *b) {
    (void)h;
    b->base = malloc(sz > 65536 ? 65536 : sz);
    b->len = sz > 65536 ? 65536 : sz;
}

static void job_read(uv_stream_t *s, ssize_t n, const uv_buf_t *b) {
    Job *j = s->data;
    int is_out = (s == (uv_stream_t *)&j->out);
    if (n > 0) {
        int ref = is_out ? j->ref_out : j->ref_err;
        if (ref) {
            Ev *e = ev_push(EV_DATA, ref);
            e->data = b->base;  /* hand the buffer over */
            e->len = (size_t)n;
            return;
        }
    }
    free(b->base);
    if (n < 0) {
        uv_read_stop(s);
        close_handle(j, (uv_handle_t *)s);
        if (is_out) j->out_open = 0; else j->err_open = 0;
        maybe_finish(j);
    }
}

static void grace_cb(uv_timer_t *t) {
    /* the process exited but something (a grandchild) still holds its pipes */
    Job *j = t->data;
    if (j->out_open) { uv_read_stop((uv_stream_t *)&j->out); close_handle(j, (uv_handle_t *)&j->out); j->out_open = 0; }
    if (j->err_open) { uv_read_stop((uv_stream_t *)&j->err); close_handle(j, (uv_handle_t *)&j->err); j->err_open = 0; }
    maybe_finish(j);
}

static void job_exit(uv_process_t *p, int64_t status, int sig) {
    Job *j = p->data;
    j->exited = 1;
    j->status = status;
    j->termsig = sig;
    if (j->out_open || j->err_open) uv_timer_start(&j->grace, grace_cb, 300, 0);
    maybe_finish(j);
}

static const char *last_spawn_error = "";
const char *job_last_error(void) { return last_spawn_error; }

int job_spawn(char **argv, int ref_out, int ref_err, int ref_exit, const char *cwd) {
    int slot = -1;
    for (int i = 0; i < MAX_JOBS; i++) if (!jobs[i]) { slot = i; break; }
    if (slot < 0) { last_spawn_error = "too many jobs"; return -1; }
    Job *j = calloc(1, sizeof *j);
    uv_pipe_init(g_loop, &j->in, 0);
    uv_pipe_init(g_loop, &j->out, 0);
    uv_pipe_init(g_loop, &j->err, 0);
    uv_timer_init(g_loop, &j->grace);
    j->in.data = j->out.data = j->err.data = j->grace.data = j->proc.data = j;
    j->open_handles = 4;
    uv_stdio_container_t stdio[3];
    stdio[0].flags = UV_CREATE_PIPE | UV_READABLE_PIPE; stdio[0].data.stream = (uv_stream_t *)&j->in;
    stdio[1].flags = UV_CREATE_PIPE | UV_WRITABLE_PIPE; stdio[1].data.stream = (uv_stream_t *)&j->out;
    stdio[2].flags = UV_CREATE_PIPE | UV_WRITABLE_PIPE; stdio[2].data.stream = (uv_stream_t *)&j->err;
    uv_process_options_t o;
    memset(&o, 0, sizeof o);
    o.exit_cb = job_exit;
    o.file = argv[0];
    o.args = argv;
    o.cwd = (cwd && *cwd) ? cwd : NULL;
    o.stdio_count = 3;
    o.stdio = stdio;
    o.flags = UV_PROCESS_WINDOWS_HIDE;
    int r = uv_spawn(g_loop, &j->proc, &o);
    if (r != 0) {
        last_spawn_error = uv_strerror(r);
        uv_close((uv_handle_t *)&j->in, handle_closed);
        uv_close((uv_handle_t *)&j->out, handle_closed);
        uv_close((uv_handle_t *)&j->err, handle_closed);
        uv_close((uv_handle_t *)&j->grace, handle_closed);
        return -1;
    }
    j->open_handles = 5;
    j->in_open = j->out_open = j->err_open = 1;
    j->id = next_job_id++;
    j->ref_out = ref_out; j->ref_err = ref_err; j->ref_exit = ref_exit;
    uv_read_start((uv_stream_t *)&j->out, job_alloc, job_read);
    uv_read_start((uv_stream_t *)&j->err, job_alloc, job_read);
    jobs[slot] = j;
    return j->id;
}

/* Start a process that outlives neonano (e.g. an installer). No pipes. */
static void detached_closed(uv_handle_t *h) { free(h); }

int job_spawn_detached(char **argv, const char *cwd) {
    uv_process_t *p = calloc(1, sizeof *p);
    uv_stdio_container_t stdio[3];
    for (int i = 0; i < 3; i++) stdio[i].flags = UV_IGNORE;
    uv_process_options_t o;
    memset(&o, 0, sizeof o);
    o.file = argv[0];
    o.args = argv;
    o.cwd = (cwd && *cwd) ? cwd : NULL;
    o.stdio_count = 3;
    o.stdio = stdio;
    o.flags = UV_PROCESS_DETACHED;
    int r = uv_spawn(g_loop, p, &o);
    if (r != 0) { last_spawn_error = uv_strerror(r); free(p); return -1; }
    int pid = p->pid;
    uv_unref((uv_handle_t *)p);
    uv_close((uv_handle_t *)p, detached_closed);
    return pid;
}

static void write_done(uv_write_t *req, int status) { (void)status; free(req); }

int job_send(int id, const char *data, size_t len) {
    Job *j = job_get(id);
    if (!j || !j->in_open) return -1;
    uv_write_t *req = malloc(sizeof(uv_write_t) + len);
    char *copy = (char *)(req + 1);
    memcpy(copy, data, len);
    uv_buf_t b = uv_buf_init(copy, (unsigned int)len);
    if (uv_write(req, (uv_stream_t *)&j->in, &b, 1, write_done) != 0) { free(req); return -1; }
    return 0;
}

static void shutdown_done(uv_shutdown_t *req, int status) {
    (void)status;
    Job *j = req->handle->data;
    close_handle(j, (uv_handle_t *)req->handle);
    free(req);
}

void job_close_stdin(int id) {
    Job *j = job_get(id);
    if (!j || !j->in_open) return;
    j->in_open = 0;
    uv_shutdown_t *req = malloc(sizeof *req);
    if (uv_shutdown(req, (uv_stream_t *)&j->in, shutdown_done) != 0) {
        free(req);
        close_handle(j, (uv_handle_t *)&j->in);
    }
}

void job_kill(int id) {
    Job *j = job_get(id);
    if (j && !j->exited) uv_process_kill(&j->proc, SIGTERM);
}

void jobs_shutdown(void) {
    for (int i = 0; i < MAX_JOBS; i++)
        if (jobs[i] && !jobs[i]->exited) uv_process_kill(&jobs[i]->proc, SIGTERM);
}

/* ---------------- timers ---------------- */
typedef struct Timer { uv_timer_t h; int id, ref; struct Timer *next; } Timer;
static Timer *timers = NULL;
static int next_timer_id = 1;

static void timer_closed(uv_handle_t *h) { free(h->data); }

static void timer_unlink(Timer *t) {
    Timer **pp = &timers;
    while (*pp && *pp != t) pp = &(*pp)->next;
    if (*pp) *pp = t->next;
}

static void timer_fire(uv_timer_t *h) {
    Timer *t = h->data;
    timer_unlink(t);
    ev_push(EV_TIMER, t->ref);
    uv_close((uv_handle_t *)h, timer_closed);
}

int timer_add(int ms, int ref) {
    Timer *t = calloc(1, sizeof *t);
    uv_timer_init(g_loop, &t->h);
    t->h.data = t;
    t->id = next_timer_id++;
    t->ref = ref;
    t->next = timers;
    timers = t;
    uv_timer_start(&t->h, timer_fire, (uint64_t)(ms < 0 ? 0 : ms), 0);
    return t->id;
}

void timer_cancel(int id) {
    for (Timer *t = timers; t; t = t->next) {
        if (t->id == id) {
            timer_unlink(t);
            uv_timer_stop(&t->h);
            lua_unref(t->ref);
            uv_close((uv_handle_t *)&t->h, timer_closed);
            return;
        }
    }
}
