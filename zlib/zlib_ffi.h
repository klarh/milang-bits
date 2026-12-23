/* zlib for milang: whole-buffer compress / decompress. A result buffer's
 * bytes come back with miz_data, whose length out-parameter makes milang
 * read it as sized bytes (ffi.bytes), embedded NULs included. */
#ifndef MI_ZLIB_FFI_H
#define MI_ZLIB_FFI_H

/* format: 0 zlib, 1 gzip, 2 raw deflate; level -1 (default) .. 9 */
typedef struct MizBuf MizBuf;

MizBuf *miz_deflate(const char *data, long n, long level, long format);
/* format: 0 zlib, 1 gzip, 2 raw deflate, 3 zlib or gzip (detected) */
MizBuf *miz_inflate(const char *data, long n, long format);
long miz_ok(MizBuf *buf);
const char *miz_error(MizBuf *buf);
const char *miz_data(MizBuf *buf, long *len);
void miz_free(MizBuf *buf);
unsigned long miz_crc32(unsigned long crc, const char *data, long n);
unsigned long miz_adler32(unsigned long adler, const char *data, long n);
const char *miz_version(void);

#endif
