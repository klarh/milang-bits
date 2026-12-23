/* Hashes for milang: SHA-256, SHA-1, MD5, HMAC and PBKDF2-HMAC-SHA256,
 * self-contained (no OpenSSL). Digests are returned as sized bytes
 * (ffi.bytes) from a static buffer that milang copies at once. */
#ifndef MI_CRYPTO_FFI_H
#define MI_CRYPTO_FFI_H

/* algo: 0 sha256, 1 sha1, 2 md5 */
const char *mic_hash(long algo, const char *data, long n, long *len);
const char *mic_hmac(long algo, const char *key, long klen, const char *data, long n, long *len);
/* PBKDF2 with HMAC-SHA256; dklen up to 1024 bytes */
const char *mic_pbkdf2_sha256(const char *pw, long pwlen, const char *salt, long slen,
                              long iterations, long dklen, long *len);
/* 1 when the two byte strings are equal, comparing in time that depends
 * only on the lengths */
long mic_equal(const char *a, long alen, const char *b, long blen);

#endif
