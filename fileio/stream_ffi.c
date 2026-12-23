#define _POSIX_C_SOURCE 200809L
#include "stream_ffi.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct MisStream {
    FILE *f;
    char err[256];
    char *buf;      /* line or chunk storage, reused */
    size_t cap;
};

static char last_err[256];
static char temp_path[4096];

static void set_err(MisStream *s, const char *what) {
    snprintf(s->err, sizeof s->err, "%s: %s", what, strerror(errno));
}

MisStream *mis_open(const char *path, const char *mode) {
    MisStream *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    const char *m = strcmp(mode, "r") == 0 ? "rb" : strcmp(mode, "w") == 0 ? "wb"
                  : strcmp(mode, "a") == 0 ? "ab" : strcmp(mode, "r+") == 0 ? "r+b" : NULL;
    if (!m) { snprintf(s->err, sizeof s->err, "open: unknown mode \"%s\" (r, w, a or r+)", mode); return s; }
    s->f = fopen(path, m);
    if (!s->f) set_err(s, path);
    return s;
}

long mis_ok(MisStream *h) { MisStream *s = h; return s && s->f && !s->err[0]; }
const char *mis_error(MisStream *h) { MisStream *s = h; return !s ? "out of memory" : s->err[0] ? s->err : s->f ? "" : "stream is closed"; }

static int grow(MisStream *s, size_t need) {
    if (need <= s->cap) return 1;
    size_t c = s->cap ? s->cap : 256;
    while (c < need) c *= 2;
    char *b = realloc(s->buf, c);
    if (!b) return 0;
    s->buf = b; s->cap = c;
    return 1;
}

const char *mis_read_line(MisStream *h, long *len, long *status) {
    MisStream *s = h;
    *len = 0;
    if (!s || !s->f) { *status = -1; return ""; }
    ssize_t n = getline(&s->buf, &s->cap, s->f);
    if (n < 0) {
        if (ferror(s->f)) { set_err(s, "read"); *status = -1; } else *status = 1;
        return "";
    }
    if (n > 0 && s->buf[n - 1] == '\n') n--;
    if (n > 0 && s->buf[n - 1] == '\r') n--;
    *len = n; *status = 0;
    return s->buf;
}

const char *mis_read(MisStream *h, long max, long *len, long *status) {
    MisStream *s = h;
    *len = 0;
    if (!s || !s->f || max < 0) { *status = -1; return ""; }
    if (max == 0) { *status = 0; return ""; }
    if (!grow(s, (size_t)max)) { snprintf(s->err, sizeof s->err, "read: out of memory"); *status = -1; return ""; }
    size_t n = fread(s->buf, 1, (size_t)max, s->f);
    if (n == 0) {
        if (ferror(s->f)) { set_err(s, "read"); *status = -1; } else *status = 1;
        return "";
    }
    *len = (long)n; *status = 0;
    return s->buf;
}

long mis_write(MisStream *h, const char *data, long n) {
    MisStream *s = h;
    if (!s || !s->f) return -1;
    if (n > 0 && fwrite(data, 1, (size_t)n, s->f) != (size_t)n) { set_err(s, "write"); return -1; }
    return n;
}

long mis_flush(MisStream *h) {
    MisStream *s = h;
    if (!s || !s->f) return -1;
    if (fflush(s->f) != 0) { set_err(s, "flush"); return -1; }
    return 0;
}

long mis_seek(MisStream *h, long offset, long whence) {
    MisStream *s = h;
    if (!s || !s->f) return -1;
    int w = whence == 1 ? SEEK_CUR : whence == 2 ? SEEK_END : SEEK_SET;
    if (fseek(s->f, offset, w) != 0) { set_err(s, "seek"); return -1; }
    return 0;
}

long mis_tell(MisStream *h) {
    MisStream *s = h;
    if (!s || !s->f) return -1;
    long p = ftell(s->f);
    if (p < 0) set_err(s, "tell");
    return p;
}

long mis_close(MisStream *h) {
    MisStream *s = h;
    if (!s || !s->f) return 0;
    int rc = fclose(s->f);
    s->f = NULL;
    if (rc != 0) { set_err(s, "close"); return -1; }
    return 0;
}

void mis_free(MisStream *h) {
    MisStream *s = h;
    if (!s) return;
    if (s->f) fclose(s->f);
    free(s->buf);
    free(s);
}

const char *mis_last_error(void) { return last_err; }

const char *mis_temp_file(const char *dir, const char *prefix) {
    if (snprintf(temp_path, sizeof temp_path, "%s/%sXXXXXX", dir[0] ? dir : ".", prefix) >= (int)sizeof temp_path) {
        snprintf(last_err, sizeof last_err, "temp file: path too long");
        return "";
    }
    int fd = mkstemp(temp_path);
    if (fd < 0) { snprintf(last_err, sizeof last_err, "temp file: %s", strerror(errno)); return ""; }
    close(fd);
    return temp_path;
}

long mis_atomic_write(const char *path, const char *data, long n) {
    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.tmpXXXXXX", path) >= (int)sizeof tmp) {
        snprintf(last_err, sizeof last_err, "atomic write: path too long");
        return -1;
    }
    int fd = mkstemp(tmp);
    if (fd < 0) { snprintf(last_err, sizeof last_err, "atomic write: %s", strerror(errno)); return -1; }
    long done = 0;
    while (done < n) {
        ssize_t w = write(fd, data + done, (size_t)(n - done));
        if (w < 0) {
            if (errno == EINTR) continue;
            snprintf(last_err, sizeof last_err, "atomic write: %s", strerror(errno));
            close(fd); unlink(tmp); return -1;
        }
        done += w;
    }
    if (fsync(fd) != 0 || close(fd) != 0) {
        snprintf(last_err, sizeof last_err, "atomic write: %s", strerror(errno));
        unlink(tmp); return -1;
    }
    if (rename(tmp, path) != 0) {
        snprintf(last_err, sizeof last_err, "atomic write: %s", strerror(errno));
        unlink(tmp); return -1;
    }
    return 0;
}
