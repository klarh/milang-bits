#include "zlib_ffi.h"
#include <zlib.h>
#include <stdlib.h>
#include <string.h>

typedef struct { unsigned char *p; long n; const char *err; } MizBuf;

static int window_bits(long format) {
    switch (format) {
    case 1: return 15 + 16;   /* gzip */
    case 2: return -15;       /* raw */
    case 3: return 15 + 32;   /* detect zlib / gzip */
    default: return 15;       /* zlib */
    }
}

static MizBuf *run(z_stream *zs, int deflating, const char *data, long n) {
    MizBuf *b = calloc(1, sizeof *b);
    long cap = n + 64;
    b->p = malloc(cap);
    zs->next_in = (Bytef *)data;
    zs->avail_in = (uInt)n;
    int rc;
    do {
        if (b->n == cap) { cap *= 2; b->p = realloc(b->p, cap); }
        zs->next_out = b->p + b->n;
        zs->avail_out = (uInt)(cap - b->n);
        rc = deflating ? deflate(zs, Z_FINISH) : inflate(zs, Z_NO_FLUSH);
        b->n = cap - zs->avail_out;
        if (rc == Z_BUF_ERROR && zs->avail_out > 0) {   /* input ended early */
            b->err = "truncated input";
            break;
        }
    } while (rc == Z_OK || rc == Z_BUF_ERROR);
    if (!b->err && rc != Z_STREAM_END)
        b->err = zs->msg ? zs->msg : (rc == Z_DATA_ERROR ? "invalid data" : "zlib error");
    if (deflating) deflateEnd(zs); else inflateEnd(zs);
    return b;
}

void *miz_deflate(const char *data, long n, long level, long format) {
    z_stream zs; memset(&zs, 0, sizeof zs);
    if (deflateInit2(&zs, (int)level, Z_DEFLATED, window_bits(format), 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        MizBuf *b = calloc(1, sizeof *b);
        b->err = "bad compression level";
        return b;
    }
    return run(&zs, 1, data, n);
}

void *miz_inflate(const char *data, long n, long format) {
    z_stream zs; memset(&zs, 0, sizeof zs);
    if (inflateInit2(&zs, window_bits(format)) != Z_OK) {
        MizBuf *b = calloc(1, sizeof *b);
        b->err = "inflateInit failed";
        return b;
    }
    return run(&zs, 0, data, n);
}

long miz_ok(void *buf) { return ((MizBuf *)buf)->err == NULL; }
const char *miz_error(void *buf) { MizBuf *b = buf; return b->err ? b->err : ""; }
long miz_len(void *buf) { return ((MizBuf *)buf)->n; }
long miz_byte(void *buf, long i) {
    MizBuf *b = buf;
    return i >= 0 && i < b->n ? b->p[i] : 0;
}
void miz_free(void *buf) { MizBuf *b = buf; free(b->p); free(b); }

unsigned long miz_crc32(unsigned long crc, const char *data, long n) {
    return crc32(crc, (const Bytef *)data, (uInt)n);
}
unsigned long miz_adler32(unsigned long adler, const char *data, long n) {
    return adler32(adler, (const Bytef *)data, (uInt)n);
}
const char *miz_version(void) { return zlibVersion(); }
