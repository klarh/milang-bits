/* Streaming file I/O for milang (stdio). A stream is a handle whose last
 * error is read with mis_ok / mis_error. Reads return sized bytes
 * (ffi.bytes) with a status out-parameter: 0 data, 1 end of file (no
 * data), -1 error. */
#ifndef MI_STREAM_FFI_H
#define MI_STREAM_FFI_H

typedef struct MisStream MisStream;

MisStream *mis_open(const char *path, const char *mode);
long mis_ok(MisStream *h);
const char *mis_error(MisStream *h);

/* the next line without its \n (or \r\n) */
const char *mis_read_line(MisStream *h, long *len, long *status);
/* up to max bytes */
const char *mis_read(MisStream *h, long max, long *len, long *status);
/* writes all n bytes: n, or -1 on error */
long mis_write(MisStream *h, const char *data, long n);
long mis_flush(MisStream *h);
long mis_seek(MisStream *h, long offset, long whence);
long mis_tell(MisStream *h);
long mis_close(MisStream *h);
void mis_free(MisStream *h);

/* a new empty file dir/prefixXXXXXX: its path, or "" (see mis_last_error) */
const char *mis_temp_file(const char *dir, const char *prefix);
/* write data to path through a temporary file in the same directory,
 * synced and renamed over path: 0, or -1 (see mis_last_error) */
long mis_atomic_write(const char *path, const char *data, long n);
const char *mis_last_error(void);

#endif
