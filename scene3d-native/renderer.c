// milang-scene3d: draws scene3d's scenes in windows of their own, with
// wgpu-native (WebGPU in C: Vulkan, Metal or DX12 underneath) and GLFW.
//
// A milang program starts it (scene3d-native's world, through
// world.process) and talks to it as a page's scene3d-web does: messages
// in on its standard input, messages out on its standard output.
//
// In: a line of JSON, {"kind": K, "data": D}. When D has "bin": n, n
// bytes follow the line: the numbers of a mesh or a buffer, packed.
//   scene.open (id; width; height; title)   a window ("scene.ready" back)
//   scene.mesh (id; name; np; nn; nc; ni)   + f32 positions normals colours, u32 indices
//   scene.draw (id; frame)    scene.skip (id)
//   scene.frames (id; name; on)    scene.pointer (id; name)
//   scene.buffer (id; name; layout; n)    + f64 a number, in layout order, no padding
//   scene.define (id; name; kernel): a kernel kept, to run by name
//   scene.run (id; kernel (or a defined one's name); from; out; n)
//   scene.read (id; name)     ("scene.data" back: id; name; layout; n; error; + f64s)
//   scene.pixel (id; x; y)    ("scene.pixel" back: id; x; y; rgba "r,g,b,a")
//   keys.listen (name)   keys.stop
// Out: a line of JSON for each message: "frame" (name; t; dt),
// "pointer" (name; type; x; y; buttons; pointerId), "key" (name; type;
// code; key), "scene.ready" (id; backend; error), "scene.data",
// "scene.pixel", "scene.closed" (id: its window was closed).
//
// MILANG_SCENE3D_DEBUG (set): each message, in and out, on stderr.
// --offscreen: no windows; each scene is drawn to a texture of its size
// (for tests: scene.pixel reads it).
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>

#include <GLFW/glfw3.h>
#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#include <windows.h>
#include <io.h>
#elif defined(__APPLE__)
#define GLFW_EXPOSE_NATIVE_COCOA
#include <objc/message.h>
#include <objc/runtime.h>
#include <poll.h>
#include <unistd.h>
#else
#define GLFW_EXPOSE_NATIVE_WAYLAND
#define GLFW_EXPOSE_NATIVE_X11
#include <poll.h>
#include <unistd.h>
#endif
#include <GLFW/glfw3native.h>

static void die(const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  fprintf(stderr, "milang-scene3d: "); vfprintf(stderr, fmt, ap); fprintf(stderr, "\n");
  va_end(ap); exit(1);
}
static void warn(const char *fmt, ...) {
  va_list ap; va_start(ap, fmt);
  fprintf(stderr, "milang-scene3d: "); vfprintf(stderr, fmt, ap); fprintf(stderr, "\n");
  va_end(ap);
}
static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) die("out of memory"); return p; }
static void *xcalloc(size_t n, size_t k) { void *p = calloc(n ? n : 1, k ? k : 1); if (!p) die("out of memory"); return p; }
static void *xrealloc(void *p, size_t n) { p = realloc(p, n ? n : 1); if (!p) die("out of memory"); return p; }
static char *xstrdup(const char *s) { size_t n = strlen(s); char *d = xmalloc(n + 1); memcpy(d, s, n + 1); return d; }

// ── strings ─────────────────────────────────────────────────────────
typedef struct { char *s; size_t n, cap; } SB;
static void sb_addn(SB *b, const char *s, size_t n) {
  if (b->n + n + 1 > b->cap) { b->cap = (b->n + n + 1) * 2; b->s = xrealloc(b->s, b->cap); }
  memcpy(b->s + b->n, s, n); b->n += n; b->s[b->n] = 0;
}
static void sb_add(SB *b, const char *s) { sb_addn(b, s, strlen(s)); }
static void sb_addf(SB *b, const char *fmt, ...) {
  char tmp[512]; va_list ap; va_start(ap, fmt);
  int n = vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
  if (n < (int)sizeof tmp) { sb_addn(b, tmp, (size_t)n); return; }
  char *big = xmalloc((size_t)n + 1); va_start(ap, fmt); vsnprintf(big, (size_t)n + 1, fmt, ap); va_end(ap);
  sb_addn(b, big, (size_t)n); free(big);
}
static char *sb_take(SB *b) { if (!b->s) return xstrdup(""); char *s = b->s; b->s = NULL; b->n = b->cap = 0; return s; }
static WGPUStringView SV(const char *s) { WGPUStringView v = { s, s ? strlen(s) : 0 }; return v; }

// ── JSON (what comes in): parsed into an arena, freed whole ─────────
typedef struct Arena { struct Arena *next; size_t used, cap; char data[]; } Arena;
static void *arena_alloc(Arena **a, size_t n) {
  n = (n + 15) & ~(size_t)15;
  if (!*a || (*a)->used + n > (*a)->cap) {
    size_t cap = n > 65536 ? n : 65536;
    Arena *c = xmalloc(sizeof(Arena) + cap); c->next = *a; c->used = 0; c->cap = cap; *a = c;
  }
  void *p = (*a)->data + (*a)->used; (*a)->used += n; return p;
}
static void arena_free(Arena *a) { while (a) { Arena *n = a->next; free(a); a = n; } }

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JK;
typedef struct J { JK k; double n; char *s; int len; struct J **items; char **keys; } J;
typedef struct { const char *p, *end; Arena **a; const char *err; } JP;
static J J_none = { J_NULL, 0, NULL, 0, NULL, NULL };
static void jws(JP *p) { while (p->p < p->end && (*p->p == ' ' || *p->p == '\t' || *p->p == '\n' || *p->p == '\r')) p->p++; }
static J *jnew(JP *p, JK k) { J *j = arena_alloc(p->a, sizeof(J)); memset(j, 0, sizeof *j); j->k = k; return j; }
static J *jvalue(JP *p);
static char *jstring(JP *p) {
  p->p++;  // "
  SB b = { 0 };
  while (p->p < p->end && *p->p != '"') {
    char c = *p->p++;
    if (c != '\\') { sb_addn(&b, &c, 1); continue; }
    if (p->p >= p->end) break;
    char e = *p->p++;
    switch (e) {
      case 'n': sb_add(&b, "\n"); break; case 't': sb_add(&b, "\t"); break; case 'r': sb_add(&b, "\r"); break;
      case 'b': sb_add(&b, "\b"); break; case 'f': sb_add(&b, "\f"); break;
      case 'u': {
        unsigned cp = 0;
        for (int i = 0; i < 4 && p->p < p->end; i++) { char h = *p->p++; cp = cp * 16 + (unsigned)(h <= '9' ? h - '0' : (h | 32) - 'a' + 10); }
        if (cp >= 0xD800 && cp < 0xDC00 && p->end - p->p >= 6 && p->p[0] == '\\' && p->p[1] == 'u') {
          unsigned lo = 0; p->p += 2;
          for (int i = 0; i < 4; i++) { char h = *p->p++; lo = lo * 16 + (unsigned)(h <= '9' ? h - '0' : (h | 32) - 'a' + 10); }
          cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        }
        char u[4]; int n;
        if (cp < 0x80) { u[0] = (char)cp; n = 1; }
        else if (cp < 0x800) { u[0] = (char)(0xC0 | cp >> 6); u[1] = (char)(0x80 | (cp & 63)); n = 2; }
        else if (cp < 0x10000) { u[0] = (char)(0xE0 | cp >> 12); u[1] = (char)(0x80 | (cp >> 6 & 63)); u[2] = (char)(0x80 | (cp & 63)); n = 3; }
        else { u[0] = (char)(0xF0 | cp >> 18); u[1] = (char)(0x80 | (cp >> 12 & 63)); u[2] = (char)(0x80 | (cp >> 6 & 63)); u[3] = (char)(0x80 | (cp & 63)); n = 4; }
        sb_addn(&b, u, (size_t)n); break;
      }
      default: sb_addn(&b, &e, 1);
    }
  }
  if (p->p >= p->end) { p->err = "an unfinished string"; }
  else p->p++;
  size_t n = b.n; char *s = arena_alloc(p->a, n + 1);
  if (n) memcpy(s, b.s, n);
  s[n] = 0; free(b.s); return s;
}
static J *jvalue(JP *p) {
  jws(p);
  if (p->p >= p->end) { p->err = "the end, for a value"; return &J_none; }
  char c = *p->p;
  if (c == '{' || c == '[') {
    int obj = c == '{'; p->p++;
    J *j = jnew(p, obj ? J_OBJ : J_ARR);
    int cap = 0;
    jws(p);
    if (p->p < p->end && *p->p == (obj ? '}' : ']')) { p->p++; return j; }
    for (;;) {
      char *key = NULL;
      if (obj) {
        jws(p);
        if (p->p >= p->end || *p->p != '"') { p->err = "a key"; return j; }
        key = jstring(p); jws(p);
        if (p->p >= p->end || *p->p != ':') { p->err = "a ':'"; return j; }
        p->p++;
      }
      J *v = jvalue(p);
      if (p->err) return j;
      if (j->len == cap) {
        int nc = cap ? cap * 2 : 8;
        J **ni = arena_alloc(p->a, sizeof(J *) * (size_t)nc); if (cap) memcpy(ni, j->items, sizeof(J *) * (size_t)cap); j->items = ni;
        if (obj) { char **nk = arena_alloc(p->a, sizeof(char *) * (size_t)nc); if (cap) memcpy(nk, j->keys, sizeof(char *) * (size_t)cap); j->keys = nk; }
        cap = nc;
      }
      if (obj) j->keys[j->len] = key;
      j->items[j->len++] = v;
      jws(p);
      if (p->p < p->end && *p->p == ',') { p->p++; continue; }
      if (p->p < p->end && *p->p == (obj ? '}' : ']')) { p->p++; return j; }
      p->err = obj ? "a ',' or '}'" : "a ',' or ']'"; return j;
    }
  }
  if (c == '"') { J *j = jnew(p, J_STR); j->s = jstring(p); j->len = (int)strlen(j->s); return j; }
  if (!strncmp(p->p, "true", 4)) { p->p += 4; J *j = jnew(p, J_BOOL); j->n = 1; return j; }
  if (!strncmp(p->p, "false", 5)) { p->p += 5; return jnew(p, J_BOOL); }
  if (!strncmp(p->p, "null", 4)) { p->p += 4; return jnew(p, J_NULL); }
  char *e; double d = strtod(p->p, &e);
  if (e == p->p) { p->err = "a value"; return &J_none; }
  p->p = e; J *j = jnew(p, J_NUM); j->n = d; return j;
}
static J *jparse(const char *s, size_t n, Arena **a, const char **err) {
  JP p = { s, s + n, a, NULL };
  J *j = jvalue(&p);
  *err = p.err; return j;
}
static J *jget(J *o, const char *k) {
  if (o && o->k == J_OBJ) for (int i = 0; i < o->len; i++) if (!strcmp(o->keys[i], k)) return o->items[i];
  return &J_none;
}
static int jhas(J *o, const char *k) { return jget(o, k) != &J_none; }
static double jnum(J *v, double d) { return v->k == J_NUM || v->k == J_BOOL ? v->n : d; }
static int jtrue(J *v) { return (v->k == J_BOOL || v->k == J_NUM) && v->n != 0; }
static const char *jstr(J *v) { return v->k == J_STR ? v->s : ""; }
static J *jat(J *v, int i) { return (v->k == J_ARR || v->k == J_OBJ) && i < v->len ? v->items[i] : &J_none; }
// (a vector: a list, or a record's fields in order)
static void jvec(J *v, float *out, int n, float d) { for (int i = 0; i < n; i++) out[i] = (float)jnum(jat(v, i), d); }
// (all the numbers in v, depth first)
static void jflat(J *v, float *out, int *n, int max) {
  if (v->k == J_NUM || v->k == J_BOOL) { if (*n < max) out[(*n)++] = (float)v->n; }
  else if (v->k == J_ARR || v->k == J_OBJ) for (int i = 0; i < v->len; i++) jflat(v->items[i], out, n, max);
}

// ── out: messages, one line each ────────────────────────────────────
static void out_str(SB *b, const char *s) {
  sb_add(b, "\"");
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c == '"' || c == '\\') { char e[2] = { '\\', (char)c }; sb_addn(b, e, 2); }
    else if (c < 32) sb_addf(b, "\\u%04x", c);
    else sb_addn(b, (const char *)&c, 1);
  }
  sb_add(b, "\"");
}
static void jwrite(SB *b, J *v) {
  switch (v->k) {
    case J_NULL: sb_add(b, "null"); break;
    case J_BOOL: sb_add(b, v->n ? "true" : "false"); break;
    case J_NUM: sb_addf(b, "%.17g", v->n); break;
    case J_STR: out_str(b, v->s); break;
    default:
      sb_add(b, v->k == J_ARR ? "[" : "{");
      for (int i = 0; i < v->len; i++) {
        if (i) sb_add(b, ",");
        if (v->k == J_OBJ) { out_str(b, v->keys[i]); sb_add(b, ":"); }
        jwrite(b, v->items[i]);
      }
      sb_add(b, v->k == J_ARR ? "]" : "}");
  }
}
static double secs(void);
static int debug;  // (MILANG_SCENE3D_DEBUG: each message's start, in and out, on stderr)
static void post_raw(SB *b, const void *bin, size_t n) {
  if (debug) fprintf(stderr, "milang-scene3d %.3f out: %.*s\n", secs(), (int)(b->n > 160 ? 160 : b->n), b->s);
  fwrite(b->s, 1, b->n, stdout); fputc('\n', stdout);
  if (n) fwrite(bin, 1, n, stdout);
  fflush(stdout); free(b->s); b->s = NULL; b->n = b->cap = 0;
}

// ── matrices (column-major), as scene3d-web's ───────────────────────
static void mmul(const float *a, const float *b, float *o) {
  float t[16];
  for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) { float s = 0; for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k]; t[c * 4 + r] = s; }
  memcpy(o, t, sizeof t);
}
static void v3norm(float *a) { float l = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); if (l == 0) l = 1; a[0] /= l; a[1] /= l; a[2] /= l; }
static void v3cross(const float *a, const float *b, float *o) { float t[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] }; memcpy(o, t, sizeof t); }
static float v3dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void lookAt(const float *eye, const float *target, const float *up, float *m) {
  float z[3] = { eye[0] - target[0], eye[1] - target[1], eye[2] - target[2] }, x[3], y[3];
  v3norm(z); v3cross(up, z, x); v3norm(x); v3cross(z, x, y);
  float r[16] = { x[0], y[0], z[0], 0, x[1], y[1], z[1], 0, x[2], y[2], z[2], 0, -v3dot(x, eye), -v3dot(y, eye), -v3dot(z, eye), 1 };
  memcpy(m, r, sizeof r);
}
static void perspective(float fov, float aspect, float near, float far, float *m) {
  float f = 1.0f / tanf(fov * 3.14159265358979f / 360.0f), nf = 1.0f / (near - far);
  float r[16] = { f / aspect, 0, 0, 0, 0, f, 0, 0, 0, 0, far * nf, -1, 0, 0, far * near * nf, 0 };
  memcpy(m, r, sizeof r);
}
// (no perspective: h above and below, 0 near to 1 far, as perspective's)
static void orthographic(float h, float aspect, float near, float far, float *m) {
  float nf = 1.0f / (near - far);
  float r[16] = { 1.0f / (h * aspect), 0, 0, 0, 0, 1.0f / h, 0, 0, 0, 0, nf, 0, 0, 0, near * nf, 1 };
  memcpy(m, r, sizeof r);
}
static void modelOf(const float *p, const float *r, const float *s, float *m) {
  float cy = cosf(r[0]), sy = sinf(r[0]), cx = cosf(r[1]), sx = sinf(r[1]), cz = cosf(r[2]), sz = sinf(r[2]);
  float Ry[16] = { cy, 0, -sy, 0, 0, 1, 0, 0, sy, 0, cy, 0, 0, 0, 0, 1 };
  float Rx[16] = { 1, 0, 0, 0, 0, cx, sx, 0, 0, -sx, cx, 0, 0, 0, 0, 1 };
  float Rz[16] = { cz, sz, 0, 0, -sz, cz, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
  float S[16] = { s[0], 0, 0, 0, 0, s[1], 0, 0, 0, 0, s[2], 0, 0, 0, 0, 1 };
  float T[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, p[0], p[1], p[2], 1 };
  mmul(T, Ry, m); mmul(m, Rx, m); mmul(m, Rz, m); mmul(m, S, m);
}

// ── buffers' elements: their layout (WGSL's, in storage) ────────────
typedef struct Lay {
  char k; int n;                                   // f i u v m s; n: of v, m
  char e;                                          // v: its elements' kind, f i u
  int nf; char **names; struct Lay **fl; int *at;  // s: fields, and where each is
  int align, size, col;                            // col: of m, a column's stride
} Lay;
static int roundUp(int x, int a) { return (x + a - 1) / a * a; }
static int hasSubgroups, hasF16, hasF32Filter;   // (the device's optional features)
// (an f32 as an f16's bits, rounded to the nearest even; and back)
static uint16_t to_half(float f) {
  uint32_t x; memcpy(&x, &f, 4);
  uint32_t sign = (x >> 16) & 0x8000u, e = (x >> 23) & 0xffu, m = x & 0x7fffffu;
  if (e == 0xff) return (uint16_t)(sign | 0x7c00u | (m ? 0x200u : 0));
  int ee = (int)e - 127 + 15;
  if (ee >= 31) return (uint16_t)(sign | 0x7c00u);
  if (ee <= 0) {
    if (ee < -10) return (uint16_t)sign;
    m |= 0x800000u; int sh = 14 - ee;
    uint32_t h = m >> sh, rem = m & ((1u << sh) - 1), half = 1u << (sh - 1);
    if (rem > half || (rem == half && (h & 1))) h++;
    return (uint16_t)(sign | h);
  }
  uint32_t h = ((uint32_t)ee << 10) | (m >> 13), rem = m & 0x1fffu;
  if (rem > 0x1000u || (rem == 0x1000u && (h & 1))) h++;
  return (uint16_t)(sign | h);
}
static float from_half(uint16_t h) {
  uint32_t sign = (uint32_t)(h & 0x8000u) << 16, e = (h >> 10) & 0x1fu, m = h & 0x3ffu, x;
  if (e == 0) { if (!m) x = sign; else { int k = -1; do { k++; m <<= 1; } while (!(m & 0x400u)); x = sign | ((uint32_t)(127 - 15 - k) << 23) | ((m & 0x3ffu) << 13); } }
  else if (e == 31) x = sign | 0x7f800000u | (m << 13);
  else x = sign | ((e - 15 + 127) << 23) | (m << 13);
  float f; memcpy(&f, &x, 4); return f;
}
static void lay_store(Lay *L) {
  switch (L->k) {
    case 'f': case 'i': case 'u': L->align = 4; L->size = 4; break;
    case 'h': L->align = 2; L->size = 2; break;
    case 'v': if (L->e == 'h') { L->align = L->n == 2 ? 4 : 8; L->size = L->n * 2; } else { L->align = L->n == 2 ? 8 : 16; L->size = L->n * 4; } break;
    case 'm': { int ca = L->n == 2 ? 8 : 16; L->col = roundUp(L->n * 4, ca); L->align = ca; L->size = L->col * L->n; break; }
    default: {
      int off = 0, align = 4;
      for (int i = 0; i < L->nf; i++) {
        Lay *f = L->fl[i];
        off = roundUp(off, f->align); if (f->align > align) align = f->align;
        L->at[i] = off; off += f->size;
      }
      L->align = align; L->size = roundUp(off, align);
    }
  }
}
static Lay *lay_of(J *j) {
  Lay *L = xcalloc(1, sizeof(Lay));
  const char *k = jstr(jget(j, "k"));
  L->k = k[0] ? k[0] : 'f'; L->n = (int)jnum(jget(j, "n"), 1);
  const char *e = jstr(jget(j, "e")); L->e = e[0] ? e[0] : 'f';
  // (f16s, f32s where the device has none)
  if (!hasF16 && L->k == 'h') L->k = 'f';
  if (!hasF16 && L->e == 'h') L->e = 'f';
  if (L->k == 's') {
    J *fs = jget(j, "fields");
    L->nf = fs->len; L->names = xcalloc((size_t)L->nf, sizeof(char *)); L->fl = xcalloc((size_t)L->nf, sizeof(Lay *)); L->at = xcalloc((size_t)L->nf, sizeof(int));
    for (int i = 0; i < L->nf; i++) { L->names[i] = xstrdup(jstr(jget(fs->items[i], "name"))); L->fl[i] = lay_of(jget(fs->items[i], "l")); }
  } else if (L->k != 'f' && L->k != 'h' && L->k != 'i' && L->k != 'u' && L->k != 'v' && L->k != 'm') die("a buffer layout of kind %s", k);
  lay_store(L);
  return L;
}
static Lay *lay_clone(Lay *L) {
  Lay *c = xcalloc(1, sizeof(Lay)); *c = *L;
  if (L->k == 's') {
    c->names = xcalloc((size_t)L->nf, sizeof(char *)); c->fl = xcalloc((size_t)L->nf, sizeof(Lay *)); c->at = xcalloc((size_t)L->nf, sizeof(int));
    for (int i = 0; i < L->nf; i++) { c->names[i] = xstrdup(L->names[i]); c->fl[i] = lay_clone(L->fl[i]); c->at[i] = L->at[i]; }
  }
  return c;
}
static void lay_free(Lay *L) {
  if (!L) return;
  for (int i = 0; i < L->nf; i++) { free(L->names[i]); lay_free(L->fl[i]); }
  free(L->names); free(L->fl); free(L->at); free(L);
}
static int lay_stride(Lay *L) { return roundUp(L->size, L->align); }
// (how many numbers an element is, unpadded)
static int lay_count(Lay *L) {
  if (L->k == 'f' || L->k == 'h' || L->k == 'i' || L->k == 'u') return 1;
  if (L->k == 'v') return L->n;
  if (L->k == 'm') return L->n * L->n;
  int c = 0; for (int i = 0; i < L->nf; i++) c += lay_count(L->fl[i]); return c;
}
// (what two layouts' bytes have in common: their kinds, not their names)
static void lay_sig(Lay *L, SB *b) {
  if (L->k != 's') { sb_addf(b, "%c%d", L->k, L->n); if (L->k == 'v' && L->e != 'f') sb_addf(b, "%c", L->e); return; }
  sb_add(b, "s(");
  for (int i = 0; i < L->nf; i++) { if (i) sb_add(b, ","); lay_sig(L->fl[i], b); }
  sb_add(b, ")");
}
// one element: from numbers (*k on), into bytes at at; and back
static void lay_pack(Lay *L, const double *xs, int *k, uint8_t *out, int at) {
  switch (L->k) {
    case 'f': { float f = (float)xs[(*k)++]; memcpy(out + at, &f, 4); break; }
    case 'h': { uint16_t h = to_half((float)xs[(*k)++]); memcpy(out + at, &h, 2); break; }
    case 'i': { int32_t i = (int32_t)xs[(*k)++]; memcpy(out + at, &i, 4); break; }
    case 'u': { uint32_t u = (uint32_t)(int64_t)xs[(*k)++]; memcpy(out + at, &u, 4); break; }
    case 'v': for (int c = 0; c < L->n; c++) {
      if (L->e == 'h') { uint16_t h = to_half((float)xs[(*k)++]); memcpy(out + at + 2 * c, &h, 2); }
      else if (L->e == 'f') { float f = (float)xs[(*k)++]; memcpy(out + at + 4 * c, &f, 4); }
      else { uint32_t u = (uint32_t)(int64_t)xs[(*k)++]; memcpy(out + at + 4 * c, &u, 4); }
    } break;
    case 'm': for (int c = 0; c < L->n; c++) for (int r = 0; r < L->n; r++) { float f = (float)xs[(*k)++]; memcpy(out + at + c * L->col + 4 * r, &f, 4); } break;
    default: for (int i = 0; i < L->nf; i++) lay_pack(L->fl[i], xs, k, out, at + L->at[i]);
  }
}
static void lay_unpack(Lay *L, const uint8_t *in, int at, double *xs, int *k) {
  switch (L->k) {
    case 'f': { float f; memcpy(&f, in + at, 4); xs[(*k)++] = f; break; }
    case 'h': { uint16_t h; memcpy(&h, in + at, 2); xs[(*k)++] = from_half(h); break; }
    case 'i': { int32_t i; memcpy(&i, in + at, 4); xs[(*k)++] = i; break; }
    case 'u': { uint32_t u; memcpy(&u, in + at, 4); xs[(*k)++] = u; break; }
    case 'v': for (int c = 0; c < L->n; c++) {
      if (L->e == 'h') { uint16_t h; memcpy(&h, in + at + 2 * c, 2); xs[(*k)++] = from_half(h); }
      else if (L->e == 'i') { int32_t i; memcpy(&i, in + at + 4 * c, 4); xs[(*k)++] = i; }
      else if (L->e == 'u') { uint32_t u; memcpy(&u, in + at + 4 * c, 4); xs[(*k)++] = u; }
      else { float f; memcpy(&f, in + at + 4 * c, 4); xs[(*k)++] = f; }
    } break;
    case 'm': for (int c = 0; c < L->n; c++) for (int r = 0; r < L->n; r++) { float f; memcpy(&f, in + at + c * L->col + 4 * r, 4); xs[(*k)++] = f; } break;
    default: for (int i = 0; i < L->nf; i++) lay_unpack(L->fl[i], in, at + L->at[i], xs, k);
  }
}
static void lay_json(Lay *L, SB *b) {
  if (L->k != 's') { sb_addf(b, "{\"k\":\"%c\",\"n\":%d,\"e\":\"%c\",\"fields\":[]}", L->k == 'h' ? 'f' : L->k, L->n, L->e == 'h' ? 'f' : L->e); return; }
  sb_add(b, "{\"k\":\"s\",\"n\":0,\"fields\":[");
  for (int i = 0; i < L->nf; i++) { if (i) sb_add(b, ","); sb_add(b, "{\"name\":"); out_str(b, L->names[i]); sb_add(b, ",\"l\":"); lay_json(L->fl[i], b); sb_add(b, "}"); }
  sb_add(b, "]}");
}

// ── an item's own stages' uniforms: their layout (a uniform buffer's) ──
typedef struct { const char *wgsl; int align, size, n; } UType;
static int utype(const char *ty, UType *t) {
  static const struct { const char *ty; UType t; } T[] = {
    { "float", { "f32", 4, 4, 1 } }, { "int", { "i32", 4, 4, 1 } }, { "vec2", { "vec2f", 8, 8, 2 } },
    { "vec3", { "vec3f", 16, 12, 3 } }, { "vec4", { "vec4f", 16, 16, 4 } }, { "mat2", { "mat2x2f", 8, 16, 4 } },
    { "mat3", { "mat3x3f", 16, 48, 12 } }, { "mat4", { "mat4x4f", 16, 64, 16 } } };
  for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) if (!strcmp(T[i].ty, ty)) { *t = T[i].t; return 1; }
  return 0;
}
// (own: a list of (name; ty; val); offs[i] each one's byte offset; the size,
// or -1 with err)
static int own_layout(J **own, int n, int *offs, const char **err) {
  int off = 0;
  for (int i = 0; i < n; i++) {
    UType t;
    if (!utype(jstr(jget(own[i], "ty")), &t)) { *err = "a uniform of a type scene3d does not know"; return -1; }
    off = roundUp(off, t.align); if (offs) offs[i] = off; off += t.size;
  }
  int size = roundUp(off, 16);
  if (size > 256) { *err = "an item's own uniforms take more than 256 bytes"; return -1; }
  return size;
}
static void own_pack(J **own, int n, uint8_t *out) {
  int offs[64]; const char *err;
  if (n > 64 || own_layout(own, n, offs, &err) < 0) return;
  for (int i = 0; i < n; i++) {
    UType t = { 0 }; utype(jstr(jget(own[i], "ty")), &t);
    J *v = jget(own[i], "val");
    if (!strcmp(t.wgsl, "i32")) { int32_t x = (int32_t)jnum(v, 0); memcpy(out + offs[i], &x, 4); }
    else if (t.n == 12) { float f[16] = { 0 }; int k = 0; jflat(v, f, &k, 9); for (int c = 0; c < 3; c++) memcpy(out + offs[i] + 16 * c, f + 3 * c, 12); }
    else { float f[16] = { 0 }; int k = 0; jflat(v, f, &k, t.n); memcpy(out + offs[i], f, 4 * (size_t)t.n); }
  }
}
static void own_wgsl(SB *b, J **own, int n, int group) {
  int offs[64]; const char *err;
  if (!n || n > 64 || own_layout(own, n, offs, &err) < 0) return;
  sb_add(b, "struct MgU {");
  for (int i = 0; i < n; i++) { UType t = { 0 }; utype(jstr(jget(own[i], "ty")), &t); sb_addf(b, " u_%s: %s,", jstr(jget(own[i], "name")), t.wgsl); }
  sb_add(b, " }\n");
  sb_addf(b, "@group(%d) @binding(0) var<uniform> mgu: MgU;\n", group);
}

// ── an item's stages, in WGSL (as scene3d-web's wgslOf) ─────────────
typedef struct { J *it, *vert, *shade, *inst, *attrs; J *own[64]; int nown; const char *cull; J *tex[8]; int ntex; } Item;
static void item_of(J *it, Item *o) {
  memset(o, 0, sizeof *o);
  o->it = it; o->vert = jhas(it, "vert") ? jget(it, "vert") : NULL; o->shade = jhas(it, "shade") ? jget(it, "shade") : NULL;
  o->inst = jhas(it, "inst") ? jget(it, "inst") : NULL;
  o->attrs = o->vert && jhas(it, "attrs") ? jget(it, "attrs") : NULL;
  o->cull = jstr(jget(it, "cull"))[0] ? jstr(jget(it, "cull")) : "none";
  // (the textures its stages read, once each)
  J *ts[2] = { o->vert ? jget(o->vert, "textures") : NULL, o->shade ? jget(o->shade, "textures") : NULL };
  for (int s = 0; s < 2; s++) if (ts[s]) for (int i = 0; i < ts[s]->len && o->ntex < 8; i++) {
    int seen = 0;
    for (int k = 0; k < o->ntex; k++) if (!strcmp(jstr(jget(o->tex[k], "name")), jstr(jget(ts[s]->items[i], "name")))) seen = 1;
    if (!seen) o->tex[o->ntex++] = ts[s]->items[i];
  }
  J *srcs[2] = { o->vert ? jget(o->vert, "uniforms") : NULL, o->shade ? jget(o->shade, "uniforms") : NULL };
  for (int s = 0; s < 2; s++) if (srcs[s]) for (int i = 0; i < srcs[s]->len && o->nown < 64; i++) o->own[o->nown++] = srcs[s]->items[i];
}
static char *item_key(Item *it) {
  SB b = { 0 };
  for (int i = 0; i < it->ntex; i++) sb_addf(&b, "%s,", jstr(jget(it->tex[i], "id")));
  sb_addf(&b, "|%s|", it->cull);
  if (it->attrs) for (int i = 0; i < it->attrs->len; i++) sb_addf(&b, "%s%d,", jstr(jget(it->attrs->items[i], "id")), (int)jnum(jget(it->attrs->items[i], "k"), 1));
  sb_add(&b, "|");
  if (it->inst) sb_addf(&b, "%s:%s|", jstr(jget(it->inst, "ty")), jstr(jget(it->inst, "pos")));
  if (it->vert) sb_add(&b, jstr(jget(it->vert, "wgsl")));
  sb_add(&b, "|");
  if (it->shade) sb_addf(&b, "%s|%d|%d%d%d", jstr(jget(it->shade, "wgsl")), (int)jnum(jget(it->shade, "n"), 3),
                         (int)jnum(jget(it->shade, "whole"), 1), jtrue(jget(it->shade, "depth")), jtrue(jget(it->shade, "discard")));
  sb_add(&b, "|");
  for (int i = 0; i < it->nown; i++) sb_addf(&b, "%s%s:%s", i ? "," : "", jstr(jget(it->own[i], "name")), jstr(jget(it->own[i], "ty")));
  return sb_take(&b);
}
static const char *WGSL_U =
  "\nstruct U { mvp: mat4x4f, model: mat4x4f, color: vec4f, light: vec4f, lightColor: vec4f, fog: vec4f, fogRange: vec4f, eye: vec4f,\n"
  "           view: mat4x4f, proj: mat4x4f, lights: array<vec4f, 8> };\n"
  "@group(0) @binding(0) var<uniform> u: U;\n"
  // (light k at w: the way it shines there, and its colour there; each
  // light a vec4 where (w: 0 none, 1 from far away (xyz along), 2 at xyz)
  // and its colour (rgb) and range (w))
  "fn mg_ldir(k: i32, w: vec3f) -> vec3f {\n  let a = u.lights[2 * k];\n  let d = w - a.xyz;\n"
  "  if (a.w > 1.5) { return select(vec3f(0.0, -1.0, 0.0), d / sqrt(dot(d, d)), dot(d, d) > 1e-12); }\n  return a.xyz;\n}\n"
  "fn mg_lcol(k: i32, w: vec3f) -> vec3f {\n  let a = u.lights[2 * k];\n  let b = u.lights[2 * k + 1];\n"
  "  if (a.w < 0.5) { return vec3f(0.0); }\n  if (a.w < 1.5) { return b.rgb; }\n"
  "  let r2 = max(dot(w - a.xyz, w - a.xyz), 1e-4);\n  var f = 1.0 / r2;\n"
  "  if (b.w > 0.0) { let q = r2 / (b.w * b.w); let t = clamp(1.0 - q * q, 0.0, 1.0); f = f * t * t; }\n"
  "  return b.rgb * f;\n}\n";
static void wgsl_vo(SB *b, J *vert) {
  sb_add(b, "struct VO { @builtin(position) pos: vec4f, @location(0) n: vec3f, @location(1) c: vec4f, @location(2) w: vec3f");
  if (vert) {
    J *outs = jget(vert, "outs"); int loc = 3;
    for (int i = 0; i < outs->len; i++) {
      J *o = outs->items[i];
      if (jtrue(jget(o, "std"))) continue;
      sb_addf(b, ", @location(%d) %sx%s: %s", loc++, jtrue(jget(o, "flat")) ? "@interpolate(flat) " : "", jstr(jget(o, "id")), jstr(jget(o, "wgsl")));
    }
  }
  sb_add(b, " };\n");
}
static void wgsl_tex(SB *b, Item *it, const char *kinds) {
  for (int i = 0; i < it->ntex; i++) {
    const char *id = jstr(jget(it->tex[i], "id")), *n = id + 6;   // (mgtex_<name>)
    if (kinds[i] == 'd') {
      sb_addf(b, "@group(3) @binding(%d) var %s: texture_depth_2d;\n@group(3) @binding(%d) var mgsamp_%s: sampler_comparison;\n", 2 * i, id, 2 * i + 1, n);
      sb_addf(b, "@group(3) @binding(%d) var<uniform> mgvp_%s: mat4x4f;\n", 16 + i, n);
      // (how much p is lit: its depth from the camera, compared with the
      // texture's, blended between texels; off the texture, lit)
      sb_addf(b, "fn mg_shadow_%s(p: vec3f) -> f32 {\n  let c = mgvp_%s * vec4f(p, 1.0);\n  let q = c.xyz / c.w;\n"
                 "  let uv = vec2f(q.x * 0.5 + 0.5, 0.5 - q.y * 0.5);\n"
                 "  let d = textureSampleCompareLevel(%s, mgsamp_%s, clamp(uv, vec2f(0.0), vec2f(1.0)), q.z);\n"
                 "  return select(1.0, d, c.w > 0.0 && all(uv >= vec2f(0.0)) && all(uv <= vec2f(1.0)) && q.z <= 1.0);\n}\n", n, n, id, n);
    } else sb_addf(b, "@group(3) @binding(%d) var %s: texture_2d<f32>;\n@group(3) @binding(%d) var mgsamp_%s: sampler;\n", 2 * i, id, 2 * i + 1, n);
  }
}
// (the locations a shading function gives colours for: 0, and its
// color1..color3's)
static int outs_of(Item *it, int k) {
  if (k == 0) return 1;
  J *more = it->shade ? jget(it->shade, "more") : &J_none;
  for (int i = 0; i < more->len; i++) if ((int)jnum(jget(more->items[i], "k"), 0) == k) return 1;
  return 0;
}
static void wgsl_of(Item *it, const char *kinds, char **vs, char **fs) {
  SB v = { 0 }, f = { 0 };
  J *vert = it->vert, *shade = it->shade, *inst = it->inst;
  sb_add(&v, WGSL_U); wgsl_vo(&v, vert); wgsl_tex(&v, it, kinds);
  if (inst) {
    if (!vert) { sb_add(&v, jstr(jget(inst, "decls"))); sb_add(&v, "\n"); }
    sb_addf(&v, "@group(2) @binding(0) var<storage, read> mgi: array<%s>;\n", jstr(jget(inst, "ty")));
  }
  if (vert) { own_wgsl(&v, it->own, it->nown, 1); sb_add(&v, jstr(jget(vert, "wgsl"))); }
  sb_add(&v,
    "\n@vertex fn vs(@location(0) p: vec3f, @location(1) n: vec3f, @location(2) c: vec3f, @builtin(vertex_index) vi: u32,\n"
    "              @builtin(instance_index) ii: u32");
  if (it->attrs) for (int i = 0; i < it->attrs->len; i++) {
    int k = (int)jnum(jget(it->attrs->items[i], "k"), 1);
    if (k == 1) sb_addf(&v, ", @location(%d) a%s: f32", 3 + i, jstr(jget(it->attrs->items[i], "id")));
    else sb_addf(&v, ", @location(%d) a%s: vec%df", 3 + i, jstr(jget(it->attrs->items[i], "id")), k);
  }
  sb_add(&v, ") -> VO {\n"
    "  var o: VO;\n"
    "  o.pos = u.mvp * vec4f(p, 1.0);\n"
    "  o.n = (u.model * vec4f(n, 0.0)).xyz;\n"
    "  o.c = vec4f(c, 1.0) * u.color;\n"
    "  o.w = (u.model * vec4f(p, 1.0)).xyz;\n");
  if (inst && !vert && jstr(jget(inst, "pos"))[0])
    sb_addf(&v, "  let e = mgi[ii];\n  o.w = o.w + %s;\n  o.pos = u.proj * (u.view * vec4f(o.w, 1.0));\n", jstr(jget(inst, "pos")));
  if (vert) {
    sb_addf(&v, "  let r = mg_vertex(Vertex(p, n, o.c, i32(vi), u.model, u.view, u.proj, u.eye.xyz%s", inst ? ", mgi[ii], i32(ii)" : "");
    if (it->attrs) for (int i = 0; i < it->attrs->len; i++) sb_addf(&v, ", a%s", jstr(jget(it->attrs->items[i], "id")));
    sb_add(&v, "));\n");
    if (jtrue(jget(vert, "whole"))) sb_add(&v, "  o.pos = r;\n");
    else {
      sb_add(&v, "  o.pos = r.mclip;\n");
      J *outs = jget(vert, "outs");
      for (int i = 0; i < outs->len; i++) {
        J *o = outs->items[i]; const char *name = jstr(jget(o, "name")), *id = jstr(jget(o, "id"));
        if (jtrue(jget(o, "std"))) sb_addf(&v, "  o.%s = r.m%s;\n", !strcmp(name, "pos") ? "w" : !strcmp(name, "normal") ? "n" : "c", id);
        else sb_addf(&v, "  o.x%s = r.m%s;\n", id, id);
      }
    }
  }
  sb_add(&v, "  return o;\n}");

  sb_add(&f, WGSL_U); wgsl_vo(&f, vert); wgsl_tex(&f, it, kinds);
  sb_add(&f,
    "\nfn mg_fog(c: vec3f, w: vec3f) -> vec3f {\n"
    "  var rgb = c;\n"
    "  if (u.fog.w > 0.5) {\n"
    "    let f = clamp((distance(w, u.eye.xyz) - u.fogRange.x) / max(u.fogRange.y - u.fogRange.x, 0.001), 0.0, 1.0);\n"
    "    rgb = mix(rgb, u.fog.rgb, f);\n"
    "  }\n"
    "  return rgb;\n"
    "}\n");
  if (shade) {
    own_wgsl(&f, it->own, it->nown, 1);
    // (a shading function's colour: of its result, or the record's color;
    // and its depth, and whether it is discarded)
    int depth = jtrue(jget(shade, "depth")), discard = jtrue(jget(shade, "discard"));
    J *more = jget(shade, "more"); int fo = depth || more->len;
    const char *col = jhas(shade, "whole") && jnum(jget(shade, "whole"), 1) == 0 ? "r.mcolor" : "r";
    sb_add(&f, jstr(jget(shade, "wgsl")));
    if (fo) {
      sb_add(&f, "\nstruct FO { @location(0) c: vec4f, ");
      for (int i = 0; i < more->len; i++) sb_addf(&f, "@location(%d) c%d: vec4f, ", (int)jnum(jget(more->items[i], "k"), 1), (int)jnum(jget(more->items[i], "k"), 1));
      sb_add(&f, depth ? "@builtin(frag_depth) d: f32 }" : "}");
    }
    sb_addf(&f, "\n@fragment fn fs(i: VO, @builtin(front_facing) ff: bool) -> %s {\n"
               "  let s = Surface(i.w, normalize(i.n), i.c, u.eye.xyz, mg_ldir(0, i.w), mg_lcol(0, i.w), u.lightColor.w, ff, i.pos.xyz, u.view, u.proj,\n"
               "    Light(mg_ldir(0, i.w), mg_lcol(0, i.w)), Light(mg_ldir(1, i.w), mg_lcol(1, i.w)), Light(mg_ldir(2, i.w), mg_lcol(2, i.w)), Light(mg_ldir(3, i.w), mg_lcol(3, i.w))",
               fo ? "FO" : "@location(0) vec4f");
    J *ex = jget(shade, "extras");
    for (int i = 0; i < ex->len; i++) sb_addf(&f, ", i.x%s", jstr(ex->items[i]));
    sb_add(&f, ");\n  let r = mg_shade(s);");
    if (discard) sb_add(&f, "\n  if (r.mdiscard) { discard; }");
    if ((int)jnum(jget(shade, "n"), 3) == 4) sb_addf(&f, "\n  let c = vec4f(mg_fog(%s.rgb, i.w), %s.a);", col, col);
    else sb_addf(&f, "\n  let c = vec4f(mg_fog(%s, i.w), i.c.a);", col);
    if (fo) {
      sb_add(&f, "\n  return FO(c");
      for (int i = 0; i < more->len; i++) {
        const char *id = jstr(jget(more->items[i], "id"));
        if ((int)jnum(jget(more->items[i], "n"), 4) == 4) sb_addf(&f, ", r.m%s", id); else sb_addf(&f, ", vec4f(r.m%s, 1.0)", id);
      }
      sb_add(&f, depth ? ", r.mdepth);\n}" : ");\n}");
    } else sb_add(&f, "\n  return c;\n}");
  } else {
    sb_add(&f,
      "\n@fragment fn fs(i: VO) -> @location(0) vec4f {\n"
      "  var rgb = i.c.rgb;\n"
      "  if (u.light.w > 0.5) {\n"
      "    let n = normalize(i.n);\n    var l = vec3f(u.lightColor.w);\n"
      "    for (var k = 0; k < 4; k++) { l = l + max(dot(n, -mg_ldir(k, i.w)), 0.0) * mg_lcol(k, i.w); }\n"
      "    rgb = rgb * l;\n"
      "  }\n"
      "  return vec4f(mg_fog(rgb, i.w), i.c.a);\n"
      "}");
  }
  *vs = sb_take(&v); *fs = sb_take(&f);
}

// ── the GPU ─────────────────────────────────────────────────────────
#define SAMPLES 4
static WGPUInstance instance;
static WGPUAdapter adapter;
static WGPUDevice device;
static WGPUQueue queue;
static WGPULimits limits;
static WGPUBindGroupLayout layout0, layout1, layout2, layoutNone;
static WGPUBindGroup bindNone;
static WGPUSampler sampler;   // (textures read: one, linear, clamped)
static int offscreen;
static const char *gpuError;  // why there is no device

static void onAdapter(WGPURequestAdapterStatus st, WGPUAdapter a, WGPUStringView msg, void *u1, void *u2) {
  (void)u2; if (st == WGPURequestAdapterStatus_Success) *(WGPUAdapter *)u1 = a;
  else warn("no adapter: %.*s", (int)msg.length, msg.data ? msg.data : "");
}
static void onDevice(WGPURequestDeviceStatus st, WGPUDevice d, WGPUStringView msg, void *u1, void *u2) {
  (void)u2; if (st == WGPURequestDeviceStatus_Success) *(WGPUDevice *)u1 = d;
  else warn("no device: %.*s", (int)msg.length, msg.data ? msg.data : "");
}
static void onError(WGPUDevice const *d, WGPUErrorType ty, WGPUStringView msg, void *u1, void *u2) {
  (void)d; (void)u1; (void)u2;
  fprintf(stderr, "milang-scene3d (webgpu, error %d): %.*s\n", (int)ty, (int)msg.length, msg.data ? msg.data : "");
}
static void onLost(WGPUDevice const *d, WGPUDeviceLostReason r, WGPUStringView msg, void *u1, void *u2) {
  (void)d; (void)u1; (void)u2;
  if (r != WGPUDeviceLostReason_Destroyed) fprintf(stderr, "milang-scene3d: device lost: %.*s\n", (int)msg.length, msg.data ? msg.data : "");
}
static WGPUBindGroupLayout uniformLayout(WGPUShaderStage vis, WGPUBufferBindingType ty, int dyn) {
  WGPUBindGroupLayoutEntry e = { 0 };
  e.binding = 0; e.visibility = vis; e.buffer.type = ty; e.buffer.hasDynamicOffset = dyn;
  WGPUBindGroupLayoutDescriptor d = { 0 }; d.entryCount = 1; d.entries = &e;
  return wgpuDeviceCreateBindGroupLayout(device, &d);
}
// (the device, made with the first scene: on its window's surface)
static int gpu_init(WGPUSurface surface) {
  if (device) return 1;
  if (gpuError) return 0;
  WGPURequestAdapterOptions ao = { 0 };
  ao.compatibleSurface = surface; ao.powerPreference = WGPUPowerPreference_HighPerformance;
  WGPURequestAdapterCallbackInfo ac = { 0 }; ac.mode = WGPUCallbackMode_AllowProcessEvents; ac.callback = onAdapter; ac.userdata1 = &adapter;
  wgpuInstanceRequestAdapter(instance, &ao, ac);
  for (int i = 0; i < 1000 && !adapter; i++) wgpuInstanceProcessEvents(instance);
  if (!adapter) { gpuError = "no WebGPU adapter"; return 0; }
  WGPULimits al = WGPU_LIMITS_INIT;
  wgpuAdapterGetLimits(adapter, &al);
  // (buffers as large as the adapter allows, not the defaults' 128 MB)
  WGPULimits want = WGPU_LIMITS_INIT;
  want.maxStorageBufferBindingSize = al.maxStorageBufferBindingSize; want.maxBufferSize = al.maxBufferSize;
  WGPUDeviceDescriptor dd = { 0 };
  dd.requiredLimits = &want;
  // (subgroups and f16, where the adapter has them)
  WGPUFeatureName feats[3]; size_t nfeat = 0;
  if (wgpuAdapterHasFeature(adapter, WGPUFeatureName_Subgroups)) { feats[nfeat++] = WGPUFeatureName_Subgroups; hasSubgroups = 1; }
  else if (wgpuAdapterHasFeature(adapter, (WGPUFeatureName)WGPUNativeFeature_Subgroup)) { feats[nfeat++] = (WGPUFeatureName)WGPUNativeFeature_Subgroup; hasSubgroups = 1; }
  if (wgpuAdapterHasFeature(adapter, WGPUFeatureName_ShaderF16)) { feats[nfeat++] = WGPUFeatureName_ShaderF16; hasF16 = 1; }
  if (wgpuAdapterHasFeature(adapter, WGPUFeatureName_Float32Filterable)) { feats[nfeat++] = WGPUFeatureName_Float32Filterable; hasF32Filter = 1; }
  const char *nofeat = getenv("MILANG_SCENE3D_NO_FEATURES");
  if (nofeat && *nofeat) { nfeat = 0; hasSubgroups = hasF16 = hasF32Filter = 0; }
  dd.requiredFeatureCount = nfeat; dd.requiredFeatures = feats;
  dd.uncapturedErrorCallbackInfo.callback = onError;
  dd.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowProcessEvents; dd.deviceLostCallbackInfo.callback = onLost;
  WGPURequestDeviceCallbackInfo dc = { 0 }; dc.mode = WGPUCallbackMode_AllowProcessEvents; dc.callback = onDevice; dc.userdata1 = &device;
  wgpuAdapterRequestDevice(adapter, &dd, dc);
  for (int i = 0; i < 1000 && !device; i++) wgpuInstanceProcessEvents(instance);
  if (!device) { gpuError = "no WebGPU device"; return 0; }
  queue = wgpuDeviceGetQueue(device);
  limits = (WGPULimits)WGPU_LIMITS_INIT;
  wgpuDeviceGetLimits(device, &limits);
  layout0 = uniformLayout(WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform, 1);
  layout1 = uniformLayout(WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform, 1);
  layout2 = uniformLayout(WGPUShaderStage_Vertex, WGPUBufferBindingType_ReadOnlyStorage, 0);
  WGPUBindGroupLayoutDescriptor nd = { 0 };
  layoutNone = wgpuDeviceCreateBindGroupLayout(device, &nd);
  WGPUSamplerDescriptor sd = { 0 };
  sd.magFilter = sd.minFilter = WGPUFilterMode_Linear; sd.mipmapFilter = WGPUMipmapFilterMode_Nearest;
  sd.addressModeU = sd.addressModeV = sd.addressModeW = WGPUAddressMode_ClampToEdge; sd.lodMinClamp = 0; sd.lodMaxClamp = 32; sd.maxAnisotropy = 1;
  sampler = wgpuDeviceCreateSampler(device, &sd);
  WGPUBindGroupDescriptor bd = { 0 }; bd.layout = layoutNone;
  bindNone = wgpuDeviceCreateBindGroup(device, &bd);
  return 1;
}
static WGPUBuffer gpu_buffer(const void *data, size_t n, WGPUBufferUsage usage) {
  WGPUBufferDescriptor d = { 0 };
  d.size = (n < 4 ? 4 : (n + 3) & ~(size_t)3); d.usage = usage | WGPUBufferUsage_CopyDst;
  WGPUBuffer b = wgpuDeviceCreateBuffer(device, &d);
  if (n) wgpuQueueWriteBuffer(queue, b, 0, data, (n + 3) & ~(size_t)3);
  return b;
}
static void onScope(WGPUPopErrorScopeStatus st, WGPUErrorType ty, WGPUStringView msg, void *u1, void *u2) {
  (void)u2;
  if (st == WGPUPopErrorScopeStatus_Success && ty != WGPUErrorType_NoError) {
    fprintf(stderr, "milang-scene3d (webgpu): a shader: %.*s\n%s\n", (int)msg.length, msg.data ? msg.data : "", (const char *)u1);
    *(int *)u2 = 1;
  }
}
// (a shader module, its errors with its code)
static WGPUShaderModule module_of(const char *code, int *bad) {
  wgpuDevicePushErrorScope(device, WGPUErrorFilter_Validation);
  WGPUShaderSourceWGSL src = { 0 };
  src.chain.sType = WGPUSType_ShaderSourceWGSL; src.code = SV(code);
  WGPUShaderModuleDescriptor d = { 0 }; d.nextInChain = &src.chain;
  WGPUShaderModule m = wgpuDeviceCreateShaderModule(device, &d);
  WGPUPopErrorScopeCallbackInfo ci = { 0 }; ci.mode = WGPUCallbackMode_AllowProcessEvents; ci.callback = onScope;
  ci.userdata1 = (void *)code; ci.userdata2 = bad;
  wgpuDevicePopErrorScope(device, ci);
  wgpuInstanceProcessEvents(instance);
  return m;
}

// ── tables by name ──────────────────────────────────────────────────
typedef struct { char *name; int k; WGPUBuffer buf; } Attr;
typedef struct { char *name; WGPUBuffer pos, nor, col, idx; uint32_t count; char *topology; Attr *attrs; int nattrs; } Mesh;
typedef struct { char *name; WGPUBuffer buf; Lay *layout; uint32_t n; int stride; uint64_t size; char *sig; WGPUBindGroup inst; } Buf;
typedef struct { char *key; WGPURenderPipeline pipe; } Pipe;
typedef struct { char *name; int width, height; WGPUTextureFormat fmt; WGPUTexture tex; int w, h;
  char filter, wrap; int mips, levels; WGPUBuffer vp; } Tex;   // (filter l/n; wrap c/r/m; vp: a depth texture's camera, its view and projection)
typedef struct { char *key; WGPUComputePipeline pipe; } Kern;
#define TABLE(T, name) static T *name##_find(T *xs, int n, const char *k) { for (int i = 0; i < n; i++) if (!strcmp(xs[i].name, k)) return &xs[i]; return NULL; }

typedef struct Scene {
  char *id;
  int w, h;                     // its units (the size it was opened at)
  GLFWwindow *win;
  WGPUSurface surface;
  WGPUTextureFormat format;
  int fbw, fbh;                 // its surface's pixels
  WGPUTexture target;           // offscreen: drawn to
  WGPUTexture msaa, depth; int tw, th; WGPUTextureFormat tfmt;
  WGPUBuffer ubuf, ubuf1; uint64_t ubufSize; WGPUBindGroup bind, bind1;
  Mesh *meshes; int nmeshes;
  Buf *bufs; int nbufs;
  Pipe *pipes; int npipes;
  Kern *kerns; int nkerns;
  Tex *texs; int ntexs;         // textures, by name
  WGPUTexture depth1; int d1w, d1h;  // a depth buffer for drawing into textures
  Arena *lastArena; J *last;    // the last frame drawn
  Arena *pendArena; J *pending; // the frame to draw next
  struct Def { char *name; Arena *arena; J *kernel; } *defs; int ndefs;  // kernels defined, by name
  char *frames; int waiting; double lastT, sentAt;
  char *pointer; int buttons; double px, py; int moved;
  int closed;
} Scene;
static Scene **scenes; static int nscenes;
static char *keysName;

static Scene *scene_find(const char *id) { for (int i = 0; i < nscenes; i++) if (!strcmp(scenes[i]->id, id)) return scenes[i]; return NULL; }
static Mesh *mesh_find(Scene *s, const char *k) { for (int i = 0; i < s->nmeshes; i++) if (!strcmp(s->meshes[i].name, k)) return &s->meshes[i]; return NULL; }
static Buf *buf_find(Scene *s, const char *k) { for (int i = 0; i < s->nbufs; i++) if (!strcmp(s->bufs[i].name, k)) return &s->bufs[i]; return NULL; }

static void post_ready(const char *id, const char *err) {
  SB b = { 0 };
  sb_add(&b, "{\"kind\":\"scene.ready\",\"data\":{\"id\":"); out_str(&b, id);
  sb_add(&b, ",\"backend\":"); out_str(&b, err ? "none" : "webgpu");
  if (!err) sb_addf(&b, ",\"subgroups\":%s,\"f16\":%s", hasSubgroups ? "true" : "false", hasF16 ? "true" : "false");
  sb_add(&b, ",\"error\":"); out_str(&b, err ? err : ""); sb_add(&b, "}}");
  post_raw(&b, NULL, 0);
}

// ── windows ─────────────────────────────────────────────────────────
static int glfwUp;
static WGPUSurface surface_of(GLFWwindow *win) {
  WGPUSurfaceDescriptor d = { 0 };
#if defined(_WIN32)
  WGPUSurfaceSourceWindowsHWND src = { 0 };
  src.chain.sType = WGPUSType_SurfaceSourceWindowsHWND; src.hinstance = GetModuleHandle(NULL); src.hwnd = glfwGetWin32Window(win);
  d.nextInChain = &src.chain;
#elif defined(__APPLE__)
  // (a CAMetalLayer for the window's content view)
  id nswin = glfwGetCocoaWindow(win);
  id view = ((id(*)(id, SEL))objc_msgSend)(nswin, sel_registerName("contentView"));
  ((void (*)(id, SEL, BOOL))objc_msgSend)(view, sel_registerName("setWantsLayer:"), YES);
  id layer = ((id(*)(id, SEL))objc_msgSend)((id)objc_getClass("CAMetalLayer"), sel_registerName("layer"));
  ((void (*)(id, SEL, id))objc_msgSend)(view, sel_registerName("setLayer:"), layer);
  WGPUSurfaceSourceMetalLayer src = { 0 };
  src.chain.sType = WGPUSType_SurfaceSourceMetalLayer; src.layer = layer;
  d.nextInChain = &src.chain;
#else
  WGPUSurfaceSourceWaylandSurface wl = { 0 };
  WGPUSurfaceSourceXlibWindow x11 = { 0 };
  if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) {
    wl.chain.sType = WGPUSType_SurfaceSourceWaylandSurface; wl.display = glfwGetWaylandDisplay(); wl.surface = glfwGetWaylandWindow(win);
    d.nextInChain = &wl.chain;
  } else {
    x11.chain.sType = WGPUSType_SurfaceSourceXlibWindow; x11.display = glfwGetX11Display(); x11.window = (uint64_t)glfwGetX11Window(win);
    d.nextInChain = &x11.chain;
  }
#endif
  return wgpuInstanceCreateSurface(instance, &d);
}
static void configure(Scene *s) {
  int w, h; glfwGetFramebufferSize(s->win, &w, &h);
  if (w <= 0 || h <= 0) return;
  s->fbw = w; s->fbh = h;
  WGPUSurfaceConfiguration c = { 0 };
  c.device = device; c.format = s->format; c.usage = WGPUTextureUsage_RenderAttachment;
  c.width = (uint32_t)w; c.height = (uint32_t)h; c.presentMode = WGPUPresentMode_Fifo; c.alphaMode = WGPUCompositeAlphaMode_Auto;
  wgpuSurfaceConfigure(s->surface, &c);
}
static Scene *scene_of_window(GLFWwindow *w) { return (Scene *)glfwGetWindowUserPointer(w); }
static void draw_last(Scene *s);
static void onResize(GLFWwindow *w, int fw, int fh) { (void)fw; (void)fh; Scene *s = scene_of_window(w); configure(s); draw_last(s); }

// the pointer, in the scene's units (the window shows the scene contained:
// its aspect kept, centred)
static void viewport(Scene *s, int W, int H, float *vx, float *vy, float *vw, float *vh) {
  float k = fminf((float)W / (float)s->w, (float)H / (float)s->h);
  *vw = (float)s->w * k; *vh = (float)s->h * k; *vx = ((float)W - *vw) / 2; *vy = ((float)H - *vh) / 2;
}
static void post_pointer(Scene *s, const char *type) {
  if (!s->pointer) return;
  int ww, wh; glfwGetWindowSize(s->win, &ww, &wh);
  float vx, vy, vw, vh; viewport(s, ww, wh, &vx, &vy, &vw, &vh);
  double x = (s->px - vx) * s->w / (vw > 0 ? vw : 1), y = (s->py - vy) * s->h / (vh > 0 ? vh : 1);
  SB b = { 0 };
  sb_add(&b, "{\"kind\":\"pointer\",\"data\":{\"name\":"); out_str(&b, s->pointer);
  sb_add(&b, ",\"type\":"); out_str(&b, type);
  sb_addf(&b, ",\"x\":%.17g,\"y\":%.17g,\"buttons\":%d,\"pointerId\":1}}", x, y, s->buttons);
  post_raw(&b, NULL, 0);
}
static void onCursor(GLFWwindow *w, double x, double y) { Scene *s = scene_of_window(w); s->px = x; s->py = y; s->moved = 1; }
static void onButton(GLFWwindow *w, int button, int action, int mods) {
  (void)mods; Scene *s = scene_of_window(w);
  int bit = button == GLFW_MOUSE_BUTTON_LEFT ? 1 : button == GLFW_MOUSE_BUTTON_RIGHT ? 2 : button == GLFW_MOUSE_BUTTON_MIDDLE ? 4 : 0;
  if (s->moved) { post_pointer(s, "pointermove"); s->moved = 0; }
  if (action == GLFW_PRESS) s->buttons |= bit; else s->buttons &= ~bit;
  post_pointer(s, action == GLFW_PRESS ? "pointerdown" : "pointerup");
}

// (a GLFW key as the page's code: its place on the keyboard; and what it types)
static const char *codeOf(int key, char *buf) {
  if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) { sprintf(buf, "Key%c", 'A' + (key - GLFW_KEY_A)); return buf; }
  if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9) { sprintf(buf, "Digit%c", '0' + (key - GLFW_KEY_0)); return buf; }
  if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F25) { sprintf(buf, "F%d", 1 + key - GLFW_KEY_F1); return buf; }
  if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9) { sprintf(buf, "Numpad%c", '0' + (key - GLFW_KEY_KP_0)); return buf; }
  switch (key) {
    case GLFW_KEY_SPACE: return "Space"; case GLFW_KEY_APOSTROPHE: return "Quote"; case GLFW_KEY_COMMA: return "Comma";
    case GLFW_KEY_MINUS: return "Minus"; case GLFW_KEY_PERIOD: return "Period"; case GLFW_KEY_SLASH: return "Slash";
    case GLFW_KEY_SEMICOLON: return "Semicolon"; case GLFW_KEY_EQUAL: return "Equal"; case GLFW_KEY_LEFT_BRACKET: return "BracketLeft";
    case GLFW_KEY_BACKSLASH: return "Backslash"; case GLFW_KEY_RIGHT_BRACKET: return "BracketRight"; case GLFW_KEY_GRAVE_ACCENT: return "Backquote";
    case GLFW_KEY_ESCAPE: return "Escape"; case GLFW_KEY_ENTER: return "Enter"; case GLFW_KEY_TAB: return "Tab";
    case GLFW_KEY_BACKSPACE: return "Backspace"; case GLFW_KEY_INSERT: return "Insert"; case GLFW_KEY_DELETE: return "Delete";
    case GLFW_KEY_RIGHT: return "ArrowRight"; case GLFW_KEY_LEFT: return "ArrowLeft"; case GLFW_KEY_DOWN: return "ArrowDown";
    case GLFW_KEY_UP: return "ArrowUp"; case GLFW_KEY_PAGE_UP: return "PageUp"; case GLFW_KEY_PAGE_DOWN: return "PageDown";
    case GLFW_KEY_HOME: return "Home"; case GLFW_KEY_END: return "End"; case GLFW_KEY_CAPS_LOCK: return "CapsLock";
    case GLFW_KEY_LEFT_SHIFT: return "ShiftLeft"; case GLFW_KEY_RIGHT_SHIFT: return "ShiftRight";
    case GLFW_KEY_LEFT_CONTROL: return "ControlLeft"; case GLFW_KEY_RIGHT_CONTROL: return "ControlRight";
    case GLFW_KEY_LEFT_ALT: return "AltLeft"; case GLFW_KEY_RIGHT_ALT: return "AltRight";
    case GLFW_KEY_LEFT_SUPER: return "MetaLeft"; case GLFW_KEY_RIGHT_SUPER: return "MetaRight";
    case GLFW_KEY_KP_ENTER: return "NumpadEnter"; case GLFW_KEY_KP_ADD: return "NumpadAdd"; case GLFW_KEY_KP_SUBTRACT: return "NumpadSubtract";
    case GLFW_KEY_KP_MULTIPLY: return "NumpadMultiply"; case GLFW_KEY_KP_DIVIDE: return "NumpadDivide"; case GLFW_KEY_KP_DECIMAL: return "NumpadDecimal";
  }
  return NULL;
}
static const char *keyOf(int key, int scancode, const char *code, char *buf) {
  if (key == GLFW_KEY_SPACE) return " ";
  const char *n = glfwGetKeyName(key, scancode);
  if (n) { snprintf(buf, 16, "%s", n); return buf; }
  if (!strncmp(code, "Arrow", 5) || !strcmp(code, "Enter") || !strcmp(code, "Escape") || !strcmp(code, "Tab") || !strcmp(code, "Backspace")) return code;
  if (strstr(code, "Shift")) return "Shift";
  if (strstr(code, "Control")) return "Control";
  if (strstr(code, "Alt")) return "Alt";
  if (strstr(code, "Meta")) return "Meta";
  return code;
}
// (held keys: not repeated; all released when the window loses focus)
static char held[64][24]; static int nheld;
static void post_key(const char *type, const char *code, const char *key) {
  SB b = { 0 };
  sb_add(&b, "{\"kind\":\"key\",\"data\":{\"name\":"); out_str(&b, keysName);
  sb_add(&b, ",\"type\":"); out_str(&b, type); sb_add(&b, ",\"code\":"); out_str(&b, code);
  sb_add(&b, ",\"key\":"); out_str(&b, key); sb_add(&b, "}}");
  post_raw(&b, NULL, 0);
}
static void onKey(GLFWwindow *w, int key, int scancode, int action, int mods) {
  (void)w; (void)mods;
  if (!keysName || action == GLFW_REPEAT) return;
  char cb[16], kb[16]; const char *code = codeOf(key, cb);
  if (!code) return;
  int at = -1; for (int i = 0; i < nheld; i++) if (!strcmp(held[i], code)) at = i;
  if (action == GLFW_PRESS) {
    if (at >= 0 || nheld == 64) return;
    snprintf(held[nheld++], 24, "%s", code);
    post_key("down", code, keyOf(key, scancode, code, kb));
  } else {
    if (at < 0) return;
    memmove(held[at], held[at + 1], sizeof held[0] * (size_t)(nheld - at - 1)); nheld--;
    post_key("up", code, keyOf(key, scancode, code, kb));
  }
}
static void onFocus(GLFWwindow *w, int focused) {
  (void)w;
  if (focused || !keysName) return;
  for (int i = 0; i < nheld; i++) post_key("up", held[i], "");
  nheld = 0;
}

static void mesh(Scene *s, J *d, const uint8_t *bin, size_t nbin);
static Scene *scene_open(J *d) {
  const char *id = jstr(jget(d, "id"));
  Scene *s = scene_find(id);
  if (s) return s;
  s = xcalloc(1, sizeof(Scene));
  s->id = xstrdup(id); s->w = (int)jnum(jget(d, "width"), 640); s->h = (int)jnum(jget(d, "height"), 360);
  if (s->w < 1) s->w = 1;
  if (s->h < 1) s->h = 1;
  scenes = xrealloc(scenes, sizeof(Scene *) * (size_t)(nscenes + 1)); scenes[nscenes++] = s;
  const char *err = NULL;
  if (offscreen) {
    if (!gpu_init(NULL)) err = gpuError;
    else {
      s->format = WGPUTextureFormat_RGBA8Unorm; s->fbw = s->w; s->fbh = s->h;
      WGPUTextureDescriptor td = { 0 };
      td.size = (WGPUExtent3D){ (uint32_t)s->w, (uint32_t)s->h, 1 }; td.format = s->format; td.mipLevelCount = 1; td.sampleCount = 1;
      td.dimension = WGPUTextureDimension_2D; td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
      s->target = wgpuDeviceCreateTexture(device, &td);
    }
  } else {
    if (!glfwUp) {
      if (!glfwInit()) { err = "no windows (GLFW could not start)"; goto done; }
      glfwUp = 1;
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    const char *title = jstr(jget(d, "title"));
    s->win = glfwCreateWindow(s->w, s->h, title[0] ? title : id, NULL, NULL);
    if (!s->win) { err = "no window"; goto done; }
    glfwSetWindowUserPointer(s->win, s);
    s->surface = surface_of(s->win);
    if (!gpu_init(s->surface)) { err = gpuError; goto done; }
    WGPUSurfaceCapabilities caps = { 0 };
    wgpuSurfaceGetCapabilities(s->surface, adapter, &caps);
    // (an 8-bit format that is not sRGB, as a page's canvas is: the colours
    // as scene3d-web shows them)
    s->format = caps.formatCount ? caps.formats[0] : WGPUTextureFormat_BGRA8Unorm;
    for (size_t i = 0; i < caps.formatCount; i++)
      if (caps.formats[i] == WGPUTextureFormat_BGRA8Unorm || caps.formats[i] == WGPUTextureFormat_RGBA8Unorm) { s->format = caps.formats[i]; break; }
    wgpuSurfaceCapabilitiesFreeMembers(caps);
    configure(s);
    glfwSetFramebufferSizeCallback(s->win, onResize);
    glfwSetCursorPosCallback(s->win, onCursor);
    glfwSetMouseButtonCallback(s->win, onButton);
    glfwSetKeyCallback(s->win, onKey);
    glfwSetWindowFocusCallback(s->win, onFocus);
  }
done:
  if (!err && device) {
    // (a triangle over all of a target: post's mesh)
    static const float full[9] = { -1, -1, 0, 3, -1, 0, -1, 3, 0 };
    static const uint32_t fi[3] = { 0, 1, 2 };
    uint8_t bin[48]; memcpy(bin, full, 36); memcpy(bin + 36, fi, 12);
    const char *js = "{\"name\":\"mg_full\",\"np\":9,\"nn\":0,\"nc\":0,\"ni\":3,\"attrs\":[]}";
    Arena *ar = NULL; const char *perr;
    J *md = jparse(js, strlen(js), &ar, &perr);
    if (md) mesh(s, md, bin, sizeof bin);
    arena_free(ar);
  }
  post_ready(id, err);
  return s;
}

// ── drawing ─────────────────────────────────────────────────────────
static WGPUPrimitiveTopology topo_of(const char *t) {
  return !strcmp(t, "lines") ? WGPUPrimitiveTopology_LineList : !strcmp(t, "points") ? WGPUPrimitiveTopology_PointList
       : !strcmp(t, "line-strip") ? WGPUPrimitiveTopology_LineStrip : !strcmp(t, "triangle-strip") ? WGPUPrimitiveTopology_TriangleStrip
       : WGPUPrimitiveTopology_TriangleList;
}
static const WGPUVertexFormat FMT[5] = { WGPUVertexFormat_Float32, WGPUVertexFormat_Float32, WGPUVertexFormat_Float32x2, WGPUVertexFormat_Float32x3, WGPUVertexFormat_Float32x4 };
// (textures read: a sampler, and a layout for each count of them)

// (textures read, kinds one char each (tex_kind): texture i at 2i, its
// sampler at 2i + 1, and a depth texture's camera at 16 + i; a layout for
// each kinds)
static WGPUBindGroupLayout texLayouts[64]; static char texLayoutKeys[64][9]; static int ntexLayouts;
static WGPUBindGroupLayout tex_layout(const char *kinds) {
  for (int i = 0; i < ntexLayouts; i++) if (!strcmp(texLayoutKeys[i], kinds)) return texLayouts[i];
  int n = (int)strlen(kinds), m = 0;
  WGPUBindGroupLayoutEntry e[24]; memset(e, 0, sizeof e);
  WGPUShaderStage vis = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
  for (int i = 0; i < n; i++) {
    char k = kinds[i];
    e[m].binding = (uint32_t)(2 * i); e[m].visibility = vis; e[m].texture.viewDimension = WGPUTextureViewDimension_2D;
    e[m].texture.sampleType = k == 'd' ? WGPUTextureSampleType_Depth : k == 'u' ? WGPUTextureSampleType_UnfilterableFloat : WGPUTextureSampleType_Float; m++;
    e[m].binding = (uint32_t)(2 * i + 1); e[m].visibility = vis;
    e[m].sampler.type = k == 'd' ? WGPUSamplerBindingType_Comparison : k == 'u' ? WGPUSamplerBindingType_NonFiltering : WGPUSamplerBindingType_Filtering; m++;
    if (k == 'd') { e[m].binding = (uint32_t)(16 + i); e[m].visibility = vis; e[m].buffer.type = WGPUBufferBindingType_Uniform; e[m].buffer.minBindingSize = 64; m++; }
  }
  WGPUBindGroupLayoutDescriptor d = { 0 }; d.entryCount = (size_t)m; d.entries = e;
  WGPUBindGroupLayout l = wgpuDeviceCreateBindGroupLayout(device, &d);
  if (ntexLayouts == 64) return l;
  strcpy(texLayoutKeys[ntexLayouts], kinds);
  return texLayouts[ntexLayouts++] = l;
}
// (where a frame is drawn: the window (or an image standing in for it),
// multisampled and resolved; or its textures (into), once a pixel)
typedef struct { WGPUTextureView views[4]; WGPUTextureFormat fmts[4]; int n, w, h, samples; float aspect;
  WGPUTextureView depth; float vp[16]; } Target;   // (depth: a depth texture drawn into (depthInto); vp: its camera's, once drawn)
static char *with_subgroups(char *code, int compute);
static Tex *tex_of(Scene *s, const char *name);
static char tex_kind(Tex *t);
static int is_f32(WGPUTextureFormat f);
static void tex_kinds(Scene *s, Item *it, char *kinds) {
  for (int k = 0; k < it->ntex; k++) { Tex *t = tex_of(s, jstr(jget(it->tex[k], "name"))); kinds[k] = t ? tex_kind(t) : 'f'; }
  kinds[it->ntex] = 0;
}
static WGPURenderPipeline pipeline_of(Scene *s, Item *it, Target *tg, const char *blendMode, const char *topo) {
  char *k0 = item_key(it); SB kb = { 0 }; char kinds[9]; tex_kinds(s, it, kinds);
  for (int i = 0; i < tg->n; i++) sb_addf(&kb, "%d,", (int)tg->fmts[i]);
  sb_addf(&kb, "|%d|%s|%s|%s|%d|%s", tg->samples, blendMode, topo, kinds, tg->depth != NULL, k0); free(k0);
  char *key = sb_take(&kb);
  for (int i = 0; i < s->npipes; i++) if (!strcmp(s->pipes[i].key, key)) { free(key); return s->pipes[i].pipe; }
  char *vs, *fs; wgsl_of(it, kinds, &vs, &fs);
  vs = with_subgroups(vs, 0); fs = with_subgroups(fs, 0);
  int bad = 0;
  WGPUShaderModule mv = module_of(vs, &bad), mf = module_of(fs, &bad);
  WGPURenderPipeline p = NULL;
  if (!bad) {
    WGPUBindGroupLayout groups[4] = { layout0, it->nown ? layout1 : layoutNone, it->inst ? layout2 : layoutNone, it->ntex ? tex_layout(kinds) : layoutNone };
    WGPUPipelineLayoutDescriptor pld = { 0 };
    pld.bindGroupLayoutCount = it->ntex ? 4 : it->inst ? 3 : it->nown ? 2 : 1; pld.bindGroupLayouts = groups;
    WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(device, &pld);
    int na = it->attrs ? it->attrs->len : 0; if (na > 8) na = 8;
    WGPUVertexAttribute attrs[11]; WGPUVertexBufferLayout vbl[11];
    for (int i = 0; i < 3 + na; i++) {
      int k = i < 3 ? 3 : (int)jnum(jget(it->attrs->items[i - 3], "k"), 1); if (k < 1 || k > 4) k = 1;
      memset(&attrs[i], 0, sizeof attrs[i]); memset(&vbl[i], 0, sizeof vbl[i]);
      attrs[i].format = FMT[k]; attrs[i].shaderLocation = (uint32_t)i;
      vbl[i].arrayStride = 4 * (uint64_t)k; vbl[i].stepMode = WGPUVertexStepMode_Vertex; vbl[i].attributeCount = 1; vbl[i].attributes = &attrs[i];
    }
    // (blending: over (alpha, or premultiplied), none, or the colours
    // added, taken away, multiplied, or the least or most of them; those
    // last neither tested against depth nor writing it)
    int over = !strcmp(blendMode, "add") || !strcmp(blendMode, "subtract") || !strcmp(blendMode, "multiply") || !strcmp(blendMode, "min") || !strcmp(blendMode, "max");
    WGPUBlendState blend = { { WGPUBlendOperation_Add, WGPUBlendFactor_SrcAlpha, WGPUBlendFactor_OneMinusSrcAlpha },
                             { WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha } };
    WGPUBlendComponent ones = { WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_One };
    if (!strcmp(blendMode, "add")) { blend.color = (WGPUBlendComponent){ WGPUBlendOperation_Add, WGPUBlendFactor_SrcAlpha, WGPUBlendFactor_One }; blend.alpha = ones; }
    else if (!strcmp(blendMode, "subtract")) { blend.color = (WGPUBlendComponent){ WGPUBlendOperation_ReverseSubtract, WGPUBlendFactor_SrcAlpha, WGPUBlendFactor_One }; blend.alpha = ones; }
    else if (!strcmp(blendMode, "multiply")) { blend.color = (WGPUBlendComponent){ WGPUBlendOperation_Add, WGPUBlendFactor_Dst, WGPUBlendFactor_Zero }; blend.alpha = (WGPUBlendComponent){ WGPUBlendOperation_Add, WGPUBlendFactor_DstAlpha, WGPUBlendFactor_Zero }; }
    else if (!strcmp(blendMode, "min")) { blend.color = blend.alpha = (WGPUBlendComponent){ WGPUBlendOperation_Min, WGPUBlendFactor_One, WGPUBlendFactor_One }; }
    else if (!strcmp(blendMode, "max")) { blend.color = blend.alpha = (WGPUBlendComponent){ WGPUBlendOperation_Max, WGPUBlendFactor_One, WGPUBlendFactor_One }; }
    else if (!strcmp(blendMode, "premultiplied")) blend.color = (WGPUBlendComponent){ WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha };
    int noBlend = !strcmp(blendMode, "none");
    // (a target the shading gives no colour for: left as it is)
    WGPUColorTargetState ct[4]; memset(ct, 0, sizeof ct);
    for (int k = 0; k < tg->n; k++) { ct[k].format = tg->fmts[k]; ct[k].blend = noBlend || is_f32(tg->fmts[k]) ? NULL : &blend; ct[k].writeMask = outs_of(it, k) ? WGPUColorWriteMask_All : WGPUColorWriteMask_None; }
    WGPUFragmentState fst = { 0 }; fst.module = mf; fst.entryPoint = SV("fs"); fst.targetCount = (size_t)tg->n; fst.targets = ct;
    WGPUDepthStencilState ds = { 0 };
    ds.format = tg->depth ? WGPUTextureFormat_Depth32Float : WGPUTextureFormat_Depth24Plus; ds.depthWriteEnabled = over ? WGPUOptionalBool_False : WGPUOptionalBool_True; ds.depthCompare = over ? WGPUCompareFunction_Always : WGPUCompareFunction_Less;
    // (a depth texture, for shadows: its surfaces a little further, so as
    // not to shadow themselves)
    if (tg->depth) { ds.depthBias = 4; ds.depthBiasSlopeScale = 2.0f; }
    ds.stencilFront.compare = ds.stencilBack.compare = WGPUCompareFunction_Always;
    ds.stencilFront.failOp = ds.stencilFront.depthFailOp = ds.stencilFront.passOp = WGPUStencilOperation_Keep;
    ds.stencilBack = ds.stencilFront; ds.stencilReadMask = ds.stencilWriteMask = 0xFFFFFFFF;
    WGPURenderPipelineDescriptor rd = { 0 };
    rd.layout = pl;
    rd.vertex.module = mv; rd.vertex.entryPoint = SV("vs"); rd.vertex.bufferCount = (size_t)(3 + na); rd.vertex.buffers = vbl;
    rd.fragment = &fst;
    rd.primitive.topology = topo_of(topo); rd.primitive.frontFace = WGPUFrontFace_CCW;
    rd.primitive.cullMode = !strcmp(it->cull, "back") ? WGPUCullMode_Back : !strcmp(it->cull, "front") ? WGPUCullMode_Front : WGPUCullMode_None;
    if (strstr(topo, "strip")) rd.primitive.stripIndexFormat = WGPUIndexFormat_Uint32;
    rd.depthStencil = &ds;
    rd.multisample.count = (uint32_t)tg->samples; rd.multisample.mask = 0xFFFFFFFF;
    wgpuDevicePushErrorScope(device, WGPUErrorFilter_Validation);
    p = wgpuDeviceCreateRenderPipeline(device, &rd);
    int pbad = 0;
    WGPUPopErrorScopeCallbackInfo ci = { 0 }; ci.mode = WGPUCallbackMode_AllowProcessEvents; ci.callback = onScope;
    SB both = { 0 }; sb_add(&both, vs); sb_add(&both, "\n"); sb_add(&both, fs);
    ci.userdata1 = both.s; ci.userdata2 = &pbad;
    wgpuDevicePopErrorScope(device, ci);
    wgpuInstanceProcessEvents(instance);
    free(both.s);
    if (pbad) { wgpuRenderPipelineRelease(p); p = NULL; }
    wgpuPipelineLayoutRelease(pl);
  }
  wgpuShaderModuleRelease(mv); wgpuShaderModuleRelease(mf);
  free(vs); free(fs);
  s->pipes = xrealloc(s->pipes, sizeof(Pipe) * (size_t)(s->npipes + 1));
  s->pipes[s->npipes++] = (Pipe){ key, p };
  return p;
}
static WGPUBindGroup instBind(Buf *b) {
  if (!b->inst) {
    WGPUBindGroupEntry e = { 0 }; e.binding = 0; e.buffer = b->buf; e.size = b->size;
    WGPUBindGroupDescriptor d = { 0 }; d.layout = layout2; d.entryCount = 1; d.entries = &e;
    b->inst = wgpuDeviceCreateBindGroup(device, &d);
  }
  return b->inst;
}
static WGPUTexture texture_mips(int w, int h, WGPUTextureFormat f, uint32_t samples, WGPUTextureUsage usage, int levels) {
  WGPUTextureDescriptor td = { 0 };
  td.size = (WGPUExtent3D){ (uint32_t)w, (uint32_t)h, 1 }; td.format = f; td.mipLevelCount = (uint32_t)levels; td.sampleCount = samples;
  td.dimension = WGPUTextureDimension_2D; td.usage = usage;
  return wgpuDeviceCreateTexture(device, &td);
}
static WGPUTexture texture(int w, int h, WGPUTextureFormat f, uint32_t samples, WGPUTextureUsage usage) {
  WGPUTextureDescriptor td = { 0 };
  td.size = (WGPUExtent3D){ (uint32_t)w, (uint32_t)h, 1 }; td.format = f; td.mipLevelCount = 1; td.sampleCount = samples;
  td.dimension = WGPUTextureDimension_2D; td.usage = usage;
  return wgpuDeviceCreateTexture(device, &td);
}
static WGPUTextureView view_of(WGPUTexture t) { return wgpuTextureCreateView(t, NULL); }
// (one mip level of a texture: drawn into, or read making the next)
static WGPUTextureView view_level(WGPUTexture t, int level) {
  WGPUTextureViewDescriptor d = { 0 };
  d.format = wgpuTextureGetFormat(t); d.dimension = WGPUTextureViewDimension_2D; d.baseMipLevel = (uint32_t)level; d.mipLevelCount = 1;
  d.baseArrayLayer = 0; d.arrayLayerCount = 1; d.aspect = WGPUTextureAspect_All;
  return wgpuTextureCreateView(t, &d);
}
// (how a texture is read: f filtered, u not (32-bit floats where the
// device cannot filter them), d a depth texture's comparisons)
// (a format kernels paint (paint): its WGSL name, or NULL)
static const char *store_fmt(WGPUTextureFormat f) {
  return f == WGPUTextureFormat_RGBA8Unorm ? "rgba8unorm" : f == WGPUTextureFormat_RGBA16Float ? "rgba16float" : f == WGPUTextureFormat_RGBA32Float ? "rgba32float"
       : f == WGPUTextureFormat_R32Float ? "r32float" : f == WGPUTextureFormat_RG32Float ? "rg32float" : NULL;
}
static int is_f32(WGPUTextureFormat f) { return f == WGPUTextureFormat_RGBA32Float || f == WGPUTextureFormat_R32Float || f == WGPUTextureFormat_RG32Float; }
static char tex_kind(Tex *t) { return t->fmt == WGPUTextureFormat_Depth32Float ? 'd' : is_f32(t->fmt) && !hasF32Filter ? 'u' : 'f'; }
static WGPUSampler samplers[32]; static char samplerKeys[32][4]; static int nsamplers;
static WGPUSampler sampler_of(Tex *t) {
  char k[4] = { tex_kind(t), t->filter, t->wrap, 0 };
  for (int i = 0; i < nsamplers; i++) if (!memcmp(samplerKeys[i], k, 4)) return samplers[i];
  WGPUSamplerDescriptor sd = { 0 };
  int lin = k[0] == 'd' || (k[0] == 'f' && t->filter != 'n');
  sd.magFilter = sd.minFilter = lin ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
  sd.mipmapFilter = lin ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
  WGPUAddressMode am = t->wrap == 'r' ? WGPUAddressMode_Repeat : t->wrap == 'm' ? WGPUAddressMode_MirrorRepeat : WGPUAddressMode_ClampToEdge;
  if (k[0] == 'd') am = WGPUAddressMode_ClampToEdge;
  sd.addressModeU = sd.addressModeV = sd.addressModeW = am; sd.lodMinClamp = 0; sd.lodMaxClamp = 32; sd.maxAnisotropy = 1;
  if (k[0] == 'd') sd.compare = WGPUCompareFunction_LessEqual;
  if (nsamplers == 32) return samplers[0];
  memcpy(samplerKeys[nsamplers], k, 4);
  return samplers[nsamplers++] = wgpuDeviceCreateSampler(device, &sd);
}
// (a frame's commands, drawn into view: w x h of format fmt)
// (a texture by name, of its size, or the window's)
static Tex *tex_of(Scene *s, const char *name) {
  Tex *t = NULL;
  for (int i = 0; i < s->ntexs; i++) if (!strcmp(s->texs[i].name, name)) t = &s->texs[i];
  if (!t) return NULL;
  int w = t->width ? t->width : offscreen ? s->w : s->fbw, h = t->height ? t->height : offscreen ? s->h : s->fbh;
  if (w < 1) w = 1;
  if (h < 1) h = 1;
  if (!t->tex || t->w != w || t->h != h) {
    if (t->tex) { wgpuTextureDestroy(t->tex); wgpuTextureRelease(t->tex); }
    int levels = 1;
    if (t->mips) while ((w >> levels) > 0 || (h >> levels) > 0) levels++;
    WGPUTextureUsage use = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment;
    if (t->fmt != WGPUTextureFormat_Depth32Float) use |= WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc;
    if (store_fmt(t->fmt)) use |= WGPUTextureUsage_StorageBinding;
    t->tex = texture_mips(w, h, t->fmt, 1, use, levels);
    t->w = w; t->h = h; t->levels = levels;
  }
  return t;
}
// (GPU-sized work: from element at of an i32 count buffer c, m = min(c[at],
// cap); a dispatch's workgroups (per threads each, in rows past maxG) and
// m, or an indexed draw's arguments, m instances)
static const char *PREP_RUN =
  "@group(0) @binding(0) var<storage, read> c: array<i32>;\n@group(0) @binding(1) var<storage, read_write> a: array<u32>;\n"
  "@group(0) @binding(2) var<uniform> p: vec4u;\n"
  "@compute @workgroup_size(1) fn main() {\n  let m = min(u32(max(c[p.x], 0)), p.y);\n  let g = (m + p.z - 1u) / p.z;\n"
  "  let gx = min(g, p.w);\n  a[0] = gx;\n  a[1] = select(0u, (g + gx - 1u) / max(gx, 1u), gx > 0u);\n  a[2] = 1u;\n  a[3] = m;\n}";
static const char *PREP_DRAW =
  "@group(0) @binding(0) var<storage, read> c: array<i32>;\n@group(0) @binding(1) var<storage, read_write> a: array<u32>;\n"
  "@group(0) @binding(2) var<uniform> p: vec4u;\n"
  "@compute @workgroup_size(1) fn main() {\n  a[0] = p.z;\n  a[1] = min(u32(max(c[p.x], 0)), p.y);\n  a[2] = 0u;\n  a[3] = 0u;\n  a[4] = 0u;\n}";
static WGPUComputePipeline pipe_of(Scene *s, char *code);
static const char *dispatch(WGPUCommandEncoder enc, WGPUComputePipeline pipe, WGPUBindGroupEntry *e, int ne, uint32_t groups);
static WGPUBindGroupEntry ent(uint32_t binding, WGPUBuffer b, uint64_t size);
static WGPUCommandEncoder render(Scene *s, J *fr, Target *tg) {
  int w = tg->w, h = tg->h; WGPUTextureFormat fmt = tg->fmts[0];
  if (tg->samples > 1 && (!s->msaa || s->tw != w || s->th != h || s->tfmt != fmt)) {
    if (s->msaa) { wgpuTextureDestroy(s->msaa); wgpuTextureRelease(s->msaa); wgpuTextureDestroy(s->depth); wgpuTextureRelease(s->depth); }
    s->msaa = texture(w, h, fmt, SAMPLES, WGPUTextureUsage_RenderAttachment);
    s->depth = texture(w, h, WGPUTextureFormat_Depth24Plus, SAMPLES, WGPUTextureUsage_RenderAttachment);
    s->tw = w; s->th = h; s->tfmt = fmt;
  }
  if (tg->samples == 1 && !tg->depth && (!s->depth1 || s->d1w != w || s->d1h != h)) {
    if (s->depth1) { wgpuTextureDestroy(s->depth1); wgpuTextureRelease(s->depth1); }
    s->depth1 = texture(w, h, WGPUTextureFormat_Depth24Plus, 1, WGPUTextureUsage_RenderAttachment);
    s->d1w = w; s->d1h = h;
  }
  J *all = jget(fr, "items");
  int n = 0;
  Item *items = xcalloc((size_t)(all->len ? all->len : 1), sizeof(Item));
  for (int i = 0; i < all->len; i++) {
    J *it = all->items[i];
    if (!mesh_find(s, jstr(jget(it, "mesh")))) continue;
    Item x; item_of(it, &x);
    if (x.inst && !buf_find(s, jstr(jget(x.inst, "name")))) continue;
    if (x.nown) { const char *err; if (own_layout(x.own, x.nown, NULL, &err) < 0) { warn("%s", err); continue; } }
    int texOk = 1;
    for (int k = 0; k < x.ntex; k++) if (!tex_of(s, jstr(jget(x.tex[k], "name")))) { warn("scene: no texture %s", jstr(jget(x.tex[k], "name"))); texOk = 0; }
    if (!texOk) continue;
    items[n++] = x;
  }
  // (each item's: 512 bytes of the usual, 256 of its own)
  uint64_t need = (uint64_t)(n ? n : 1) * 512;
  if (need > s->ubufSize) {
    if (s->ubuf) { wgpuBufferDestroy(s->ubuf); wgpuBufferRelease(s->ubuf); wgpuBufferDestroy(s->ubuf1); wgpuBufferRelease(s->ubuf1);
                   wgpuBindGroupRelease(s->bind); wgpuBindGroupRelease(s->bind1); }
    s->ubufSize = need > s->ubufSize * 2 ? need : s->ubufSize * 2;
    WGPUBufferDescriptor bd = { 0 }; bd.size = s->ubufSize; bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    s->ubuf = wgpuDeviceCreateBuffer(device, &bd);
    bd.size = s->ubufSize / 2; s->ubuf1 = wgpuDeviceCreateBuffer(device, &bd);
    WGPUBindGroupEntry e = { 0 }; e.binding = 0; e.buffer = s->ubuf; e.size = 512;
    WGPUBindGroupDescriptor d = { 0 }; d.layout = layout0; d.entryCount = 1; d.entries = &e;
    s->bind = wgpuDeviceCreateBindGroup(device, &d);
    e.buffer = s->ubuf1; e.size = 256; d.layout = layout1;
    s->bind1 = wgpuDeviceCreateBindGroup(device, &d);
  }
  J *cam = jget(fr, "camera");
  float eye[3], target[3], up[3], view_m[16], proj[16], vp[16];
  jvec(jget(cam, "eye"), eye, 3, 0); jvec(jget(cam, "target"), target, 3, 0); jvec(jget(cam, "up"), up, 3, 0);
  if (!jhas(cam, "up")) { up[0] = 0; up[1] = 1; up[2] = 0; }
  lookAt(eye, target, up, view_m);
  if (jhas(cam, "ortho")) orthographic((float)jnum(jget(cam, "ortho"), 1), tg->aspect, (float)jnum(jget(cam, "near"), 0.1), (float)jnum(jget(cam, "far"), 1000), proj);
  else perspective((float)jnum(jget(cam, "fov"), 60), tg->aspect, (float)jnum(jget(cam, "near"), 0.1), (float)jnum(jget(cam, "far"), 1000), proj);
  mmul(proj, view_m, vp); memcpy(tg->vp, vp, sizeof vp);
  J *L = jget(fr, "light"), *F = jget(fr, "fog");
  float *u = xcalloc((size_t)(n ? n : 1) * 128, sizeof(float));
  uint8_t *own = xcalloc((size_t)(n ? n : 1) * 256, 1);
  for (int i = 0; i < n; i++) {
    J *it = items[i].it; float *ui = u + i * 128;
    float p[3], r[3], sc[3], m[16];
    jvec(jget(it, "pos"), p, 3, 0); jvec(jget(it, "rot"), r, 3, 0); jvec(jget(it, "scale"), sc, 3, 1);
    modelOf(p, r, sc, m);
    mmul(vp, m, ui); memcpy(ui + 16, m, 64); memcpy(ui + 56, view_m, 64); memcpy(ui + 72, proj, 64);
    J *col = jget(it, "color"); jvec(col, ui + 32, 4, 1); if (col->len == 3) ui[35] = 1;
    float ld[3]; jvec(jget(L, "dir"), ld, 3, 0); v3norm(ld);
    ui[36] = ld[0]; ui[37] = ld[1]; ui[38] = ld[2]; ui[39] = jtrue(jget(it, "lit")) || !jhas(it, "lit") ? 1 : 0;
    jvec(jget(L, "color"), ui + 40, 3, 1); ui[43] = (float)jnum(jget(L, "ambient"), 0.3);
    // (the lights: a frame's, or its one light)
    J *ls = jget(fr, "lights");
    if (ls->len) {
      ui[43] = (float)jnum(jget(fr, "ambient"), 0.3);
      for (int k = 0; k < ls->len && k < 4; k++) {
        J *l = ls->items[k]; float *q = ui + 88 + 8 * k;
        int point = !strcmp(jstr(jget(l, "kind")), "point");
        if (point) jvec(jget(l, "pos"), q, 3, 0); else { jvec(jget(l, "dir"), q, 3, 0); v3norm(q); }
        q[3] = point ? 2 : 1; jvec(jget(l, "color"), q + 4, 3, 1); q[7] = (float)jnum(jget(l, "range"), 0);
      }
    } else { memcpy(ui + 88, ld, 12); ui[91] = 1; jvec(jget(L, "color"), ui + 92, 3, 1); }
    float fn = (float)jnum(jget(F, "near"), 0), ff = (float)jnum(jget(F, "far"), 0);
    jvec(jget(F, "color"), ui + 44, 3, 0); ui[47] = ff > fn ? 1 : 0;
    ui[48] = fn; ui[49] = ff;
    memcpy(ui + 52, eye, 12);
    if (items[i].nown) own_pack(items[i].own, items[i].nown, own + i * 256);
  }
  if (n) { wgpuQueueWriteBuffer(queue, s->ubuf, 0, u, (size_t)n * 512); wgpuQueueWriteBuffer(queue, s->ubuf1, 0, own, (size_t)n * 256); }
  free(u); free(own);
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device, NULL);
  // (items drawn as many times as a buffer's element says (counted): their
  // draws' arguments, made on the GPU first)
  WGPUBuffer *dargs = xcalloc((size_t)(n ? n : 1), sizeof(WGPUBuffer));
  for (int i = 0; i < n; i++) {
    J *cn = jget(items[i].it, "count"); const char *cb = jstr(jget(cn, "buffer"));
    if (!cb[0]) continue;
    Buf *c = buf_find(s, cb), *ib = items[i].inst ? buf_find(s, jstr(jget(items[i].inst, "name"))) : NULL;
    if (!c) { warn("scene: no buffer %s (an item's count)", cb); continue; }
    WGPUBufferDescriptor bd = { 0 }; bd.size = 20; bd.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_Indirect;
    dargs[i] = wgpuDeviceCreateBuffer(device, &bd);
    uint32_t pv[4] = { (uint32_t)jnum(jget(cn, "at"), 0), ib ? ib->n : 1, mesh_find(s, jstr(jget(items[i].it, "mesh")))->count, 0 };
    WGPUBuffer pu = gpu_buffer(pv, 16, WGPUBufferUsage_Uniform);
    WGPUBindGroupEntry pe[3] = { ent(0, c->buf, c->size), ent(1, dargs[i], 20), ent(2, pu, 16) };
    dispatch(enc, pipe_of(s, xstrdup(PREP_DRAW)), pe, 3, 1);
    wgpuBufferRelease(pu);
  }
  J *cj = jget(fr, "clear");
  float c[4]; jvec(cj, c, 4, 0); if (cj->len < 4) c[3] = 1;
  WGPUTextureView mv = tg->samples > 1 ? view_of(s->msaa) : NULL, dv = tg->depth ? tg->depth : view_of(tg->samples > 1 ? s->depth : s->depth1);
  WGPURenderPassColorAttachment ca[4]; memset(ca, 0, sizeof ca);
  for (int k = 0; k < tg->n; k++) {
    ca[k].view = mv ? mv : tg->views[k]; ca[k].resolveTarget = mv ? tg->views[k] : NULL;
    ca[k].loadOp = WGPULoadOp_Clear; ca[k].storeOp = mv ? WGPUStoreOp_Discard : WGPUStoreOp_Store;
    ca[k].clearValue = (WGPUColor){ c[0], c[1], c[2], c[3] }; ca[k].depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
  }
  WGPURenderPassDepthStencilAttachment da = { 0 };
  da.view = dv; da.depthClearValue = 1; da.depthLoadOp = WGPULoadOp_Clear; da.depthStoreOp = WGPUStoreOp_Store;
  WGPURenderPassDescriptor rp = { 0 }; rp.colorAttachmentCount = (size_t)tg->n; rp.colorAttachments = ca; rp.depthStencilAttachment = &da;
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
  float vx = 0, vy = 0, vw = (float)w, vh = (float)h;
  if (tg->samples > 1) viewport(s, w, h, &vx, &vy, &vw, &vh);
  wgpuRenderPassEncoderSetViewport(pass, vx, vy, vw, vh, 0, 1);
  WGPUBindGroup *tbs = xcalloc((size_t)(n ? n : 1), sizeof(WGPUBindGroup));
  for (int i = 0; i < n; i++) {
    Item *it = &items[i];
    Mesh *m = mesh_find(s, jstr(jget(it->it, "mesh")));
    WGPURenderPipeline p = pipeline_of(s, it, tg, jstr(jget(fr, "blend"))[0] ? jstr(jget(fr, "blend")) : "alpha", m->topology);
    if (!p) continue;
    int missing = 0;
    if (it->attrs) for (int a = 0; a < it->attrs->len && a < 8; a++) {
      const char *an = jstr(jget(it->attrs->items[a], "name")); int k = (int)jnum(jget(it->attrs->items[a], "k"), 1), found = 0;
      for (int q = 0; q < m->nattrs; q++) if (!strcmp(m->attrs[q].name, an) && m->attrs[q].k == k) found = 1;
      if (!found) { warn("scene: mesh %s has no attribute %s of %d numbers a vertex", m->name, an, k); missing = 1; }
    }
    if (missing) continue;
    wgpuRenderPassEncoderSetPipeline(pass, p);
    uint32_t off = (uint32_t)i * 512, off1 = (uint32_t)i * 256;
    wgpuRenderPassEncoderSetBindGroup(pass, 0, s->bind, 1, &off);
    if (it->nown) wgpuRenderPassEncoderSetBindGroup(pass, 1, s->bind1, 1, &off1);
    else if (it->inst || it->ntex) wgpuRenderPassEncoderSetBindGroup(pass, 1, bindNone, 0, NULL);
    Buf *ib = it->inst ? buf_find(s, jstr(jget(it->inst, "name"))) : NULL;
    if (ib) wgpuRenderPassEncoderSetBindGroup(pass, 2, instBind(ib), 0, NULL);
    else if (it->ntex) wgpuRenderPassEncoderSetBindGroup(pass, 2, bindNone, 0, NULL);
    if (it->ntex) {
      WGPUBindGroupEntry te[24]; memset(te, 0, sizeof te); WGPUTextureView tv[8]; int ne = 0; char kinds[9]; tex_kinds(s, it, kinds);
      for (int k = 0; k < it->ntex; k++) {
        Tex *x = tex_of(s, jstr(jget(it->tex[k], "name")));
        tv[k] = view_of(x->tex);
        te[ne].binding = (uint32_t)(2 * k); te[ne].textureView = tv[k]; ne++;
        te[ne].binding = (uint32_t)(2 * k + 1); te[ne].sampler = sampler_of(x); ne++;
        if (kinds[k] == 'd') { te[ne].binding = (uint32_t)(16 + k); te[ne].buffer = x->vp; te[ne].size = 64; ne++; }
      }
      WGPUBindGroupDescriptor bd = { 0 }; bd.layout = tex_layout(kinds); bd.entryCount = (size_t)ne; bd.entries = te;
      tbs[i] = wgpuDeviceCreateBindGroup(device, &bd);
      for (int k = 0; k < it->ntex; k++) wgpuTextureViewRelease(tv[k]);
      wgpuRenderPassEncoderSetBindGroup(pass, 3, tbs[i], 0, NULL);
    }
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, m->pos, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 1, m->nor, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 2, m->col, 0, WGPU_WHOLE_SIZE);
    if (it->attrs) for (int a = 0; a < it->attrs->len && a < 8; a++) {
      const char *an = jstr(jget(it->attrs->items[a], "name"));
      for (int q = 0; q < m->nattrs; q++) if (!strcmp(m->attrs[q].name, an)) wgpuRenderPassEncoderSetVertexBuffer(pass, (uint32_t)(3 + a), m->attrs[q].buf, 0, WGPU_WHOLE_SIZE);
    }
    wgpuRenderPassEncoderSetIndexBuffer(pass, m->idx, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    if (dargs[i]) wgpuRenderPassEncoderDrawIndexedIndirect(pass, dargs[i], 0);
    else wgpuRenderPassEncoderDrawIndexed(pass, m->count, ib ? ib->n : 1, 0, 0, 0);
  }
  wgpuRenderPassEncoderEnd(pass); wgpuRenderPassEncoderRelease(pass);
  if (mv) wgpuTextureViewRelease(mv);
  if (!tg->depth) wgpuTextureViewRelease(dv);
  for (int i = 0; i < n; i++) if (tbs[i]) wgpuBindGroupRelease(tbs[i]);
  for (int i = 0; i < n; i++) if (dargs[i]) wgpuBufferRelease(dargs[i]);
  free(tbs); free(items); free(dargs);
  return enc;
}
static Target screen_of(Scene *s, WGPUTextureView view, WGPUTextureFormat fmt, int w, int h) {
  Target t; memset(&t, 0, sizeof t);
  t.views[0] = view; t.fmts[0] = fmt; t.n = 1; t.w = w; t.h = h; t.samples = SAMPLES; t.aspect = (float)s->w / (float)s->h;
  return t;
}
// (a frame's textures; 0 with err if one is missing or two differ in size)
static int tex_target(Scene *s, J *names, const char *depth, Target *t, WGPUTextureView *made) {
  memset(t, 0, sizeof *t);
  t->n = names->len < 4 ? names->len : 4; t->samples = 1;
  for (int k = 0; k <= t->n; k++) {
    const char *name = k < t->n ? jstr(names->items[k]) : depth;
    if (k == t->n && !depth[0]) break;
    Tex *x = tex_of(s, name);
    if (!x) { warn("scene: no texture %s", name); return 0; }
    if ((k == t->n) != (x->fmt == WGPUTextureFormat_Depth32Float)) { warn(k == t->n ? "scene: %s is not a depth texture" : "scene: %s is a depth texture: drawn into by depthInto", name); return 0; }
    if (k && (x->w != t->w || x->h != t->h)) { warn("scene: textures drawn into at once are one size"); return 0; }
    WGPUTextureView v = view_level(x->tex, 0);
    if (k < t->n) { t->fmts[k] = x->fmt; made[k] = t->views[k] = v; } else made[4] = t->depth = v;
    if (!k) { t->w = x->w; t->h = x->h; t->aspect = x->width && x->height ? (float)x->w / (float)x->h : (float)s->w / (float)s->h; }
  }
  return 1;
}
// (a texture's mipmaps, each from the one before (the mean of 2 x 2 of its
// texels), after it is drawn into or given)
static const char *MIP_WGSL =
  "@group(0) @binding(0) var src: texture_2d<f32>;\n"
  "@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {\n"
  "  let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u));\n  return vec4f(p * 2.0 - 1.0, 0.0, 1.0);\n}\n"
  "@fragment fn fs(@builtin(position) q: vec4f) -> @location(0) vec4f {\n"
  "  let m = vec2i(textureDimensions(src)) - 1;\n  let p = vec2i(q.xy) * 2;\n"
  "  return (textureLoad(src, min(p, m), 0) + textureLoad(src, min(p + vec2i(1, 0), m), 0)\n"
  "        + textureLoad(src, min(p + vec2i(0, 1), m), 0) + textureLoad(src, min(p + vec2i(1, 1), m), 0)) * 0.25;\n}\n";
static WGPURenderPipeline mipPipes[16]; static WGPUTextureFormat mipFmts[16]; static int nmipPipes;
static WGPUBindGroupLayout mipLayout;
static WGPURenderPipeline mip_pipe(WGPUTextureFormat f) {
  for (int i = 0; i < nmipPipes; i++) if (mipFmts[i] == f) return mipPipes[i];
  if (!mipLayout) {
    WGPUBindGroupLayoutEntry e = { 0 }; e.binding = 0; e.visibility = WGPUShaderStage_Fragment;
    e.texture.sampleType = WGPUTextureSampleType_UnfilterableFloat; e.texture.viewDimension = WGPUTextureViewDimension_2D;
    WGPUBindGroupLayoutDescriptor d = { 0 }; d.entryCount = 1; d.entries = &e;
    mipLayout = wgpuDeviceCreateBindGroupLayout(device, &d);
  }
  WGPUShaderSourceWGSL src = { 0 }; src.chain.sType = WGPUSType_ShaderSourceWGSL; src.code = SV(MIP_WGSL);
  WGPUShaderModuleDescriptor md = { 0 }; md.nextInChain = &src.chain;
  WGPUShaderModule mod = wgpuDeviceCreateShaderModule(device, &md);
  WGPUPipelineLayoutDescriptor pd = { 0 }; pd.bindGroupLayoutCount = 1; pd.bindGroupLayouts = &mipLayout;
  WGPUColorTargetState ct = { 0 }; ct.format = f; ct.writeMask = WGPUColorWriteMask_All;
  WGPUFragmentState fst = { 0 }; fst.module = mod; fst.entryPoint = SV("fs"); fst.targetCount = 1; fst.targets = &ct;
  WGPURenderPipelineDescriptor rd = { 0 };
  rd.layout = wgpuDeviceCreatePipelineLayout(device, &pd);
  rd.vertex.module = mod; rd.vertex.entryPoint = SV("vs"); rd.fragment = &fst;
  rd.primitive.topology = WGPUPrimitiveTopology_TriangleList; rd.multisample.count = 1; rd.multisample.mask = 0xFFFFFFFF;
  WGPURenderPipeline p = wgpuDeviceCreateRenderPipeline(device, &rd);
  if (nmipPipes < 16) { mipFmts[nmipPipes] = f; mipPipes[nmipPipes++] = p; }
  return p;
}
static void make_mips(WGPUCommandEncoder enc, Tex *t) {
  if (!t->tex || t->levels < 2) return;
  WGPURenderPipeline p = mip_pipe(t->fmt);
  for (int l = 1; l < t->levels; l++) {
    WGPUTextureView from = view_level(t->tex, l - 1), to = view_level(t->tex, l);
    WGPUBindGroupEntry be = { 0 }; be.binding = 0; be.textureView = from;
    WGPUBindGroupDescriptor bd = { 0 }; bd.layout = mipLayout; bd.entryCount = 1; bd.entries = &be;
    WGPUBindGroup bg = wgpuDeviceCreateBindGroup(device, &bd);
    WGPURenderPassColorAttachment ca = { 0 };
    ca.view = to; ca.loadOp = WGPULoadOp_Clear; ca.storeOp = WGPUStoreOp_Store; ca.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    WGPURenderPassDescriptor rp = { 0 }; rp.colorAttachmentCount = 1; rp.colorAttachments = &ca;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    wgpuRenderPassEncoderSetPipeline(pass, p); wgpuRenderPassEncoderSetBindGroup(pass, 0, bg, 0, NULL);
    wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass); wgpuRenderPassEncoderRelease(pass);
    wgpuBindGroupRelease(bg); wgpuTextureViewRelease(from); wgpuTextureViewRelease(to);
  }
}
// (one frame, into its textures or onto scr: its encoder, or NULL)
static WGPUCommandEncoder render_one(Scene *s, J *fr, Target *scr) {
  if (!jhas(fr, "target")) return render(s, fr, scr);
  Target t; WGPUTextureView made[5] = { 0 }; const char *depth = jstr(jget(fr, "depthTarget"));
  WGPUCommandEncoder enc = tex_target(s, jget(fr, "target"), depth, &t, made) ? render(s, fr, &t) : NULL;
  for (int k = 0; k < 5; k++) if (made[k]) wgpuTextureViewRelease(made[k]);
  if (!enc) return NULL;
  // (a depth texture's camera, for reading it; textures' mipmaps)
  if (depth[0]) { Tex *x = tex_of(s, depth); wgpuQueueWriteBuffer(queue, x->vp, 0, t.vp, 64); }
  J *names = jget(fr, "target");
  for (int k = 0; k < names->len && k < 4; k++) make_mips(enc, tex_of(s, jstr(names->items[k])));
  return enc;
}
static void submit(WGPUCommandEncoder enc);
// (a frame and the frames before it (passes), each submitted in turn: the
// uniforms are written for each)
static WGPUCommandEncoder draw_all(Scene *s, J *fr, Target *scr) {
  J *ps = jget(fr, "passes");
  for (int i = 0; i < ps->len; i++) { WGPUCommandEncoder e = render_one(s, ps->items[i], scr); if (e) submit(e); }
  WGPUCommandEncoder e = render_one(s, fr, scr);
  return e ? e : wgpuDeviceCreateCommandEncoder(device, NULL);
}
static uint16_t half(float x) {
  uint32_t b; memcpy(&b, &x, 4);
  uint32_t sgn = (b >> 16) & 0x8000, e = (b >> 23) & 0xff, m = b & 0x7fffff;
  if (e == 0xff) return (uint16_t)(sgn | 0x7c00 | (m ? 0x200 : 0));
  int e2 = (int)e - 127 + 15;
  if (e2 >= 0x1f) return (uint16_t)(sgn | 0x7c00);
  if (e2 <= 0) { if (e2 < -10) return (uint16_t)sgn; uint32_t mm = (m | 0x800000) >> (1 - e2); return (uint16_t)(sgn | ((mm + 0x1000) >> 13)); }
  return (uint16_t)(sgn | (((uint32_t)e2 << 10) + ((m + 0x1000) >> 13)));
}
// (scene.texture: (name; width; height; format; data, r g b a numbers))
static void texture_msg(Scene *s, J *d) {
  static const struct { const char *name; WGPUTextureFormat f; int bytes; } F[] = {
    { "rgba8", WGPUTextureFormat_RGBA8Unorm, 1 }, { "rgba16f", WGPUTextureFormat_RGBA16Float, 2 }, { "rgba32f", WGPUTextureFormat_RGBA32Float, 4 },
    { "r8", WGPUTextureFormat_R8Unorm, 0 }, { "r16f", WGPUTextureFormat_R16Float, 0 }, { "r32f", WGPUTextureFormat_R32Float, 0 },
    { "rg8", WGPUTextureFormat_RG8Unorm, 0 }, { "rg16f", WGPUTextureFormat_RG16Float, 0 }, { "rg32f", WGPUTextureFormat_RG32Float, 0 },
    { "depth", WGPUTextureFormat_Depth32Float, 0 } };
  const char *name = jstr(jget(d, "name")), *fmt = jstr(jget(d, "format"));
  int fi = 0;
  for (int i = 0; i < (int)(sizeof F / sizeof F[0]); i++) if (!strcmp(F[i].name, fmt)) fi = i;
  Tex *t = NULL;
  for (int i = 0; i < s->ntexs; i++) if (!strcmp(s->texs[i].name, name)) t = &s->texs[i];
  if (t) { if (t->tex) { wgpuTextureDestroy(t->tex); wgpuTextureRelease(t->tex); } }
  else { s->texs = xrealloc(s->texs, sizeof(Tex) * (size_t)(s->ntexs + 1)); t = &s->texs[s->ntexs++]; memset(t, 0, sizeof *t); t->name = xstrdup(name); }
  t->width = (int)jnum(jget(d, "width"), 0); t->height = (int)jnum(jget(d, "height"), 0);
  t->fmt = F[fi].f; t->tex = NULL; t->w = t->h = 0;
  t->filter = !strcmp(jstr(jget(d, "filter")), "nearest") ? 'n' : 'l';
  t->wrap = !strcmp(jstr(jget(d, "wrap")), "repeat") ? 'r' : !strcmp(jstr(jget(d, "wrap")), "mirror") ? 'm' : 'c';
  t->mips = jtrue(jget(d, "mipmaps")) && t->fmt != WGPUTextureFormat_Depth32Float;
  if (t->fmt == WGPUTextureFormat_Depth32Float && !t->vp) {
    float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    t->vp = gpu_buffer(id, 64, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
  }
  J *data = jget(d, "data"); int bytes = F[fi].bytes;
  if (data->len && t->width && t->height && bytes) {
    tex_of(s, name);
    size_t n = (size_t)t->width * (size_t)t->height * 4;
    uint8_t *px = xcalloc(n, (size_t)bytes);
    for (size_t i = 0; i < n; i++) {
      double v = jnum(jat(data, (int)i), 0);
      if (bytes == 2) ((uint16_t *)px)[i] = half((float)v);
      else if (bytes == 4) ((float *)px)[i] = (float)v;
      else px[i] = (uint8_t)lround((v < 0 ? 0 : v > 1 ? 1 : v) * 255);
    }
    WGPUTexelCopyTextureInfo dst = { 0 }; dst.texture = t->tex; dst.aspect = WGPUTextureAspect_All;
    WGPUTexelCopyBufferLayout lay = { 0 }; lay.bytesPerRow = (uint32_t)t->width * 4 * (uint32_t)bytes; lay.rowsPerImage = (uint32_t)t->height;
    WGPUExtent3D ext = { (uint32_t)t->width, (uint32_t)t->height, 1 };
    wgpuQueueWriteTexture(queue, &dst, px, n * (size_t)bytes, &lay, &ext);
    free(px);
    if (t->levels > 1) { WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device, NULL); make_mips(enc, t); submit(enc); }
  }
}
static void submit(WGPUCommandEncoder enc) {
  WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, NULL);
  wgpuQueueSubmit(queue, 1, &cb);
  wgpuCommandBufferRelease(cb); wgpuCommandEncoderRelease(enc);
}
static void draw(Scene *s, J *fr) {
  if (!device || s->closed) return;
  if (offscreen) {
    WGPUTextureView v = view_of(s->target);
    Target scr = screen_of(s, v, s->format, s->w, s->h);
    submit(draw_all(s, fr, &scr));
    wgpuTextureViewRelease(v);
    return;
  }
  if (!s->fbw || !s->fbh) return;
  WGPUSurfaceTexture st = { 0 };
  double t0 = secs();
  wgpuSurfaceGetCurrentTexture(s->surface, &st);
  double t1 = secs();
  if (debug && (st.status > WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal || t1 - t0 > 0.02))
    fprintf(stderr, "milang-scene3d %.3f texture: status %d after %.3f s\n", t1, (int)st.status, t1 - t0);
  if (st.status == WGPUSurfaceGetCurrentTextureStatus_Outdated || st.status == WGPUSurfaceGetCurrentTextureStatus_Lost) {
    if (st.texture) wgpuTextureRelease(st.texture);
    configure(s); return;
  }
  if (st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal && st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
    if (st.texture) wgpuTextureRelease(st.texture);
    return;
  }
  WGPUTextureView v = view_of(st.texture);
  Target scr = screen_of(s, v, s->format, (int)wgpuTextureGetWidth(st.texture), (int)wgpuTextureGetHeight(st.texture));
  submit(draw_all(s, fr, &scr));
  double t2 = secs();
  wgpuSurfacePresent(s->surface);
  double t3 = secs();
  if (debug && (t2 - t1 > 0.02 || t3 - t2 > 0.02)) fprintf(stderr, "milang-scene3d %.3f drawn in %.3f s, presented in %.3f s\n", t3, t2 - t1, t3 - t2);
  wgpuTextureViewRelease(v); wgpuTextureRelease(st.texture);
}
static void draw_last(Scene *s) { if (s->last) draw(s, s->last); }

// ── reading back: a buffer's bytes ──────────────────────────────────
static void onMapped(WGPUMapAsyncStatus st, WGPUStringView msg, void *u1, void *u2) {
  (void)u2; *(int *)u1 = st == WGPUMapAsyncStatus_Success ? 1 : -1;
  if (st != WGPUMapAsyncStatus_Success) warn("reading a buffer: %.*s", (int)msg.length, msg.data ? msg.data : "");
}
// (the bytes of buffer src from off, n of them: malloc'd, or NULL)
static uint8_t *read_bytes(WGPUBuffer src, uint64_t off, uint64_t n) {
  uint64_t size = n < 16 ? 16 : (n + 3) & ~(uint64_t)3;
  WGPUBufferDescriptor bd = { 0 }; bd.size = size; bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
  WGPUBuffer out = wgpuDeviceCreateBuffer(device, &bd);
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device, NULL);
  if (n) wgpuCommandEncoderCopyBufferToBuffer(enc, src, off, out, 0, (n + 3) & ~(uint64_t)3);
  submit(enc);
  int done = 0;
  WGPUBufferMapCallbackInfo ci = { 0 }; ci.mode = WGPUCallbackMode_AllowProcessEvents; ci.callback = onMapped; ci.userdata1 = &done;
  wgpuBufferMapAsync(out, WGPUMapMode_Read, 0, size, ci);
  while (!done) { wgpuDevicePoll(device, 1, NULL); wgpuInstanceProcessEvents(instance); }
  uint8_t *r = NULL;
  if (done > 0) {
    r = xmalloc(n ? n : 1);
    const void *p = wgpuBufferGetConstMappedRange(out, 0, size);
    if (n) memcpy(r, p, n);
    wgpuBufferUnmap(out);
  }
  wgpuBufferDestroy(out); wgpuBufferRelease(out);
  return r;
}

// ── compute ─────────────────────────────────────────────────────────
static const WGPUBufferUsage STORE = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst | WGPUBufferUsage_Vertex;
// (buffer name: n elements of layout L, its bytes data if any; the old one
// kept if it is the size; NULL with err if too large)
static Buf *keep(Scene *s, const char *name, Lay *L, uint32_t n, const void *data, const char **err) {
  int stride = lay_stride(L);
  uint64_t size = (uint64_t)n * (uint64_t)stride; if (size < 16) size = 16;
  uint64_t lim = limits.maxStorageBufferBindingSize < limits.maxBufferSize ? limits.maxStorageBufferBindingSize : limits.maxBufferSize;
  if (size > lim) {
    static char msg[256];
    snprintf(msg, sizeof msg, "scene3d: buffer %s would be %llu bytes, more than this device's %llu", name, (unsigned long long)size, (unsigned long long)lim);
    *err = msg; lay_free(L); return NULL;
  }
  Buf *b = buf_find(s, name);
  if (b && b->size != size) {
    wgpuBufferDestroy(b->buf); wgpuBufferRelease(b->buf);
    if (b->inst) wgpuBindGroupRelease(b->inst);
    b->buf = NULL; b->inst = NULL;
  }
  if (!b) {
    s->bufs = xrealloc(s->bufs, sizeof(Buf) * (size_t)(s->nbufs + 1)); b = &s->bufs[s->nbufs++];
    memset(b, 0, sizeof *b); b->name = xstrdup(name);
  }
  if (!b->buf) { WGPUBufferDescriptor bd = { 0 }; bd.size = size; bd.usage = STORE; b->buf = wgpuDeviceCreateBuffer(device, &bd); }
  if (data && n) wgpuQueueWriteBuffer(queue, b->buf, 0, data, (size_t)n * (size_t)stride);
  lay_free(b->layout); b->layout = L; b->n = n; b->stride = stride; b->size = size;
  SB sg = { 0 }; lay_sig(L, &sg); free(b->sig); b->sig = sb_take(&sg);
  return b;
}
// (subgroups: the mg_sg<op>_<type> a module calls, defined: the GPU's
// subgroup ops in a kernel on a device with them, else a subgroup of one's;
// the GPU's lane and size from main's built-ins)
// (f16s: WGSL's enable f16 where the device has them, else f32s for them)
static int is_word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
static char *with_f16(char *code) {
  static const char *from[] = { "f16", "vec2h", "vec3h", "vec4h" }, *to[] = { "f32", "vec2f", "vec3f", "vec4f" };
  int uses = 0;
  for (int t = 0; t < 4; t++) for (const char *p = strstr(code, from[t]); p; p = strstr(p + 1, from[t]))
    if ((p == code || !is_word(p[-1])) && !is_word(p[strlen(from[t])])) uses = 1;
  if (!uses) return code;
  SB out = { 0 };
  if (hasF16) { sb_add(&out, "enable f16;\n"); sb_add(&out, code); free(code); return sb_take(&out); }
  for (const char *p = code; *p; ) {
    int done = 0;
    if (p == code || !is_word(p[-1]))
      for (int t = 0; t < 4 && !done; t++) { size_t n = strlen(from[t]); if (!strncmp(p, from[t], n) && !is_word(p[n])) { sb_add(&out, to[t]); p += n; done = 1; } }
    if (!done) { sb_addn(&out, p, 1); p++; }
  }
  free(code); return sb_take(&out);
}
static char *with_subgroups(char *code, int compute) {
  code = with_f16(code);
  if (!strstr(code, "mg_sg")) return code;
  int real = compute && hasSubgroups;
  SB defs = { 0 }; char seen[64][48]; int nseen = 0;
  for (const char *p = strstr(code, "mg_sg"); p; p = strstr(p + 5, "mg_sg")) {
    char op[24] = { 0 }, ty[16] = { 0 }; int i = 0; const char *q = p + 5;
    while (*q && *q != '_' && i < 23) op[i++] = *q++;
    if (*q != '_') continue;
    q++; i = 0;
    while (*q && *q != '(' && i < 15) ty[i++] = *q++;
    if (*q != '(' || !op[0] || !ty[0]) continue;
    char key[48]; snprintf(key, sizeof key, "%s_%s", op, ty);
    int dup = 0; for (int j = 0; j < nseen; j++) if (!strcmp(seen[j], key)) dup = 1;
    if (dup || nseen >= 64) continue;
    strcpy(seen[nseen++], key);
    if (!strcmp(op, "Elect")) sb_addf(&defs, "fn mg_sgElect_bool() -> bool { return %s; }\n", real ? "subgroupBroadcastFirst(mg_sgl) == mg_sgl" : "true");
    else if (!strcmp(op, "Lane")) sb_addf(&defs, "fn mg_sgLane_i32() -> i32 { return %s; }\n", real ? "i32(mg_sgl)" : "0");
    else if (!strcmp(op, "Size")) sb_addf(&defs, "fn mg_sgSize_i32() -> i32 { return %s; }\n", real ? "i32(mg_sgs)" : "1");
    else if (!strcmp(op, "Shuffle")) sb_addf(&defs, "fn mg_sgShuffle_%s(x: %s, l: i32) -> %s { return %s; }\n", ty, ty, ty, real ? "subgroupShuffle(x, u32(l))" : "x");
    else if (!strcmp(op, "ExclusiveAdd") && !real) sb_addf(&defs, "fn mg_sgExclusiveAdd_%s(x: %s) -> %s { return %s(); }\n", ty, ty, ty, ty);
    else { char call[48]; snprintf(call, sizeof call, "subgroup%s(x)", op); sb_addf(&defs, "fn mg_sg%s_%s(x: %s) -> %s { return %s; }\n", op, ty, ty, ty, real ? call : "x"); }
  }
  SB out = { 0 };
  // (naga has subgroups without WGSL's enable subgroups, which it refuses)
  if (real) sb_add(&out, "diagnostic(off, subgroup_uniformity);\nvar<private> mg_sgl: u32;\nvar<private> mg_sgs: u32;\n");
  const char *m = real ? strstr(code, "fn main(") : NULL;
  if (m) {
    const char *brace = strchr(m, '{');
    sb_addn(&out, code, (size_t)(m - code) + 8);
    sb_add(&out, "@builtin(subgroup_invocation_id) mg_sgli: u32, @builtin(subgroup_size) mg_sgsi: u32, ");
    sb_addn(&out, m + 8, (size_t)(brace - (m + 8)) + 1);
    sb_add(&out, "\n  mg_sgl = mg_sgli; mg_sgs = mg_sgsi;");
    sb_add(&out, brace + 1);
  } else sb_add(&out, code);
  sb_add(&out, "\n"); sb_add(&out, defs.s ? defs.s : "");
  free(defs.s); free(code);
  return sb_take(&out);
}
// (a kernel's WGSL, as scene3d-web's kernelWgsl: its ins, its out
// (atomics for accumulate's, pairs of u32s for order's), its uniforms,
// mg_n where its entry reads it, a bin's counts, its functions, its entry)
static const char *opName(const char *op) {
  return !strcmp(op, "min") ? "atomicMin" : !strcmp(op, "max") ? "atomicMax" : !strcmp(op, "and") ? "atomicAnd"
       : !strcmp(op, "or") ? "atomicOr" : !strcmp(op, "xor") ? "atomicXor" : "atomicAdd";
}
static const char *keyTo(const char *t) {
  return !strcmp(t, "i32") ? "bitcast<u32>(k) ^ 0x80000000u"
       : !strcmp(t, "f32") ? "select(bitcast<u32>(k) | 0x80000000u, ~bitcast<u32>(k), (bitcast<u32>(k) & 0x80000000u) != 0u)" : "k";
}
static const char *keyFrom(const char *t) {
  return !strcmp(t, "i32") ? "bitcast<i32>(x ^ 0x80000000u)"
       : !strcmp(t, "f32") ? "bitcast<f32>(select(~x, x ^ 0x80000000u, (x & 0x80000000u) != 0u))" : "x";
}
static void touch(SB *b, J *ins) { for (int j = 0; j < ins->len; j++) sb_addf(b, "\n  _ = arrayLength(&mgb_%s);", jstr(jget(ins->items[j], "id"))); }
static void entry_of(SB *b, J *k, int S, int packed) {
  const char *kind = jstr(jget(k, "kind")); J *ins = jget(k, "ins"), *outs = jget(k, "outs");
  int tiled = !strcmp(kind, "tiled");
  if (tiled) sb_addf(b, "\nvar<workgroup> mg_tile: array<%s, %d>;", jstr(jget(k, "srcTy")), S);
  sb_addf(b, "\n@compute @workgroup_size(%d) fn main(@builtin(global_invocation_id) g: vec3u, @builtin(num_workgroups) nw: vec3u%s) {\n"
             "  let i = g.x + g.y * nw.x * %du;", S, tiled ? ", @builtin(local_invocation_index) l: u32" : "", S);
  if (!strcmp(kind, "scatter") || !strcmp(kind, "accumulate")) {
    sb_add(b, "\n  if (i >= mg_n.x) { return; }"); touch(b, ins);
    sb_add(b, "\n  let r = mg_kernel(i32(i));\n  if (r.mat >= 0 && u32(r.mat) < arrayLength(&mg_out)) { ");
    if (!strcmp(kind, "scatter")) sb_add(b, "mg_out[r.mat] = r.mval;"); else sb_addf(b, "_ = %s(&mg_out[r.mat], r.mval);", opName(jstr(jget(k, "op"))));
    sb_add(b, " }\n}");
  } else if (!strcmp(kind, "bin") && packed) {
    // (packed: bin c's elements from starts[c], as many as starts[c + 1]
    // - starts[c] leaves room for)
    sb_add(b, "\n  if (i >= mg_n.x) { return; }"); touch(b, ins);
    sb_add(b, "\n  _ = arrayLength(&mg_out);\n  let c = mg_kernel(i32(i));\n  if (c >= 0 && u32(c) + 1u < arrayLength(&mg_starts)) {\n"
              "    let s = atomicAdd(&mg_counts[c], 1);\n    let b0 = mg_starts[c];\n"
              "    if (s < mg_starts[c + 1] - b0 && u32(b0 + s) < arrayLength(&mg_out)) { mg_out[b0 + s] = i32(i); }\n  }\n}");
  } else if (!strcmp(kind, "bin")) {
    sb_add(b, "\n  if (i >= mg_n.x) { return; }"); touch(b, ins);
    sb_addf(b, "\n  _ = arrayLength(&mg_out);\n  let c = mg_kernel(i32(i));\n  if (c >= 0 && u32(c) < arrayLength(&mg_counts)) {\n"
               "    let s = atomicAdd(&mg_counts[c], 1);\n    if (s < i32(mg_n.y)) { mg_out[c * i32(mg_n.y) + s] = i32(i); }\n  }\n}");
  } else if (!strcmp(kind, "scan")) {
    sb_add(b, "\n  if (i >= arrayLength(&mg_out)) { return; }"); touch(b, ins);
    sb_addf(b, "\n  if (i < mg_n.x) { mg_out[i] = mg_kernel(i32(i)); } else { mg_out[i] = %s(0); }\n}", jstr(jget(k, "key")));
  } else if (!strcmp(kind, "order")) {
    sb_add(b, "\n  if (i >= arrayLength(&mg_out)) { return; }"); touch(b, ins);
    sb_addf(b, "\n  if (i < mg_n.x) { let k = mg_kernel(i32(i)); mg_out[i] = vec2u(%s, i); } else { mg_out[i] = vec2u(0xffffffffu, 0xffffffffu); }\n}", keyTo(jstr(jget(k, "key"))));
  } else if (tiled) {
    const char *src = jstr(jget(k, "src"));
    sb_addf(b, "\n  let live = i < arrayLength(&mg_out);\n  let m = arrayLength(&mgb_%s);", src); touch(b, ins);
    sb_addf(b, "\n  var acc: %s;\n  for (var t = 0u; t < m; t += %du) {\n    if (t + l < m) { mg_tile[l] = mgb_%s[t + l]; }\n    workgroupBarrier();\n"
               "    if (live) {\n      let e = min(%du, m - t);\n      for (var q = 0u; q < e; q++) { acc = mg_combine(acc, mg_kernel(i32(i), i32(t + q), mg_tile[q])); }\n    }\n"
               "    workgroupBarrier();\n  }\n  if (live) { mg_out[i] = acc; }\n}", jstr(jget(k, "outTy")), S, src, S);
  } else if (outs->len) {
    // (split: each field into its buffer; an update's me made of theirs)
    int upd = !strcmp(kind, "update");
    sb_add(b, "\n  if (i >= mg_n.x) { return; }"); touch(b, ins);
    for (int j = 0; j < outs->len; j++) {
      const char *id = jstr(jget(outs->items[j], "id"));
      if (upd) sb_addf(b, "\n  if (i >= arrayLength(&mg_o_%s)) { return; }", id); else sb_addf(b, "\n  _ = arrayLength(&mg_o_%s);", id);
    }
    sb_add(b, "\n  let r = mg_kernel(i32(i)");
    if (upd) {
      sb_addf(b, ", %s(", jstr(jget(k, "outTy")));
      for (int j = 0; j < outs->len; j++) sb_addf(b, "%smg_o_%s[i]", j ? ", " : "", jstr(jget(outs->items[j], "id")));
      sb_add(b, ")");
    }
    sb_add(b, ");");
    for (int j = 0; j < outs->len; j++) sb_addf(b, "\n  mg_o_%s[i] = r.%s;", jstr(jget(outs->items[j], "id")), jstr(jget(outs->items[j], "member")));
    sb_add(b, "\n}");
  } else if (!strcmp(kind, "update")) {
    sb_add(b, "\n  if (i >= mg_n.x || i >= arrayLength(&mg_out)) { return; }"); touch(b, ins);
    sb_add(b, "\n  mg_out[i] = mg_kernel(i32(i), mg_out[i]);\n}");
  } else if (!strcmp(kind, "paint")) {
    // (each pixel of the texture painted: its colour)
    sb_add(b, "\n  let d = textureDimensions(mg_paint);\n  if (i >= d.x * d.y) { return; }"); touch(b, ins);
    sb_addf(b, "\n  let p = vec2i(i32(i %% d.x), i32(i / d.x));\n  let c = mg_kernel(p);\n  textureStore(mg_paint, p, %s);\n}",
            !strcmp(jstr(jget(k, "outTy")), "vec3f") ? "vec4f(c, 1.0)" : "c");
  } else if (!strcmp(kind, "append")) {
    sb_add(b, "\n  if (i >= mg_n.x) { return; }"); touch(b, ins);
    // (a subgroup's kept counted with one atomic: its first thread's)
    sb_add(b, "\n  _ = arrayLength(&mg_out);\n  let r = mg_kernel(i32(i));\n  let one = select(0, 1, r.mkeep);\n"
              "  let tot = mg_sgAdd_i32(one);\n  let pre = mg_sgExclusiveAdd_i32(one);\n  var base = 0;\n"
              "  if (mg_sgElect_bool()) { base = atomicAdd(&mg_counts[0], tot); }\n  base = mg_sgBroadcastFirst_i32(base);\n"
              "  if (r.mkeep) {\n    let s = base + pre;\n    if (u32(s) < arrayLength(&mg_out)) { mg_out[s] = r.mval; }\n  }\n}");
  } else {
    sb_add(b, "\n  if (i >= mg_n.x || i >= arrayLength(&mg_out)) { return; }"); touch(b, ins);
    sb_add(b, "\n  mg_out[i] = mg_kernel(i32(i));\n}");
  }
}
// (whether a kernel's code samples texture id (mgtex_<name>), with its sampler)
static int samples_tex(J *k, const char *id) {
  char nm[300]; snprintf(nm, sizeof nm, "mgsamp_%s", id + 6);
  return strstr(jstr(jget(k, "wgsl")), nm) != NULL;
}
// (a kernel's code: paint's texture of format store; the textures it
// reads, of kinds (tex_kind), at 64 + 2i and their samplers after them)
static char *kernel_wgsl(J *k, const char *store, const char *kinds, int packed) {
  SB b = { 0 };
  J *ins = jget(k, "ins"), *un = jget(k, "uniforms"), *tx = jget(k, "textures");
  const char *kind = jstr(jget(k, "kind"));
  int S = (int)jnum(jget(k, "size"), 64);
  for (int j = 0; j < ins->len; j++)
    sb_addf(&b, "@group(0) @binding(%d) var<storage, read> mgb_%s: array<%s>;\n", j, jstr(jget(ins->items[j], "id")), jstr(jget(ins->items[j], "ty")));
  for (int j = 0; j < tx->len; j++) {
    const char *id = jstr(jget(tx->items[j], "id"));
    sb_addf(&b, "@group(0) @binding(%d) var %s: texture_2d<f32>;\n", 64 + 2 * j, id);
    if (samples_tex(k, id)) sb_addf(&b, "@group(0) @binding(%d) var mgsamp_%s: sampler;\n", 65 + 2 * j, id + 6);
  }
  (void)kinds;
  if (!strcmp(kind, "paint")) sb_addf(&b, "@group(0) @binding(%d) var mg_paint: texture_storage_2d<%s, write>;\n", ins->len + 4, store);
  else if (!strcmp(kind, "accumulate")) sb_addf(&b, "@group(0) @binding(%d) var<storage, read_write> mg_out: array<atomic<%s>>;\n", ins->len, jstr(jget(k, "outTy")));
  else if (!strcmp(kind, "order")) sb_addf(&b, "@group(0) @binding(%d) var<storage, read_write> mg_out: array<vec2u>;\n", ins->len);
  else if (jget(k, "outs")->len) {
    J *outs = jget(k, "outs");
    for (int j = 0; j < outs->len; j++)
      sb_addf(&b, "@group(0) @binding(%d) var<storage, read_write> mg_o_%s: array<%s>;\n", ins->len + 4 + j, jstr(jget(outs->items[j], "id")), jstr(jget(outs->items[j], "ty")));
  }
  else sb_addf(&b, "@group(0) @binding(%d) var<storage, read_write> mg_out: array<%s>;\n", ins->len, jstr(jget(k, "outTy")));
  if (un->len) {
    sb_add(&b, "struct MgU {");
    for (int i = 0; i < un->len; i++) { UType t; if (!utype(jstr(jget(un->items[i], "ty")), &t)) t.wgsl = "f32"; sb_addf(&b, " u_%s: %s,", jstr(jget(un->items[i], "name")), t.wgsl); }
    sb_addf(&b, " }\n@group(0) @binding(%d) var<uniform> mgu: MgU;\n", ins->len + 1);
  }
  SB main = { 0 };
  J *mn = jget(k, "main");
  if (jstr(mn)[0]) sb_add(&main, jstr(mn)); else entry_of(&main, k, S, packed);
  char *mt = sb_take(&main);
  if (strstr(mt, "mg_n")) sb_addf(&b, "@group(0) @binding(%d) var<uniform> mg_n: vec4u;\n", ins->len + 2);
  if (!strcmp(kind, "bin") || !strcmp(kind, "append")) sb_addf(&b, "@group(0) @binding(%d) var<storage, read_write> mg_counts: array<atomic<i32>>;\n", ins->len + 3);
  if (packed) sb_addf(&b, "@group(0) @binding(%d) var<storage, read> mg_starts: array<i32>;\n", ins->len + 4);
  sb_add(&b, jstr(jget(k, "wgsl")));
  sb_add(&b, "\n"); sb_add(&b, mt); free(mt);
  return sb_take(&b);
}
// (a compute pipeline, by its code: kept)
static WGPUComputePipeline pipe_of(Scene *s, char *code) {
  for (int i = 0; i < s->nkerns; i++) if (!strcmp(s->kerns[i].key, code)) { free(code); return s->kerns[i].pipe; }
  int bad = 0; WGPUComputePipeline pipe = NULL;
  WGPUShaderModule m = module_of(code, &bad);
  if (!bad) { WGPUComputePipelineDescriptor cd = { 0 }; cd.compute.module = m; cd.compute.entryPoint = SV("main"); pipe = wgpuDeviceCreateComputePipeline(device, &cd); }
  wgpuShaderModuleRelease(m);
  s->kerns = xrealloc(s->kerns, sizeof(Kern) * (size_t)(s->nkerns + 1));
  s->kerns[s->nkerns++] = (Kern){ code, pipe };
  return pipe;
}
// (a run's temporary buffers: gone once it is submitted)
static WGPUBuffer temps[256]; static int ntemps;
static WGPUBuffer temp_of(uint64_t size, WGPUBufferUsage usage) {
  WGPUBufferDescriptor bd = { 0 }; bd.size = size < 16 ? 16 : size; bd.usage = usage;
  WGPUBuffer b = wgpuDeviceCreateBuffer(device, &bd);
  if (ntemps < 256) temps[ntemps++] = b;
  return b;
}
static WGPUBuffer meta(uint32_t a, uint32_t b) {
  uint32_t v[4] = { a, b, 0, 0 };
  WGPUBuffer u = gpu_buffer(v, 16, WGPUBufferUsage_Uniform);
  if (ntemps < 256) temps[ntemps++] = u;
  return u;
}
static WGPUBindGroupEntry ent(uint32_t binding, WGPUBuffer b, uint64_t size) { WGPUBindGroupEntry e = { 0 }; e.binding = binding; e.buffer = b; e.size = size; return e; }
static const char *dispatch(WGPUCommandEncoder enc, WGPUComputePipeline pipe, WGPUBindGroupEntry *e, int ne, uint32_t groups) {
  static char msg[256];
  if (!pipe) return "scene.run: its kernel did not compile";
  uint32_t maxG = limits.maxComputeWorkgroupsPerDimension, gx = groups < maxG ? groups : maxG, gy = gx ? (groups + gx - 1) / gx : 0;
  if (gy > maxG) { snprintf(msg, sizeof msg, "scene.run: %u workgroups are more than a dispatch can have", groups); return msg; }
  WGPUBindGroupLayout bgl = wgpuComputePipelineGetBindGroupLayout(pipe, 0);
  WGPUBindGroupDescriptor bd = { 0 }; bd.layout = bgl; bd.entryCount = (size_t)ne; bd.entries = e;
  WGPUBindGroup bg = wgpuDeviceCreateBindGroup(device, &bd);
  WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
  wgpuComputePassEncoderSetPipeline(pass, pipe);
  wgpuComputePassEncoderSetBindGroup(pass, 0, bg, 0, NULL);
  if (groups) wgpuComputePassEncoderDispatchWorkgroups(pass, gx, gy, 1);
  wgpuComputePassEncoderEnd(pass); wgpuComputePassEncoderRelease(pass);
  wgpuBindGroupRelease(bg); wgpuBindGroupLayoutRelease(bgl);
  return NULL;
}
// (sums so far, in place, as scene3d-web's scanIn)
static char *scan_code(const char *t, int add) {
  SB b = { 0 };
  if (add) sb_addf(&b, "@group(0) @binding(0) var<storage, read_write> d: array<%s>;\n@group(0) @binding(1) var<storage, read> sums: array<%s>;\n"
    "@compute @workgroup_size(256) fn main(@builtin(workgroup_id) wg: vec3u, @builtin(local_invocation_index) l: u32, @builtin(num_workgroups) nw: vec3u) {\n"
    "  let b = wg.x + wg.y * nw.x;\n  let i = b * 256u + l;\n  if (i < arrayLength(&d)) { d[i] = d[i] + sums[b]; }\n}", t, t);
  else sb_addf(&b, "@group(0) @binding(0) var<storage, read_write> d: array<%s>;\n@group(0) @binding(1) var<storage, read_write> sums: array<%s>;\n"
    "var<workgroup> sh: array<%s, 512>;\n"
    "@compute @workgroup_size(256) fn main(@builtin(workgroup_id) wg: vec3u, @builtin(local_invocation_index) l: u32, @builtin(num_workgroups) nw: vec3u) {\n"
    "  let b = wg.x + wg.y * nw.x;\n  let i = b * 256u + l;\n  let n = arrayLength(&d);\n  var v: %s;\n  if (i < n) { v = d[i]; }\n  sh[l] = v;\n  workgroupBarrier();\n"
    "  var src = 0u;\n  for (var o = 1u; o < 256u; o = o * 2u) {\n    var s = sh[src + l];\n    if (l >= o) { s = s + sh[src + l - o]; }\n"
    "    sh[256u - src + l] = s;\n    workgroupBarrier();\n    src = 256u - src;\n  }\n"
    "  if (i < n) { if (l == 0u) { d[i] = %s(0); } else { d[i] = sh[src + l - 1u]; } }\n"
    "  if (l == 255u && b < arrayLength(&sums)) { sums[b] = sh[src + 255u]; }\n}", t, t, t, t, t);
  return sb_take(&b);
}
static const char *scan_in(Scene *s, WGPUCommandEncoder enc, WGPUBuffer buf, uint32_t count, const char *t) {
  uint32_t blocks = (count + 255) / 256;
  WGPUBuffer sums = temp_of((uint64_t)blocks * 4, STORE);
  WGPUBindGroupEntry e[2] = { ent(0, buf, (uint64_t)count * 4), ent(1, sums, (uint64_t)blocks * 4) };
  const char *err = dispatch(enc, pipe_of(s, scan_code(t, 0)), e, 2, blocks);
  if (err || blocks <= 1) return err;
  if ((err = scan_in(s, enc, sums, blocks, t))) return err;
  return dispatch(enc, pipe_of(s, scan_code(t, 1)), e, 2, blocks);
}
// (a bitonic sort of count pairs of u32s, as scene3d-web's bitonic)
#define MG_LESS "fn mg_less(a: vec2u, b: vec2u) -> bool { return a.x < b.x || (a.x == b.x && a.y < b.y); }\n"
static char *local_code(int full) {
  SB b = { 0 };
  sb_add(&b, MG_LESS "@group(0) @binding(0) var<storage, read_write> p: array<vec2u>;\n@group(0) @binding(1) var<uniform> kj: vec4u;\n"
    "var<workgroup> sh: array<vec2u, 256>;\n"
    "@compute @workgroup_size(256) fn main(@builtin(workgroup_id) wg: vec3u, @builtin(local_invocation_index) l: u32, @builtin(num_workgroups) nw: vec3u) {\n"
    "  let base = (wg.x + wg.y * nw.x) * 256u;\n  sh[l] = p[base + l];\n  _ = kj.x;\n  workgroupBarrier();\n");
  sb_addf(&b, "  for (var k = %s; k <= %s; k = k * 2u) {\n    for (var j = %s; j > 0u; j = j / 2u) {\n", full ? "2u" : "kj.x", full ? "256u" : "kj.x", full ? "k / 2u" : "128u");
  sb_add(&b, "      let o = l ^ j;\n      if (o > l) {\n        let a = sh[l];\n        let b = sh[o];\n        let up = ((base + l) & k) == 0u;\n"
    "        if (mg_less(b, a) == up) { sh[l] = b; sh[o] = a; }\n      }\n      workgroupBarrier();\n    }\n  }\n  p[base + l] = sh[l];\n}");
  return sb_take(&b);
}
static char *global_code(void) {
  return xstrdup(MG_LESS "@group(0) @binding(0) var<storage, read_write> p: array<vec2u>;\n@group(0) @binding(1) var<uniform> kj: vec4u;\n"
    "@compute @workgroup_size(256) fn main(@builtin(global_invocation_id) g: vec3u, @builtin(num_workgroups) nw: vec3u) {\n"
    "  let i = g.x + g.y * nw.x * 256u;\n  let o = i ^ kj.y;\n  if (o > i && o < arrayLength(&p)) {\n    let a = p[i];\n    let b = p[o];\n"
    "    let up = (i & kj.x) == 0u;\n    if (mg_less(b, a) == up) { p[i] = b; p[o] = a; }\n  }\n}");
}
static const char *bitonic(Scene *s, WGPUCommandEncoder enc, WGPUBuffer buf, uint32_t count) {
  uint32_t groups = count / 256; const char *err;
  WGPUBindGroupEntry e[2] = { ent(0, buf, (uint64_t)count * 8), ent(1, meta(0, 0), 16) };
  if ((err = dispatch(enc, pipe_of(s, local_code(1)), e, 2, groups))) return err;
  for (uint32_t k = 512; k <= count; k *= 2) {
    for (uint32_t j = k / 2; j >= 256; j /= 2) {
      e[1] = ent(1, meta(k, j), 16);
      if ((err = dispatch(enc, pipe_of(s, global_code()), e, 2, groups))) return err;
    }
    e[1] = ent(1, meta(k, 128), 16);
    if ((err = dispatch(enc, pipe_of(s, local_code(0)), e, 2, groups))) return err;
  }
  return NULL;
}
// (a kernel defined (scene.define): its message's arena kept with it; a
// name defined again, the new one)
static void define(Scene *s, J *d, Arena **arena) {
  const char *name = jstr(jget(d, "name"));
  for (int i = 0; i < s->ndefs; i++) if (!strcmp(s->defs[i].name, name)) {
    arena_free(s->defs[i].arena); s->defs[i].arena = *arena; *arena = NULL; s->defs[i].kernel = jget(d, "kernel"); return;
  }
  s->defs = realloc(s->defs, (s->ndefs + 1) * sizeof *s->defs);
  s->defs[s->ndefs++] = (struct Def){ xstrdup(name), *arena, jget(d, "kernel") }; *arena = NULL;
}
static WGPUBuffer meta4(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
  uint32_t v[4] = { a, b, c, d };
  WGPUBuffer u = gpu_buffer(v, 16, WGPUBufferUsage_Uniform);
  if (ntemps < 256) temps[ntemps++] = u;
  return u;
}
static const char *dispatch_ind(WGPUCommandEncoder enc, WGPUComputePipeline pipe, WGPUBindGroupEntry *e, int ne, WGPUBuffer args) {
  if (!pipe) return "scene.run: its kernel did not compile";
  WGPUBindGroupLayout bgl = wgpuComputePipelineGetBindGroupLayout(pipe, 0);
  WGPUBindGroupDescriptor bd = { 0 }; bd.layout = bgl; bd.entryCount = (size_t)ne; bd.entries = e;
  WGPUBindGroup bg = wgpuDeviceCreateBindGroup(device, &bd);
  WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, NULL);
  wgpuComputePassEncoderSetPipeline(pass, pipe);
  wgpuComputePassEncoderSetBindGroup(pass, 0, bg, 0, NULL);
  wgpuComputePassEncoderDispatchWorkgroupsIndirect(pass, args, 0);
  wgpuComputePassEncoderEnd(pass); wgpuComputePassEncoderRelease(pass);
  wgpuBindGroupRelease(bg); wgpuBindGroupLayoutRelease(bgl);
  return NULL;
}
static const char *run(Scene *s, J *d) {
  static char msg[512];
  J *k = jget(d, "kernel");
  if (k->k == J_STR) {
    J *found = NULL;
    for (int i = 0; i < s->ndefs; i++) if (!strcmp(s->defs[i].name, k->s)) found = s->defs[i].kernel;
    if (!found) { snprintf(msg, sizeof msg, "scene.run: no kernel %s defined (scene.define)", k->s); return msg; }
    k = found;
  }
  J *ins = jget(k, "ins"), *un = jget(k, "uniforms"), *from = jget(d, "from"), *outs = jget(k, "outs"), *outsTo = jget(d, "outs");
  const char *outName = jstr(jget(d, "out")), *countsName = jstr(jget(d, "counts")), *kind = jstr(jget(k, "kind"));
  int S = (int)jnum(jget(k, "size"), 64);
  WGPUBuffer inb[32]; uint64_t insz[32];
  if (ins->len > 28) return "scene.run: more than 28 buffers read";
  for (int j = 0; j < ins->len; j++) {
    const char *bn = jstr(jget(ins->items[j], "name")), *name = jstr(jget(from, bn));
    Buf *have = buf_find(s, name);
    if (!have) { snprintf(msg, sizeof msg, "no buffer %s (for %s)", name, bn); return msg; }
    Lay *want = lay_of(jget(ins->items[j], "layout")); SB sg = { 0 }; lay_sig(want, &sg); lay_free(want);
    if (strcmp(have->sig, sg.s)) { snprintf(msg, sizeof msg, "buffer %s holds %s, not the %s %s is", name, have->sig, sg.s, bn); free(sg.s); return msg; }
    free(sg.s);
    int both = !strcmp(name, outName) || !strcmp(name, countsName);
    for (int o = 0; o < outs->len; o++) if (!strcmp(name, jstr(jget(outsTo, jstr(jget(outs->items[o], "name")))))) both = 1;
    if (both) { snprintf(msg, sizeof msg, "buffer %s is read and written by one run: run two in turn (or update it)", name); return msg; }
    inb[j] = have->buf; insz[j] = have->size;
  }
  uint32_t n = (uint32_t)jnum(jget(d, "n"), 0), cells = (uint32_t)jnum(jget(d, "cells"), 0);
  int isScan = !strcmp(kind, "scan"), isOrder = !strcmp(kind, "order"), isBin = !strcmp(kind, "bin");
  int upd = !strcmp(kind, "update"), isApp = !strcmp(kind, "append");
  J *cnt = jget(d, "count"); const char *cntName = jstr(jget(cnt, "buffer"));
  Buf *cntBuf = NULL;
  if (cntName[0]) {
    if (isScan || isOrder || !strcmp(kind, "tiled")) { snprintf(msg, sizeof msg, "scene.run: a %s's count is known beforehand (n)", kind); return msg; }
    if (!(cntBuf = buf_find(s, cntName))) { snprintf(msg, sizeof msg, "scene.run: no buffer %s (its count)", cntName); return msg; }
    if (cntBuf->layout->k != 'i' && cntBuf->layout->k != 'u') { snprintf(msg, sizeof msg, "scene.run: buffer %s (its count) holds %s, not i32s or u32s", cntName, cntBuf->sig); return msg; }
  }
  int into = !strcmp(kind, "scatter") || !strcmp(kind, "accumulate") || (upd && !outs->len);
  // (a paint's texture, and the textures a kernel reads)
  Tex *pt = NULL; J *tx = jget(k, "textures");
  if (!strcmp(kind, "paint")) {
    if (cntName[0]) return "scene.run: a paint paints each of its texture's pixels (no count)";
    if (!(pt = tex_of(s, outName))) { snprintf(msg, sizeof msg, "scene.run: no texture %s (a paint paints a texture, made beforehand)", outName); return msg; }
    if (!store_fmt(pt->fmt)) { snprintf(msg, sizeof msg, "scene.run: texture %s is not of a format kernels paint (rgba8, rgba16f, rgba32f, r32f, rg32f)", outName); return msg; }
    n = (uint32_t)(pt->w * pt->h);
  }
  if (tx->len > 8) return "scene.run: more than 8 textures read";
  for (int j = 0; j < tx->len; j++) {
    const char *tn = jstr(jget(tx->items[j], "name")); Tex *x = tex_of(s, tn);
    if (!x) { snprintf(msg, sizeof msg, "scene.run: no texture %s", tn); return msg; }
    if (x == pt) { snprintf(msg, sizeof msg, "scene.run: texture %s is read and painted by one run: paint another", tn); return msg; }
    if (tex_kind(x) != 'f') { snprintf(msg, sizeof msg, "scene.run: kernels read textures of colours, filtered (%s is not)", tn); return msg; }
  }
  if (outs->len > 8) return "scene.run: more than 8 buffers written";
  uint32_t count = n;
  if (isScan) count = n + 1;
  if (isOrder) { count = 256; while (count < n) count *= 2; }
  // (a bin's cap: the run's, or its kernel's; in mg_n.y)
  uint32_t binCap = isBin ? (uint32_t)jnum(jget(d, "cap"), 0) : 0;
  if (isBin && !binCap) binCap = (uint32_t)jnum(jget(k, "cap"), 1);
  // (a bin packed: its bins one after another, from starts, n in all)
  const char *startsName = isBin ? jstr(jget(d, "starts")) : "";
  int packed = startsName[0] != 0;
  if (isBin) count = packed ? n : cells * binCap;
  // (an append's cap, 0 where none was given: n)
  if (isApp) { uint32_t cap = (uint32_t)jnum(jget(d, "cap"), 0); count = cap ? cap : n; }
  const char *err = NULL;
  WGPUBuffer outb; uint64_t outsz;
  WGPUBuffer outbs[8]; uint64_t outszs[8];
  Buf *res = NULL, *counts = NULL;
  if (pt) { outb = NULL; outsz = 0; }
  else if (into) {
    Buf *have = buf_find(s, outName);
    if (!have) { snprintf(msg, sizeof msg, "scene.run: buffer %s is made beforehand (a scatter, accumulate or update writes into it)", outName); return msg; }
    Lay *want = lay_of(jget(k, "out")); SB sg = { 0 }; lay_sig(want, &sg); lay_free(want);
    if (strcmp(have->sig, sg.s)) { snprintf(msg, sizeof msg, "buffer %s holds %s, not the %s the kernel writes", outName, have->sig, sg.s); free(sg.s); return msg; }
    free(sg.s);
    outb = have->buf; outsz = have->size;
  } else if (outs->len) {
    outb = NULL; outsz = 0;
    for (int o = 0; o < outs->len; o++) {
      const char *fn = jstr(jget(outs->items[o], "name")), *bn = jstr(jget(outsTo, fn));
      if (!bn[0]) { snprintf(msg, sizeof msg, "scene.run: no buffer for %s (outs = (%s = ..))", fn, fn); return msg; }
      Lay *want = lay_of(jget(outs->items[o], "layout"));
      Buf *ob = NULL;
      if (upd) {
        ob = buf_find(s, bn);
        if (!ob) { lay_free(want); snprintf(msg, sizeof msg, "scene.run: buffer %s is made beforehand (an update writes into it)", bn); return msg; }
        SB sg = { 0 }; lay_sig(want, &sg); lay_free(want);
        if (strcmp(ob->sig, sg.s)) { snprintf(msg, sizeof msg, "buffer %s holds %s, not the %s %s is", bn, ob->sig, sg.s, fn); free(sg.s); return msg; }
        free(sg.s);
      } else if (!(ob = keep(s, bn, want, n, NULL, &err))) return err;
      outbs[o] = ob->buf; outszs[o] = ob->size;
    }
  } else if (isOrder) {
    if (!(res = keep(s, outName, lay_of(jget(k, "out")), n, NULL, &err))) return err;
    outb = temp_of((uint64_t)count * 8, STORE); outsz = (uint64_t)count * 8;
  } else {
    Buf *out = keep(s, outName, lay_of(jget(k, "out")), count, NULL, &err);
    if (!out) return err;
    outb = out->buf; outsz = out->size;
  }
  if (isBin || isApp) {
    J *lj = NULL; Arena *ar = NULL; const char *perr;
    const char *ls = "{\"k\":\"i\",\"n\":1,\"fields\":[]}";
    lj = jparse(ls, strlen(ls), &ar, &perr);
    counts = keep(s, countsName, lay_of(lj), isApp ? 1 : cells, NULL, &err);
    arena_free(ar);
    if (!counts) return err;
  }
  char *code = with_subgroups(kernel_wgsl(k, pt ? store_fmt(pt->fmt) : "", "", packed), 1);
  int usesN = strstr(code, "var<uniform> mg_n") != NULL;
  WGPUComputePipeline pipe = pipe_of(s, code);
  WGPUBindGroupEntry e[48]; memset(e, 0, sizeof e);
  int ne = 0;
  for (int j = 0; j < ins->len; j++) e[ne++] = ent((uint32_t)j, inb[j], insz[j]);
  WGPUTextureView views[9]; int nviews = 0;
  if (pt) { e[ne].binding = (uint32_t)ins->len + 4; e[ne].textureView = views[nviews++] = view_level(pt->tex, 0); ne++; }
  else if (outs->len) for (int o = 0; o < outs->len; o++) e[ne++] = ent((uint32_t)(ins->len + 4 + o), outbs[o], outszs[o]);
  else e[ne++] = ent((uint32_t)ins->len, outb, outsz);
  for (int j = 0; j < tx->len; j++) {
    Tex *x = tex_of(s, jstr(jget(tx->items[j], "name")));
    e[ne].binding = (uint32_t)(64 + 2 * j); e[ne].textureView = views[nviews++] = view_of(x->tex); ne++;
    if (samples_tex(k, jstr(jget(tx->items[j], "id")))) { e[ne].binding = (uint32_t)(65 + 2 * j); e[ne].sampler = sampler_of(x); ne++; }
  }
  if (un->len) {
    J *own[64]; int no = un->len < 64 ? un->len : 64;
    for (int i = 0; i < no; i++) own[i] = un->items[i];
    const char *uerr; int size = own_layout(own, no, NULL, &uerr);
    if (size < 0) return uerr;
    uint8_t bytes[256] = { 0 }; own_pack(own, no, bytes);
    WGPUBuffer ub = gpu_buffer(bytes, size < 16 ? 16 : (size_t)size, WGPUBufferUsage_Uniform);
    if (ntemps < 256) temps[ntemps++] = ub;
    e[ne++] = ent((uint32_t)ins->len + 1, ub, (uint64_t)(size < 16 ? 16 : size));
  }
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device, NULL);
  uint32_t per = (uint32_t)jnum(jget(k, "per"), 0);
  WGPUBuffer args = NULL;
  if (cntBuf) {
    // (the count read on the GPU: the workgroups, and mg_n, from it; found
    // again, as making outputs may have moved the buffers)
    cntBuf = buf_find(s, cntName);
    args = temp_of(16, WGPUBufferUsage_Storage | WGPUBufferUsage_Indirect | WGPUBufferUsage_CopySrc);
    WGPUBuffer nb = meta(0, binCap);
    WGPUBindGroupEntry pe[3] = { ent(0, cntBuf->buf, cntBuf->size), ent(1, args, 16),
      ent(2, meta4((uint32_t)jnum(jget(cnt, "at"), 0), n, per ? per : (uint32_t)S, limits.maxComputeWorkgroupsPerDimension), 16) };
    err = dispatch(enc, pipe_of(s, xstrdup(PREP_RUN)), pe, 3, 1);
    wgpuCommandEncoderCopyBufferToBuffer(enc, args, 12, nb, 0, 4);
    if (usesN) e[ne++] = ent((uint32_t)ins->len + 2, nb, 16);
  } else if (usesN) e[ne++] = ent((uint32_t)ins->len + 2, meta(n, binCap), 16);
  if (isBin || isApp) { wgpuCommandEncoderClearBuffer(enc, counts->buf, 0, counts->size); e[ne++] = ent((uint32_t)ins->len + 3, counts->buf, counts->size); }
  if (packed) {
    Buf *sb = buf_find(s, startsName);
    if (!sb) err = "scene.run: no buffer for a bin's starts";
    else if (sb->layout->k != 'i') err = "scene.run: a bin's starts are i32s";
    else e[ne++] = ent((uint32_t)ins->len + 4, sb->buf, sb->size);
  }
  // (a reducing kernel's: an element a workgroup)
  uint32_t threads = (isScan || isOrder) ? count : n;
  if (!err) err = args ? dispatch_ind(enc, pipe, e, ne, args) : dispatch(enc, pipe, e, ne, per ? (n + per - 1) / per : (threads + (uint32_t)S - 1) / (uint32_t)S);
  if (!err && isScan) err = scan_in(s, enc, outb, count, jstr(jget(k, "key")));
  if (!err && isOrder) {
    err = bitonic(s, enc, outb, count);
    if (!err) {
      SB c = { 0 };
      sb_addf(&c, "struct MgOrdered { mkey: %s, mindex: i32, }\n@group(0) @binding(0) var<storage, read> p: array<vec2u>;\n"
        "@group(0) @binding(1) var<storage, read_write> o: array<MgOrdered>;\n"
        "@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) g: vec3u, @builtin(num_workgroups) nw: vec3u) {\n"
        "  let i = g.x + g.y * nw.x * 64u;\n  if (i >= arrayLength(&o)) { return; }\n  let x = p[i].x;\n  o[i] = MgOrdered(%s, i32(p[i].y));\n}",
        jstr(jget(k, "key")), keyFrom(jstr(jget(k, "key"))));
      WGPUBindGroupEntry f[2] = { ent(0, outb, (uint64_t)count * 8), ent(1, res->buf, res->size) };
      err = dispatch(enc, pipe_of(s, sb_take(&c)), f, 2, (n + 63) / 64);
    }
  }
  if (!err && pt) make_mips(enc, pt);
  submit(enc);
  for (int i = 0; i < nviews; i++) wgpuTextureViewRelease(views[i]);
  for (int i = 0; i < ntemps; i++) { wgpuBufferDestroy(temps[i]); wgpuBufferRelease(temps[i]); }
  ntemps = 0;
  return err;
}
// (buffer from's elements into buffer to, made as from is)
static void copy_buf(Scene *s, J *d) {
  const char *fn = jstr(jget(d, "from")), *tn = jstr(jget(d, "to")), *err = NULL;
  Buf *a = buf_find(s, fn);
  if (!a) { warn("scene.copy: no buffer %s", fn); return; }
  if (!strcmp(fn, tn)) return;
  WGPUBuffer src = a->buf; uint64_t size = a->size;
  Buf *b = keep(s, tn, lay_clone(a->layout), a->n, NULL, &err);
  if (!b) { warn("%s", err); return; }
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device, NULL);
  wgpuCommandEncoderCopyBufferToBuffer(enc, buf_find(s, fn)->buf, 0, b->buf, 0, size);
  submit(enc);
  (void)src;
}
static void clear_buf(Scene *s, J *d) {
  Buf *b = buf_find(s, jstr(jget(d, "name")));
  if (!b) { warn("scene.clear: no buffer %s", jstr(jget(d, "name"))); return; }
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device, NULL);
  wgpuCommandEncoderClearBuffer(enc, b->buf, 0, b->size);
  submit(enc);
}

// ── messages ────────────────────────────────────────────────────────
static void post_data(const char *id, const char *name, Buf *b, const char *err) {
  SB m = { 0 };
  sb_add(&m, "{\"kind\":\"scene.data\",\"data\":{\"id\":"); out_str(&m, id); sb_add(&m, ",\"name\":"); out_str(&m, name);
  sb_add(&m, ",\"error\":"); out_str(&m, err ? err : "");
  double *xs = NULL; size_t nb = 0;
  if (b && !err) {
    uint8_t *bytes = read_bytes(b->buf, 0, (uint64_t)b->n * (uint64_t)b->stride);
    int per = lay_count(b->layout);
    xs = xmalloc(sizeof(double) * (size_t)b->n * (size_t)per + 8);
    int k = 0;
    if (bytes) for (uint32_t i = 0; i < b->n; i++) lay_unpack(b->layout, bytes, (int)(i * (uint32_t)b->stride), xs, &k);
    free(bytes);
    nb = sizeof(double) * (size_t)k;
    sb_addf(&m, ",\"n\":%u,\"layout\":", bytes || !b->n ? b->n : 0); lay_json(b->layout, &m);
  } else sb_add(&m, ",\"n\":0,\"layout\":{\"k\":\"f\",\"n\":1,\"fields\":[]}");
  sb_addf(&m, ",\"bin\":%zu}}", nb);
  post_raw(&m, xs, nb);
  free(xs);
}
static void post_pixel(Scene *s, int x, int y) {
  char rgba[64] = "";
  if (device && s->last && x >= 0 && y >= 0 && x < s->w && y < s->h) {
    WGPUTexture t = texture(s->w, s->h, WGPUTextureFormat_RGBA8Unorm, 1, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc);
    WGPUTextureView v = view_of(t);
    Target scr = screen_of(s, v, WGPUTextureFormat_RGBA8Unorm, s->w, s->h);
    WGPUCommandEncoder enc = draw_all(s, s->last, &scr);
    WGPUBufferDescriptor bd = { 0 }; bd.size = 256; bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
    WGPUBuffer out = wgpuDeviceCreateBuffer(device, &bd);
    WGPUTexelCopyTextureInfo src = { 0 }; src.texture = t; src.origin = (WGPUOrigin3D){ (uint32_t)x, (uint32_t)y, 0 }; src.aspect = WGPUTextureAspect_All;
    WGPUTexelCopyBufferInfo dst = { 0 }; dst.buffer = out; dst.layout.bytesPerRow = 256; dst.layout.rowsPerImage = 1;
    WGPUExtent3D one = { 1, 1, 1 };
    wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &one);
    submit(enc);
    uint8_t *p = read_bytes(out, 0, 4);
    if (p) snprintf(rgba, sizeof rgba, "%d,%d,%d,%d", p[0], p[1], p[2], p[3]);
    free(p);
    wgpuBufferDestroy(out); wgpuBufferRelease(out); wgpuTextureViewRelease(v); wgpuTextureDestroy(t); wgpuTextureRelease(t);
  }
  SB m = { 0 };
  sb_add(&m, "{\"kind\":\"scene.pixel\",\"data\":{\"id\":"); out_str(&m, s->id);
  sb_addf(&m, ",\"x\":%d,\"y\":%d,\"rgba\":", x, y); out_str(&m, rgba); sb_add(&m, "}}");
  post_raw(&m, NULL, 0);
}
// (n numbers of type T from bin at *at)
static void *take(const uint8_t *bin, size_t nbin, size_t *at, size_t n, size_t width) {
  size_t bytes = n * width;
  if (*at + bytes > nbin) return NULL;
  void *p = (void *)(bin + *at); *at += bytes; return p;
}
static void mesh(Scene *s, J *d, const uint8_t *bin, size_t nbin) {
  if (!device) return;
  size_t np = (size_t)jnum(jget(d, "np"), 0), nn = (size_t)jnum(jget(d, "nn"), 0), nc = (size_t)jnum(jget(d, "nc"), 0), ni = (size_t)jnum(jget(d, "ni"), 0);
  size_t at = 0;
  float *pos = take(bin, nbin, &at, np, 4), *nor0 = take(bin, nbin, &at, nn, 4), *col0 = take(bin, nbin, &at, nc, 4);
  uint32_t *idx = take(bin, nbin, &at, ni, 4);
  const char *topo = jstr(jget(d, "topology"))[0] ? jstr(jget(d, "topology")) : "triangles";
  J *aj = jget(d, "attrs"); int na = aj->len;
  float **ad = xcalloc((size_t)(na ? na : 1), sizeof(float *));
  for (int a = 0; a < na; a++) if (!(ad[a] = take(bin, nbin, &at, (size_t)jnum(jget(aj->items[a], "n"), 0), 4)) && jnum(jget(aj->items[a], "n"), 0) > 0) { free(ad); warn("scene.mesh %s: fewer bytes than its attributes", jstr(jget(d, "name"))); return; }
  if ((np && !pos) || (nn && !nor0) || (nc && !col0) || (ni && !idx)) { warn("scene.mesh %s: fewer bytes than its numbers", jstr(jget(d, "name"))); return; }
  size_t nv = np / 3;
  // (no normals: each vertex's faces' normals; no colours: white)
  float *nor = xcalloc(np ? np : 1, sizeof(float)), *col = xmalloc(sizeof(float) * (np ? np : 1));
  if (nn == np && np) memcpy(nor, nor0, np * 4);
  else {
    for (size_t i = 0; i + 2 < ni && !strcmp(topo, "triangles"); i += 3) {
      uint32_t a = idx[i], b = idx[i + 1], c = idx[i + 2];
      if (a >= nv || b >= nv || c >= nv) continue;
      float e1[3] = { pos[b * 3] - pos[a * 3], pos[b * 3 + 1] - pos[a * 3 + 1], pos[b * 3 + 2] - pos[a * 3 + 2] };
      float e2[3] = { pos[c * 3] - pos[a * 3], pos[c * 3 + 1] - pos[a * 3 + 1], pos[c * 3 + 2] - pos[a * 3 + 2] }, fn[3];
      v3cross(e1, e2, fn);
      for (int k = 0; k < 3; k++) { nor[a * 3 + k] += fn[k]; nor[b * 3 + k] += fn[k]; nor[c * 3 + k] += fn[k]; }
    }
    for (size_t v = 0; v < nv; v++) { float *q = nor + v * 3; if (q[0] == 0 && q[1] == 0 && q[2] == 0) q[2] = 1; else v3norm(q); }
  }
  if (nc == np && np) memcpy(col, col0, np * 4);
  else for (size_t i = 0; i < np; i++) col[i] = 1;
  const char *name = jstr(jget(d, "name"));
  Mesh *m = mesh_find(s, name);
  if (m) {
    WGPUBuffer bs[4] = { m->pos, m->nor, m->col, m->idx }; for (int i = 0; i < 4; i++) { wgpuBufferDestroy(bs[i]); wgpuBufferRelease(bs[i]); }
    for (int a = 0; a < m->nattrs; a++) { wgpuBufferDestroy(m->attrs[a].buf); wgpuBufferRelease(m->attrs[a].buf); free(m->attrs[a].name); }
    free(m->attrs); free(m->topology);
  }
  else { s->meshes = xrealloc(s->meshes, sizeof(Mesh) * (size_t)(s->nmeshes + 1)); m = &s->meshes[s->nmeshes++]; m->name = xstrdup(name); }
  m->topology = xstrdup(topo); m->nattrs = na; m->attrs = xcalloc((size_t)(na ? na : 1), sizeof(Attr));
  for (int a = 0; a < na; a++) {
    size_t an = (size_t)jnum(jget(aj->items[a], "n"), 0);
    m->attrs[a].name = xstrdup(jstr(jget(aj->items[a], "name"))); m->attrs[a].k = nv ? (int)(an / nv) : 1;
    m->attrs[a].buf = gpu_buffer(ad[a], an * 4, WGPUBufferUsage_Vertex);
  }
  free(ad);
  m->pos = gpu_buffer(pos, np * 4, WGPUBufferUsage_Vertex); m->nor = gpu_buffer(nor, np * 4, WGPUBufferUsage_Vertex);
  m->col = gpu_buffer(col, np * 4, WGPUBufferUsage_Vertex); m->idx = gpu_buffer(idx, ni * 4, WGPUBufferUsage_Index);
  m->count = (uint32_t)ni;
  free(nor); free(col);
}
static void buffer(Scene *s, J *d, const uint8_t *bin, size_t nbin) {
  if (!device) return;
  Lay *L = lay_of(jget(d, "layout"));
  uint32_t n = (uint32_t)jnum(jget(d, "n"), 0);
  int per = lay_count(L), stride = lay_stride(L);
  if ((size_t)n * (size_t)per * 8 > nbin) { warn("scene.buffer %s: fewer bytes than its elements", jstr(jget(d, "name"))); lay_free(L); return; }
  uint8_t *bytes = xcalloc((size_t)n * (size_t)stride + 16, 1);
  const double *xs = (const double *)bin; int k = 0;
  for (uint32_t i = 0; i < n; i++) lay_pack(L, xs, &k, bytes, (int)(i * (uint32_t)stride));
  const char *err = NULL;
  if (!keep(s, jstr(jget(d, "name")), L, n, bytes, &err)) warn("%s", err);
  free(bytes);
}
static double now(void) { return glfwUp ? glfwGetTime() : 0; }
static double clock0;
static double secs(void) {
#if defined(_WIN32)
  LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart / (double)f.QuadPart - clock0;
#else
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9 - clock0;
#endif
}
// (the frame drawn last, if one waits: draws one after another are drawn
// once, the last of them, and before any other message for the scene)
static void flush(Scene *s) {
  if (!s->pending) return;
  arena_free(s->lastArena); s->lastArena = s->pendArena; s->last = s->pending;
  s->pendArena = NULL; s->pending = NULL;
  draw(s, s->last);
  s->waiting = 0;
}
static void handle(J *msg, Arena **arena, const uint8_t *bin, size_t nbin) {
  const char *kind = jstr(jget(msg, "kind"));
  J *d = jget(msg, "data");
  if (debug) fprintf(stderr, "milang-scene3d %.3f in: %s (%s)%s\n", secs(), kind, jstr(jget(d, "id")), nbin ? " + bytes" : "");
  if (!strcmp(kind, "keys.listen")) { free(keysName); keysName = xstrdup(jstr(jget(d, "name"))); return; }
  // (loom's: a message posted back, as the page does)
  if (!strcmp(kind, "loom.post")) {
    SB b = { 0 };
    sb_add(&b, "{\"kind\":"); jwrite(&b, jget(d, "kind")); sb_add(&b, ",\"data\":"); jwrite(&b, jget(d, "data")); sb_add(&b, "}");
    post_raw(&b, NULL, 0); return;
  }
  if (!strcmp(kind, "keys.stop")) { free(keysName); keysName = NULL; nheld = 0; return; }
  if (strncmp(kind, "scene.", 6)) return;  // (for a page: set, and others)
  const char *what = kind + 6;
  Scene *s = scene_open(d);
  if (!strcmp(what, "open")) return;
  if (strcmp(what, "draw")) flush(s);
  if (!strcmp(what, "mesh")) mesh(s, d, bin, nbin);
  else if (!strcmp(what, "draw")) {
    // (the frame kept: drawn once what came with it is handled)
    arena_free(s->pendArena); s->pendArena = *arena; *arena = NULL; s->pending = jget(d, "frame");
  }
  else if (!strcmp(what, "skip")) s->waiting = 0;
  else if (!strcmp(what, "buffer")) buffer(s, d, bin, nbin);
  else if (!strcmp(what, "define")) define(s, d, arena);
  else if (!strcmp(what, "run")) { if (device) { const char *e = run(s, d); if (e) warn("%s", e); } }
  else if (!strcmp(what, "clear")) { if (device) clear_buf(s, d); }
  else if (!strcmp(what, "copy")) { if (device) copy_buf(s, d); }
  else if (!strcmp(what, "texture")) { if (device) texture_msg(s, d); }
  else if (!strcmp(what, "read")) {
    const char *name = jstr(jget(d, "name"));
    Buf *b = device ? buf_find(s, name) : NULL;
    char e[256]; snprintf(e, sizeof e, device ? "no buffer %s" : "no backend", name);
    post_data(s->id, name, b, b ? NULL : e);
  }
  else if (!strcmp(what, "pixel")) post_pixel(s, (int)jnum(jget(d, "x"), 0), (int)jnum(jget(d, "y"), 0));
  else if (!strcmp(what, "frames")) {
    int on = jtrue(jget(d, "on")), was = s->frames != NULL;
    free(s->frames); s->frames = on ? xstrdup(jstr(jget(d, "name"))) : NULL;
    if (on && !was) { s->waiting = 0; s->lastT = 0; }
  }
  else if (!strcmp(what, "pointer")) { free(s->pointer); s->pointer = xstrdup(jstr(jget(d, "name"))); }
  else warn("a message it does not know: %s", kind);
}

// ── input: lines, and the bytes after them ──────────────────────────
static char *inbuf; static size_t inlen, incap; static int ineof;
static int readable(double timeout) {
#if defined(_WIN32)
  DWORD avail = 0; HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
  if (PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL)) { if (avail) return 1; if (timeout > 0) Sleep((DWORD)(timeout * 1000)); return 0; }
  return 1;  // (not a pipe: read blocks)
#else
  struct pollfd p = { 0, POLLIN, 0 };
  return poll(&p, 1, (int)(timeout * 1000)) > 0;
#endif
}
static void fill(void) {
  if (inlen + 65536 > incap) { incap = (inlen + 65536) * 2; inbuf = xrealloc(inbuf, incap); }
#if defined(_WIN32)
  int n = _read(0, inbuf + inlen, 65536);
#else
  ssize_t n = read(0, inbuf + inlen, 65536);
#endif
  if (n <= 0) ineof = 1; else inlen += (size_t)n;
}
// (handles each whole message in the input; 1 if there were any)
static int drain(void) {
  int any = 0; size_t at = 0;
  for (;;) {
    char *nl = memchr(inbuf + at, '\n', inlen - at);
    if (!nl) break;
    size_t llen = (size_t)(nl - (inbuf + at));
    Arena *arena = NULL; const char *err;
    J *msg = jparse(inbuf + at, llen, &arena, &err);
    size_t nbin = (size_t)jnum(jget(jget(msg, "data"), "bin"), 0);
    if (at + llen + 1 + nbin > inlen) {
      arena_free(arena);
      // (the bytes are still coming: read them)
      if (incap < at + llen + 1 + nbin) { incap = at + llen + 1 + nbin + 65536; inbuf = xrealloc(inbuf, incap); }
      break;
    }
    if (err) warn("a message that is not JSON (%s): %.*s", err, (int)(llen > 200 ? 200 : llen), inbuf + at);
    else handle(msg, &arena, (const uint8_t *)nl + 1, nbin);
    arena_free(arena);
    at += llen + 1 + nbin; any = 1;
  }
  memmove(inbuf, inbuf + at, inlen - at); inlen -= at;
  return any;
}

int main(int argc, char **argv) {
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--offscreen")) offscreen = 1;
    else if (!strcmp(argv[i], "--version")) { printf("milang-scene3d 0.1 (wgpu-native %x)\n", wgpuGetVersion()); return 0; }
    else die("usage: milang-scene3d [--offscreen]");
  }
#if defined(_WIN32)
  _setmode(_fileno(stdout), 0x8000); _setmode(0, 0x8000);  // (binary)
#endif
  clock0 = secs();
  debug = getenv("MILANG_SCENE3D_DEBUG") != NULL;
  WGPUInstanceDescriptor id = { 0 };
  instance = wgpuCreateInstance(&id);
  if (!instance) die("no WebGPU instance");
  for (;;) {
    // (a frame message to each scene that has drawn the last, at most one
    // a display refresh; the draw itself waits for the display)
    double t = secs(), due = 1e9;
    for (int i = 0; i < nscenes; i++) {
      Scene *s = scenes[i];
      if (!s->frames || s->waiting || s->closed) continue;
      double at = s->sentAt + 1.0 / 120.0;
      if (t < at) { if (at < due) due = at; continue; }
      double dt = s->lastT ? t - s->lastT : 0;
      s->lastT = t; s->sentAt = t; s->waiting = 1;
      SB b = { 0 };
      sb_add(&b, "{\"kind\":\"frame\",\"data\":{\"name\":"); out_str(&b, s->frames);
      sb_addf(&b, ",\"t\":%.17g,\"dt\":%.17g}}", t, dt);
      post_raw(&b, NULL, 0);
    }
    double wait = glfwUp ? 0.004 : 0.05;
    if (due < 1e9 && due - t < wait) wait = due - t > 0 ? due - t : 0;
    if (!ineof && readable(wait)) fill();
    drain();
    while (!ineof && readable(0)) { fill(); drain(); }
    if (ineof && inlen == 0) break;
    if (ineof) { drain(); if (inlen) { warn("the input ended within a message"); break; } }
    if (glfwUp) glfwPollEvents();
    for (int i = 0; i < nscenes; i++) {
      Scene *s = scenes[i];
      if (s->win && !s->closed && glfwWindowShouldClose(s->win)) {
        s->closed = 1; glfwHideWindow(s->win);
        SB b = { 0 }; sb_add(&b, "{\"kind\":\"scene.closed\",\"data\":{\"id\":"); out_str(&b, s->id); sb_add(&b, "}}");
        post_raw(&b, NULL, 0);
      }
      if (s->moved && s->win) { post_pointer(s, "pointermove"); s->moved = 0; }
      flush(s);
    }
    if (device) wgpuDevicePoll(device, 0, NULL);
  }
  (void)now;
  if (glfwUp) glfwTerminate();
  return 0;
}
