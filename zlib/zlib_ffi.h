/* zlib for milang: whole-buffer compress / decompress. A result buffer's
 * bytes come back with miz_data, whose length out-parameter makes milang
 * read it as sized bytes (ffi.bytes), embedded NULs included. */
#ifndef MI_ZLIB_FFI_H
#define MI_ZLIB_FFI_H

/* format: 0 zlib, 1 gzip, 2 raw deflate; level -1 (default) .. 9 */
void *miz_deflate(const char *data, long n, long level, long format);
/* format: 0 zlib, 1 gzip, 2 raw deflate, 3 zlib or gzip (detected) */
void *miz_inflate(const char *data, long n, long format);
long miz_ok(void *buf);
const char *miz_error(void *buf);
const char *miz_data(void *buf, long *len);
void miz_free(void *buf);
unsigned long miz_crc32(unsigned long crc, const char *data, long n);
unsigned long miz_adler32(unsigned long adler, const char *data, long n);
const char *miz_version(void);

#endif
