/* zlib for milang: whole-buffer compress / decompress. Results are byte
 * buffers read back with miz_len / miz_byte (milang strings can hold any
 * byte, but a returned char* would stop at the first NUL). */
#ifndef MI_ZLIB_FFI_H
#define MI_ZLIB_FFI_H

/* format: 0 zlib, 1 gzip, 2 raw deflate; level -1 (default) .. 9 */
void *miz_deflate(const char *data, long n, long level, long format);
/* format: 0 zlib, 1 gzip, 2 raw deflate, 3 zlib or gzip (detected) */
void *miz_inflate(const char *data, long n, long format);
long miz_ok(void *buf);
const char *miz_error(void *buf);
long miz_len(void *buf);
long miz_byte(void *buf, long i);
void miz_free(void *buf);
unsigned long miz_crc32(unsigned long crc, const char *data, long n);
unsigned long miz_adler32(unsigned long adler, const char *data, long n);
const char *miz_version(void);

#endif
