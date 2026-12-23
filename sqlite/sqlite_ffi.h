/* Thin wrapper over SQLite for milang. The only out-parameter is a cell's
 * byte length (mis_cell_bytes, declared with ffi.bytes). A statement fetches its
 * whole result into memory (mis_fetch_all); reading cells afterwards has no
 * side effects, so milang code need not order those reads. */
#ifndef MI_SQLITE_FFI_H
#define MI_SQLITE_FFI_H
#include <stdint.h>

typedef struct MisDb MisDb;
typedef struct MisStmt MisStmt;

MisDb *mis_open(const char *path);
long mis_open_ok(MisDb *db);
const char *mis_errmsg(MisDb *db);
long mis_close(MisDb *db);
void mis_free_db(MisDb *db);
long mis_exec(MisDb *db, const char *sql);
long mis_changes(MisDb *db);
int64_t mis_last_rowid(MisDb *db);

MisStmt *mis_prepare(MisDb *db, const char *sql);
long mis_failed(MisStmt *st);
const char *mis_error(MisStmt *st);
long mis_bind_null(MisStmt *st, long i);
long mis_bind_int(MisStmt *st, long i, int64_t v);
long mis_bind_double(MisStmt *st, long i, double v);
long mis_bind_text(MisStmt *st, long i, const char *s, long n);
long mis_bind_blob(MisStmt *st, long i, const char *s, long n);
long mis_fetch_all(MisStmt *st);
long mis_ncols(MisStmt *st);
long mis_nrows(MisStmt *st);
const char *mis_col_name(MisStmt *st, long c);
long mis_cell_type(MisStmt *st, long r, long c);
int64_t mis_cell_int(MisStmt *st, long r, long c);
double mis_cell_double(MisStmt *st, long r, long c);
/* a text or blob cell's bytes, sized (ffi.bytes): NULs included */
const char *mis_cell_bytes(MisStmt *st, long r, long c, long *len);
void mis_free_stmt(MisStmt *st);

#endif
