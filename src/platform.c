/* Portable file, path and environment helpers (libuv-based), plus a wcwidth
 * for platforms that don't have one. */
#include "nn.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <uv.h>

#ifndef S_IFMT
#define S_IFMT  0170000
#endif
#ifndef S_IFDIR
#define S_IFDIR 0040000
#endif

#ifndef _WIN32
#include <wchar.h>
#endif

extern uv_loop_t *g_loop;

static uv_loop_t *loop(void) {
    if (!g_loop) g_loop = uv_default_loop();
    return g_loop;
}

int nn_is_sep(char c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

const char *nn_basename(const char *p) {
    const char *b = p;
    for (const char *s = p; *s; s++) if (nn_is_sep(*s)) b = s + 1;
    return b;
}

char *nn_strndup(const char *s, size_t n) {
    size_t l = 0;
    while (l < n && s[l]) l++;
    char *r = malloc(l + 1);
    memcpy(r, s, l);
    r[l] = 0;
    return r;
}

int nn_realpath(const char *path, char *out, size_t sz) {
    uv_fs_t req;
    int r = uv_fs_realpath(loop(), &req, path, NULL);
    if (r == 0 && req.ptr) snprintf(out, sz, "%s", (const char *)req.ptr);
    uv_fs_req_cleanup(&req);
    return r == 0;
}

int nn_exists(const char *path) {
    uv_fs_t req;
    int r = uv_fs_access(loop(), &req, path, 0 /* F_OK */, NULL);
    uv_fs_req_cleanup(&req);
    return r == 0;
}

int nn_writable(const char *path) {
    uv_fs_t req;
    int r = uv_fs_access(loop(), &req, path, 2 /* W_OK */, NULL);
    uv_fs_req_cleanup(&req);
    return r == 0;
}

/* returns 1 dir, 0 file, -1 missing; mode (permissions) if non-NULL */
int nn_stat(const char *path, int *mode) {
    uv_fs_t req;
    int r = uv_fs_stat(loop(), &req, path, NULL);
    int res = -1;
    if (r == 0) {
        res = (req.statbuf.st_mode & S_IFMT) == S_IFDIR ? 1 : 0;
        if (mode) *mode = (int)(req.statbuf.st_mode & 07777);
    }
    uv_fs_req_cleanup(&req);
    return res;
}

int nn_read_file(const char *path, char **data, size_t *len, const char **err) {
    uv_fs_t req;
    int fd = uv_fs_open(loop(), &req, path, UV_FS_O_RDONLY, 0, NULL);
    uv_fs_req_cleanup(&req);
    if (fd < 0) { if (err) *err = uv_strerror(fd); return fd; }
    size_t cap = 65536, n = 0;
    char *buf = malloc(cap);
    for (;;) {
        if (n + 65536 > cap) { cap *= 2; buf = realloc(buf, cap); }
        uv_buf_t b = uv_buf_init(buf + n, 65536);
        int r = uv_fs_read(loop(), &req, fd, &b, 1, -1, NULL);
        uv_fs_req_cleanup(&req);
        if (r < 0) { if (err) *err = uv_strerror(r); free(buf); uv_fs_close(loop(), &req, fd, NULL); uv_fs_req_cleanup(&req); return r; }
        if (r == 0) break;
        n += (size_t)r;
    }
    uv_fs_close(loop(), &req, fd, NULL);
    uv_fs_req_cleanup(&req);
    *data = buf;
    *len = n;
    return 0;
}

int nn_write_file(const char *path, const char *data, size_t len, int mode, const char **err) {
    uv_fs_t req;
    int fd = uv_fs_open(loop(), &req, path, UV_FS_O_WRONLY | UV_FS_O_CREAT | UV_FS_O_TRUNC, mode ? mode : 0644, NULL);
    uv_fs_req_cleanup(&req);
    if (fd < 0) { if (err) *err = uv_strerror(fd); return fd; }
    size_t off = 0;
    int rc = 0;
    while (off < len) {
        uv_buf_t b = uv_buf_init((char *)data + off, (unsigned int)(len - off > (1u << 30) ? (1u << 30) : len - off));
        int r = uv_fs_write(loop(), &req, fd, &b, 1, -1, NULL);
        uv_fs_req_cleanup(&req);
        if (r < 0) { rc = r; if (err) *err = uv_strerror(r); break; }
        off += (size_t)r;
    }
    int r = uv_fs_close(loop(), &req, fd, NULL);
    uv_fs_req_cleanup(&req);
    if (rc == 0 && r < 0) { rc = r; if (err) *err = uv_strerror(r); }
    return rc;
}

int nn_rename(const char *from, const char *to) {
    uv_fs_t req;
    int r = uv_fs_rename(loop(), &req, from, to, NULL);
    uv_fs_req_cleanup(&req);
    return r;
}

void nn_unlink(const char *p) {
    uv_fs_t req;
    uv_fs_unlink(loop(), &req, p, NULL);
    uv_fs_req_cleanup(&req);
}

void nn_chmod(const char *p, int mode) {
#ifndef _WIN32
    uv_fs_t req;
    uv_fs_chmod(loop(), &req, p, mode, NULL);
    uv_fs_req_cleanup(&req);
#else
    (void)p; (void)mode;
#endif
}

int nn_mkdirp(const char *path) {
    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s", path);
    size_t n = strlen(tmp);
    for (size_t i = 1; i <= n; i++) {
        if (i == n || nn_is_sep(tmp[i])) {
            char c = tmp[i];
            tmp[i] = 0;
            if (!(i == 2 && tmp[1] == ':')) { /* skip "C:" */
                uv_fs_t req;
                uv_fs_mkdir(loop(), &req, tmp, 0755, NULL);
                uv_fs_req_cleanup(&req);
            }
            tmp[i] = c;
        }
    }
    return nn_stat(path, NULL) == 1 ? 0 : -1;
}

/* List a directory. Returns count; *names gets malloc'd strings (dirs end with '/'). */
int nn_scandir(const char *dir, char ***names) {
    uv_fs_t req;
    int r = uv_fs_scandir(loop(), &req, dir, 0, NULL);
    if (r < 0) { uv_fs_req_cleanup(&req); *names = NULL; return -1; }
    char **out = calloc((size_t)r + 1, sizeof(char *));
    int n = 0;
    uv_dirent_t ent;
    while (uv_fs_scandir_next(&req, &ent) != UV_EOF) {
        size_t l = strlen(ent.name);
        char *s = malloc(l + 2);
        memcpy(s, ent.name, l + 1);
        int isdir = ent.type == UV_DIRENT_DIR;
        if (ent.type == UV_DIRENT_UNKNOWN || ent.type == UV_DIRENT_LINK) {
            char full[4200];
            snprintf(full, sizeof full, "%s/%s", dir, ent.name);
            isdir = nn_stat(full, NULL) == 1;
        }
        if (isdir) { s[l] = '/'; s[l + 1] = 0; }
        if (n < r) out[n++] = s; else free(s);
    }
    uv_fs_req_cleanup(&req);
    *names = out;
    return n;
}

void nn_getenv(const char *name, char *out, size_t sz) {
    size_t n = sz;
    if (uv_os_getenv(name, out, &n) != 0) out[0] = 0;
}

void nn_home(char *out, size_t sz) {
    size_t n = sz;
    if (uv_os_homedir(out, &n) != 0) snprintf(out, sz, ".");
}

void nn_config_dir(char *out, size_t sz) {
    char base[1024];
    nn_getenv("XDG_CONFIG_HOME", base, sizeof base);
    if (base[0]) { snprintf(out, sz, "%s/neonano", base); return; }
#ifdef _WIN32
    nn_getenv("LOCALAPPDATA", base, sizeof base);
    if (base[0]) { snprintf(out, sz, "%s\\neonano", base); return; }
#endif
    nn_home(base, sizeof base);
    snprintf(out, sz, "%s/.config/neonano", base);
}

/* expand a leading ~ */
void nn_expand(const char *in, char *out, size_t sz) {
    if (in[0] == '~' && (in[1] == 0 || nn_is_sep(in[1]))) {
        char h[1024];
        nn_home(h, sizeof h);
        snprintf(out, sz, "%s%s", h, in + 1);
    } else snprintf(out, sz, "%s", in);
}

int nn_getpid(void) { return (int)uv_os_getpid(); }

const char *nn_os_name(void) {
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#elif defined(__linux__)
    return "linux";
#elif defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
    return "bsd";
#else
    return "unix";
#endif
}

/* ---------------- character width ---------------- */
#ifdef _WIN32
typedef struct { unsigned lo, hi; } Range;
static const Range zero_w[] = {
    {0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD}, {0x05BF, 0x05BF}, {0x05C1, 0x05C2},
    {0x05C4, 0x05C5}, {0x05C7, 0x05C7}, {0x0610, 0x061A}, {0x064B, 0x065F}, {0x0670, 0x0670},
    {0x06D6, 0x06DC}, {0x06DF, 0x06E4}, {0x06E7, 0x06E8}, {0x06EA, 0x06ED}, {0x0900, 0x0902},
    {0x093A, 0x093A}, {0x093C, 0x093C}, {0x0941, 0x0948}, {0x094D, 0x094D}, {0x0951, 0x0957},
    {0x0E31, 0x0E31}, {0x0E34, 0x0E3A}, {0x0E47, 0x0E4E}, {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF},
    {0x200B, 0x200F}, {0x202A, 0x202E}, {0x2060, 0x2064}, {0x20D0, 0x20FF}, {0xFE00, 0xFE0F},
    {0xFE20, 0xFE2F}, {0xFEFF, 0xFEFF}, {0x1F3FB, 0x1F3FF}, {0xE0100, 0xE01EF},
};
static const Range wide[] = {
    {0x1100, 0x115F}, {0x231A, 0x231B}, {0x2329, 0x232A}, {0x23E9, 0x23EC}, {0x23F0, 0x23F0},
    {0x23F3, 0x23F3}, {0x25FD, 0x25FE}, {0x2614, 0x2615}, {0x2648, 0x2653}, {0x267F, 0x267F},
    {0x2693, 0x2693}, {0x26A1, 0x26A1}, {0x26AA, 0x26AB}, {0x26BD, 0x26BE}, {0x26C4, 0x26C5},
    {0x26CE, 0x26CE}, {0x26D4, 0x26D4}, {0x26EA, 0x26EA}, {0x26F2, 0x26F3}, {0x26F5, 0x26F5},
    {0x26FA, 0x26FA}, {0x26FD, 0x26FD}, {0x2705, 0x2705}, {0x270A, 0x270B}, {0x2728, 0x2728},
    {0x274C, 0x274C}, {0x274E, 0x274E}, {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2795, 0x2797},
    {0x27B0, 0x27B0}, {0x27BF, 0x27BF}, {0x2B1B, 0x2B1C}, {0x2B50, 0x2B50}, {0x2B55, 0x2B55},
    {0x2E80, 0x303E}, {0x3041, 0x33FF}, {0x3400, 0x4DBF}, {0x4E00, 0x9FFF}, {0xA000, 0xA4CF},
    {0xA960, 0xA97F}, {0xAC00, 0xD7A3}, {0xF900, 0xFAFF}, {0xFE10, 0xFE19}, {0xFE30, 0xFE6F},
    {0xFF00, 0xFF60}, {0xFFE0, 0xFFE6}, {0x16FE0, 0x16FE4}, {0x17000, 0x18AFF}, {0x1B000, 0x1B2FF},
    {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E}, {0x1F191, 0x1F19A}, {0x1F200, 0x1F251},
    {0x1F300, 0x1F320}, {0x1F32D, 0x1F335}, {0x1F337, 0x1F37C}, {0x1F37E, 0x1F393}, {0x1F3A0, 0x1F3CA},
    {0x1F3CF, 0x1F3D3}, {0x1F3E0, 0x1F3F0}, {0x1F3F4, 0x1F3F4}, {0x1F3F8, 0x1F43E}, {0x1F440, 0x1F440},
    {0x1F442, 0x1F4FC}, {0x1F4FF, 0x1F53D}, {0x1F54B, 0x1F54E}, {0x1F550, 0x1F567}, {0x1F57A, 0x1F57A},
    {0x1F595, 0x1F596}, {0x1F5A4, 0x1F5A4}, {0x1F5FB, 0x1F64F}, {0x1F680, 0x1F6C5}, {0x1F6CC, 0x1F6CC},
    {0x1F6D0, 0x1F6D2}, {0x1F6D5, 0x1F6D7}, {0x1F6EB, 0x1F6EC}, {0x1F6F4, 0x1F6FC}, {0x1F7E0, 0x1F7EB},
    {0x1F90C, 0x1F93A}, {0x1F93C, 0x1F945}, {0x1F947, 0x1F9FF}, {0x1FA70, 0x1FAFF}, {0x20000, 0x2FFFD},
    {0x30000, 0x3FFFD},
};
static int in_ranges(unsigned cp, const Range *r, size_t n) {
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (cp < r[mid].lo) hi = mid;
        else if (cp > r[mid].hi) lo = mid + 1;
        else return 1;
    }
    return 0;
}
int nn_wcwidth(unsigned cp) {
    if (cp == 0) return 0;
    if (cp < 32 || (cp >= 0x7f && cp < 0xa0)) return -1;
    if (in_ranges(cp, zero_w, sizeof zero_w / sizeof *zero_w)) return 0;
    if (in_ranges(cp, wide, sizeof wide / sizeof *wide)) return 2;
    return 1;
}
#else
int nn_wcwidth(unsigned cp) { return wcwidth((wchar_t)cp); }
#endif

/* ---------------- entry point ---------------- */
int nn_main(int argc, char **argv);

#ifdef _WIN32
/* Windows passes arguments in UTF-16; convert to UTF-8 so file names with
 * non-ASCII characters work. Also make the console speak UTF-8. */
int wmain(int argc, wchar_t **wargv) {
    char **argv = calloc((size_t)argc + 1, sizeof(char *));
    for (int i = 0; i < argc; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
        argv[i] = malloc((size_t)(n > 0 ? n : 1));
        if (n > 0) WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, argv[i], n, NULL, NULL);
        else argv[i][0] = 0;
    }
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    return nn_main(argc, argv);
}
#else
int main(int argc, char **argv) { return nn_main(argc, argv); }
#endif
