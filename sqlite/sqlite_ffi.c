#include "sqlite_ffi.h"
#include <sqlite3.h>
#include <stdlib.h>
#include <string.h>

typedef struct { sqlite3 *db; } MisDb;

typedef struct {
    int type;          /* SQLite codes: 1 int, 2 float, 3 text, 4 blob, 5 null */
    int64_t i;
    double d;
    char *data;        /* text or blob bytes, NUL-terminated */
    long len;
} MisCell;

typedef struct {
    sqlite3_stmt *st;
    sqlite3 *db;
    char *err;         /* first error, owned */
    int ncols;
    char **names;
    long nrows, cap;
    MisCell *cells;    /* nrows * ncols */
} MisStmt;

static char *dupn(const char *s, long n) {
    char *p = malloc(n + 1);
    if (n) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}
static char *dup0(const char *s) { return dupn(s, (long)strlen(s)); }

void *mis_open(const char *path) {
    MisDb *h = calloc(1, sizeof *h);
    sqlite3_open(path, &h->db);   /* sets h->db even on failure, for errmsg */
    return h;
}
long mis_open_ok(void *db) {
    MisDb *h = db;
    return h->db && sqlite3_errcode(h->db) == SQLITE_OK;
}
const char *mis_errmsg(void *db) {
    MisDb *h = db;
    return h->db ? sqlite3_errmsg(h->db) : "database is closed";
}
long mis_close(void *db) {
    MisDb *h = db;
    long rc = h->db ? sqlite3_close_v2(h->db) : SQLITE_OK;
    h->db = NULL;
    return rc;
}
void mis_free_db(void *db) { mis_close(db); free(db); }
long mis_exec(void *db, const char *sql) {
    MisDb *h = db;
    return h->db ? sqlite3_exec(h->db, sql, NULL, NULL, NULL) : SQLITE_MISUSE;
}
long mis_changes(void *db) { MisDb *h = db; return h->db ? sqlite3_changes(h->db) : 0; }
int64_t mis_last_rowid(void *db) { MisDb *h = db; return h->db ? sqlite3_last_insert_rowid(h->db) : 0; }

static void fail(MisStmt *s, const char *msg) { if (!s->err) s->err = dup0(msg); }

void *mis_prepare(void *db, const char *sql) {
    MisDb *h = db;
    MisStmt *s = calloc(1, sizeof *s);
    s->db = h->db;
    if (!s->db) { fail(s, "database is closed"); return s; }
    if (sqlite3_prepare_v2(s->db, sql, -1, &s->st, NULL) != SQLITE_OK || !s->st) {
        fail(s, s->st || sqlite3_errcode(s->db) != SQLITE_OK ? sqlite3_errmsg(s->db) : "empty statement");
        return s;
    }
    s->ncols = sqlite3_column_count(s->st);
    s->names = calloc(s->ncols ? s->ncols : 1, sizeof(char *));
    for (int c = 0; c < s->ncols; c++) {
        const char *n = sqlite3_column_name(s->st, c);
        s->names[c] = dup0(n ? n : "");
    }
    return s;
}
long mis_failed(void *st) { return ((MisStmt *)st)->err != NULL; }
const char *mis_error(void *st) { MisStmt *s = st; return s->err ? s->err : ""; }

static long bound(MisStmt *s, int rc) {
    if (rc != SQLITE_OK) fail(s, sqlite3_errmsg(s->db));
    return rc;
}
#define BIND(s, call) ((s)->st ? bound((s), (call)) : SQLITE_MISUSE)
long mis_bind_null(void *st, long i) { MisStmt *s = st; return BIND(s, sqlite3_bind_null(s->st, (int)i)); }
long mis_bind_int(void *st, long i, int64_t v) { MisStmt *s = st; return BIND(s, sqlite3_bind_int64(s->st, (int)i, v)); }
long mis_bind_double(void *st, long i, double v) { MisStmt *s = st; return BIND(s, sqlite3_bind_double(s->st, (int)i, v)); }
long mis_bind_text(void *st, long i, const char *v, long n) {
    MisStmt *s = st; return BIND(s, sqlite3_bind_text(s->st, (int)i, v, (int)n, SQLITE_TRANSIENT));
}
long mis_bind_blob(void *st, long i, const char *v, long n) {
    MisStmt *s = st; return BIND(s, sqlite3_bind_blob(s->st, (int)i, v, (int)n, SQLITE_TRANSIENT));
}

/* Step to the end, keeping every row. 0 on success, -1 on error. */
long mis_fetch_all(void *st) {
    MisStmt *s = st;
    if (s->err || !s->st) return -1;
    for (;;) {
        int rc = sqlite3_step(s->st);
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) { fail(s, sqlite3_errmsg(s->db)); break; }
        if (s->nrows == s->cap) {
            s->cap = s->cap ? s->cap * 2 : 16;
            s->cells = realloc(s->cells, sizeof(MisCell) * s->cap * (s->ncols ? s->ncols : 1));
        }
        for (int c = 0; c < s->ncols; c++) {
            MisCell *x = &s->cells[s->nrows * s->ncols + c];
            memset(x, 0, sizeof *x);
            x->type = sqlite3_column_type(s->st, c);
            if (x->type == SQLITE_INTEGER) x->i = sqlite3_column_int64(s->st, c);
            else if (x->type == SQLITE_FLOAT) x->d = sqlite3_column_double(s->st, c);
            else if (x->type == SQLITE_TEXT || x->type == SQLITE_BLOB) {
                const void *p = x->type == SQLITE_TEXT ? (const void *)sqlite3_column_text(s->st, c)
                                                       : sqlite3_column_blob(s->st, c);
                x->len = sqlite3_column_bytes(s->st, c);
                x->data = dupn(p ? p : "", p ? x->len : 0);
            }
        }
        s->nrows++;
    }
    sqlite3_finalize(s->st);   /* releases locks now, not at GC time */
    s->st = NULL;
    return s->err ? -1 : 0;
}

long mis_ncols(void *st) { return ((MisStmt *)st)->ncols; }
long mis_nrows(void *st) { return ((MisStmt *)st)->nrows; }
const char *mis_col_name(void *st, long c) {
    MisStmt *s = st;
    return c >= 0 && c < s->ncols ? s->names[c] : "";
}
static MisCell *cell(MisStmt *s, long r, long c) {
    if (r < 0 || r >= s->nrows || c < 0 || c >= s->ncols) return NULL;
    return &s->cells[r * s->ncols + c];
}
long mis_cell_type(void *st, long r, long c) { MisCell *x = cell(st, r, c); return x ? x->type : SQLITE_NULL; }
int64_t mis_cell_int(void *st, long r, long c) { MisCell *x = cell(st, r, c); return x ? x->i : 0; }
double mis_cell_double(void *st, long r, long c) { MisCell *x = cell(st, r, c); return x ? x->d : 0.0; }
const char *mis_cell_text(void *st, long r, long c) { MisCell *x = cell(st, r, c); return x && x->data ? x->data : ""; }
long mis_cell_len(void *st, long r, long c) { MisCell *x = cell(st, r, c); return x ? x->len : 0; }
long mis_cell_byte(void *st, long r, long c, long k) {
    MisCell *x = cell(st, r, c);
    return x && x->data && k >= 0 && k < x->len ? (unsigned char)x->data[k] : 0;
}

void mis_free_stmt(void *st) {
    MisStmt *s = st;
    if (s->st) sqlite3_finalize(s->st);
    for (long i = 0; i < s->nrows * s->ncols; i++) free(s->cells[i].data);
    free(s->cells);
    for (int c = 0; c < s->ncols; c++) free(s->names[c]);
    free(s->names);
    free(s->err);
    free(s);
}
