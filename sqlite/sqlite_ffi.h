/* Thin wrapper over SQLite for milang. No out-parameters or NULL returns,
 * so every function maps directly to milang types. A statement fetches its
 * whole result into memory (mis_fetch_all); reading cells afterwards has no
 * side effects, so milang code need not order those reads. */
#ifndef MI_SQLITE_FFI_H
#define MI_SQLITE_FFI_H
#include <stdint.h>

void *mis_open(const char *path);
long mis_open_ok(void *db);
const char *mis_errmsg(void *db);
long mis_close(void *db);
void mis_free_db(void *db);
long mis_exec(void *db, const char *sql);
long mis_changes(void *db);
int64_t mis_last_rowid(void *db);

void *mis_prepare(void *db, const char *sql);
long mis_failed(void *st);
const char *mis_error(void *st);
long mis_bind_null(void *st, long i);
long mis_bind_int(void *st, long i, int64_t v);
long mis_bind_double(void *st, long i, double v);
long mis_bind_text(void *st, long i, const char *s, long n);
long mis_bind_blob(void *st, long i, const char *s, long n);
long mis_fetch_all(void *st);
long mis_ncols(void *st);
long mis_nrows(void *st);
const char *mis_col_name(void *st, long c);
long mis_cell_type(void *st, long r, long c);
int64_t mis_cell_int(void *st, long r, long c);
double mis_cell_double(void *st, long r, long c);
const char *mis_cell_text(void *st, long r, long c);
long mis_cell_len(void *st, long r, long c);
long mis_cell_byte(void *st, long r, long c, long k);
void mis_free_stmt(void *st);

#endif
