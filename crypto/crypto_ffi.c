#include "crypto_ffi.h"
#include <stdint.h>
#include <string.h>

/* ── SHA-256 (FIPS 180-4) ── */
typedef struct { uint32_t h[8]; uint64_t n; unsigned char buf[64]; } Sha256;
static const uint32_t K256[64] = {
  0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
  0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
  0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
  0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
  0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
  0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
  0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
  0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define ROR(x,n) (((x) >> (n)) | ((x) << (32 - (n))))
#define ROL(x,n) (((x) << (n)) | ((x) >> (32 - (n))))
static void sha256_block(Sha256 *s, const unsigned char *p) {
  uint32_t w[64], a, b, c, d, e, f, g, h;
  for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4*i] << 24 | (uint32_t)p[4*i+1] << 16 | (uint32_t)p[4*i+2] << 8 | p[4*i+3];
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = ROR(w[i-15],7) ^ ROR(w[i-15],18) ^ (w[i-15] >> 3);
    uint32_t s1 = ROR(w[i-2],17) ^ ROR(w[i-2],19) ^ (w[i-2] >> 10);
    w[i] = w[i-16] + s0 + w[i-7] + s1;
  }
  a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
  for (int i = 0; i < 64; i++) {
    uint32_t t1 = h + (ROR(e,6) ^ ROR(e,11) ^ ROR(e,25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
    uint32_t t2 = (ROR(a,2) ^ ROR(a,13) ^ ROR(a,22)) + ((a & b) ^ (a & c) ^ (b & c));
    h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

/* ── SHA-1 ── */
static void sha1_block(uint32_t *hh, const unsigned char *p) {
  uint32_t w[80], a = hh[0], b = hh[1], c = hh[2], d = hh[3], e = hh[4];
  for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4*i] << 24 | (uint32_t)p[4*i+1] << 16 | (uint32_t)p[4*i+2] << 8 | p[4*i+3];
  for (int i = 16; i < 80; i++) w[i] = ROL(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
  for (int i = 0; i < 80; i++) {
    uint32_t f, k;
    if (i < 20) { f = (b & c) | (~b & d); k = 0x5a827999; }
    else if (i < 40) { f = b ^ c ^ d; k = 0x6ed9eba1; }
    else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
    else { f = b ^ c ^ d; k = 0xca62c1d6; }
    uint32_t t = ROL(a,5) + f + e + k + w[i];
    e = d; d = c; c = ROL(b,30); b = a; a = t;
  }
  hh[0] += a; hh[1] += b; hh[2] += c; hh[3] += d; hh[4] += e;
}

/* ── MD5 (RFC 1321) ── */
static const uint32_t KMD5[64] = {
  0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
  0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
  0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
  0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
  0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
  0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
  0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
  0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
static const int RMD5[64] = {7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
  4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21};
static void md5_block(uint32_t *hh, const unsigned char *p) {
  uint32_t m[16], a = hh[0], b = hh[1], c = hh[2], d = hh[3];
  for (int i = 0; i < 16; i++) m[i] = (uint32_t)p[4*i] | (uint32_t)p[4*i+1] << 8 | (uint32_t)p[4*i+2] << 16 | (uint32_t)p[4*i+3] << 24;
  for (int i = 0; i < 64; i++) {
    uint32_t f; int g;
    if (i < 16) { f = (b & c) | (~b & d); g = i; }
    else if (i < 32) { f = (d & b) | (~d & c); g = (5*i + 1) % 16; }
    else if (i < 48) { f = b ^ c ^ d; g = (3*i + 5) % 16; }
    else { f = c ^ (b | ~d); g = (7*i) % 16; }
    uint32_t t = d; d = c; c = b;
    b = b + ROL(a + f + KMD5[i] + m[g], RMD5[i]);
    a = t;
  }
  hh[0] += a; hh[1] += b; hh[2] += c; hh[3] += d;
}

/* One-shot digest of the concatenation of two pieces (HMAC needs that) */
static int digest2(long algo, const unsigned char *p1, size_t n1, const unsigned char *p2, size_t n2, unsigned char *out) {
  uint32_t h[8];
  int words, outlen, little = 0;
  if (algo == 1) { uint32_t i[5] = {0x67452301,0xefcdab89,0x98badcfe,0x10325476,0xc3d2e1f0}; memcpy(h, i, sizeof i); words = 5; }
  else if (algo == 2) { uint32_t i[4] = {0x67452301,0xefcdab89,0x98badcfe,0x10325476}; memcpy(h, i, sizeof i); words = 4; little = 1; }
  else { uint32_t i[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19}; memcpy(h, i, sizeof i); words = 8; }
  outlen = words * 4;
  Sha256 s; unsigned char block[64]; size_t fill = 0; uint64_t total = (uint64_t)n1 + n2;
  #define FEED(ptr) do { if (algo == 1) sha1_block(h, ptr); else if (algo == 2) md5_block(h, ptr); \
                         else { memcpy(s.h, h, 32); sha256_block(&s, ptr); memcpy(h, s.h, 32); } } while (0)
  const unsigned char *parts[2] = {p1, p2}; size_t lens[2] = {n1, n2};
  for (int k = 0; k < 2; k++) {
    const unsigned char *p = parts[k]; size_t n = lens[k];
    while (n > 0) {
      if (fill == 0 && n >= 64) { FEED(p); p += 64; n -= 64; continue; }
      size_t take = 64 - fill < n ? 64 - fill : n;
      memcpy(block + fill, p, take); fill += take; p += take; n -= take;
      if (fill == 64) { FEED(block); fill = 0; }
    }
  }
  block[fill++] = 0x80;
  if (fill > 56) { memset(block + fill, 0, 64 - fill); FEED(block); fill = 0; }
  memset(block + fill, 0, 56 - fill);
  uint64_t bits = total * 8;
  for (int i = 0; i < 8; i++) block[little ? 56 + i : 63 - i] = (unsigned char)(bits >> (8 * i));
  FEED(block);
  #undef FEED
  for (int i = 0; i < words; i++)
    for (int j = 0; j < 4; j++)
      out[4*i + j] = little ? (unsigned char)(h[i] >> (8*j)) : (unsigned char)(h[i] >> (24 - 8*j));
  return outlen;
}

static unsigned char result[1024];

const char *mic_hash(long algo, const char *data, long n, long *len) {
  *len = digest2(algo, (const unsigned char *)data, (size_t)n, NULL, 0, result);
  return (const char *)result;
}

static int hmac(long algo, const unsigned char *key, size_t klen, const unsigned char *data, size_t n, unsigned char *out) {
  unsigned char k[64] = {0}, pad[64], inner[32];
  if (klen > 64) digest2(algo, key, klen, NULL, 0, k); else memcpy(k, key, klen);
  for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
  int ilen = digest2(algo, pad, 64, data, n, inner);
  for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
  return digest2(algo, pad, 64, inner, (size_t)ilen, out);
}

const char *mic_hmac(long algo, const char *key, long klen, const char *data, long n, long *len) {
  *len = hmac(algo, (const unsigned char *)key, (size_t)klen, (const unsigned char *)data, (size_t)n, result);
  return (const char *)result;
}

const char *mic_pbkdf2_sha256(const char *pw, long pwlen, const char *salt, long slen,
                              long iterations, long dklen, long *len) {
  if (dklen < 0) dklen = 0;
  if (dklen > (long)sizeof result) dklen = sizeof result;
  unsigned char msg[1024 + 4], u[32], t[32];
  long sl = slen > 1024 ? 1024 : slen;
  memcpy(msg, salt, (size_t)sl);
  for (long block = 1, done = 0; done < dklen; block++) {
    msg[sl] = (unsigned char)(block >> 24); msg[sl+1] = (unsigned char)(block >> 16);
    msg[sl+2] = (unsigned char)(block >> 8); msg[sl+3] = (unsigned char)block;
    hmac(0, (const unsigned char *)pw, (size_t)pwlen, msg, (size_t)sl + 4, u);
    memcpy(t, u, 32);
    for (long i = 1; i < iterations; i++) {
      hmac(0, (const unsigned char *)pw, (size_t)pwlen, u, 32, u);
      for (int j = 0; j < 32; j++) t[j] ^= u[j];
    }
    long take = dklen - done < 32 ? dklen - done : 32;
    memcpy(result + done, t, (size_t)take);
    done += take;
  }
  *len = dklen;
  return (const char *)result;
}

long mic_equal(const char *a, long alen, const char *b, long blen) {
  if (alen != blen) return 0;
  unsigned char d = 0;
  for (long i = 0; i < alen; i++) d |= (unsigned char)(a[i] ^ b[i]);
  return d == 0;
}
