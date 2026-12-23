#include "ndarray_ffi.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXD 8
typedef struct { int nd; long shape[MAXD]; long size; double *d; } Nd;

static char err[256];

static Nd *alloc_shape(int nd, const long *shape) {
    if (nd > MAXD) { snprintf(err, sizeof err, "ndarray: at most %d axes", MAXD); return NULL; }
    long size = 1;
    for (int i = 0; i < nd; i++) {
        if (shape[i] < 0) { snprintf(err, sizeof err, "ndarray: negative dimension"); return NULL; }
        size *= shape[i];
    }
    Nd *a = calloc(1, sizeof *a);
    if (!a) { snprintf(err, sizeof err, "ndarray: out of memory"); return NULL; }
    a->d = calloc(size ? (size_t)size : 1, sizeof(double));
    if (!a->d) { free(a); snprintf(err, sizeof err, "ndarray: out of memory"); return NULL; }
    a->nd = nd; a->size = size;
    memcpy(a->shape, shape, nd * sizeof(long));
    return a;
}

static int parse_shape(const char *s, long *shape) {
    int nd = 0;
    while (*s) {
        if (nd >= MAXD) return -1;
        char *end;
        long v = strtol(s, &end, 10);
        if (end == s) return -1;
        shape[nd++] = v;
        s = end;
        if (*s == ',') s++;
        else if (*s) return -1;
    }
    return nd;
}

void *mnd_new(const char *shape) {
    long sh[MAXD];
    int nd = parse_shape(shape, sh);
    if (nd < 0) { snprintf(err, sizeof err, "ndarray: bad shape \"%s\"", shape); return NULL; }
    return alloc_shape(nd, sh);
}

void mnd_free(void *p) { Nd *a = p; if (a) { free(a->d); free(a); } }
const char *mnd_last_error(void) { return err; }
long mnd_ok(void *a) { return a != NULL; }
long mnd_ndim(void *p) { Nd *a = p; return a ? a->nd : 0; }
long mnd_dim(void *p, long ax) { Nd *a = p; return a && ax >= 0 && ax < a->nd ? a->shape[ax] : 0; }
long mnd_size(void *p) { Nd *a = p; return a ? a->size : 0; }
double mnd_get(void *p, long i) { Nd *a = p; return a && i >= 0 && i < a->size ? a->d[i] : NAN; }
long mnd_set(void *p, long i, double v) { Nd *a = p; if (!a || i < 0 || i >= a->size) return -1; a->d[i] = v; return 0; }

void *mnd_copy(void *p) {
    Nd *a = p; if (!a) return NULL;
    Nd *r = alloc_shape(a->nd, a->shape);
    if (r) memcpy(r->d, a->d, a->size * sizeof(double));
    return r;
}

void *mnd_reshape(void *p, const char *shape) {
    Nd *a = p; if (!a) return NULL;
    long sh[MAXD];
    int nd = parse_shape(shape, sh);
    if (nd < 0) { snprintf(err, sizeof err, "ndarray: bad shape \"%s\"", shape); return NULL; }
    long size = 1, unknown = -1;
    for (int i = 0; i < nd; i++) {
        if (sh[i] == -1) { if (unknown >= 0) { snprintf(err, sizeof err, "reshape: more than one -1"); return NULL; } unknown = i; }
        else size *= sh[i];
    }
    if (unknown >= 0) { if (size == 0 || a->size % size) { snprintf(err, sizeof err, "reshape: cannot infer -1"); return NULL; } sh[unknown] = a->size / size; size = a->size; }
    if (size != a->size) { snprintf(err, sizeof err, "reshape: %ld elements do not fit shape \"%s\"", a->size, shape); return NULL; }
    Nd *r = alloc_shape(nd, sh);
    if (r) memcpy(r->d, a->d, a->size * sizeof(double));
    return r;
}

static void strides(const Nd *a, long *st) {
    long s = 1;
    for (int i = a->nd - 1; i >= 0; i--) { st[i] = s; s *= a->shape[i]; }
}

/* reverses the axes */
void *mnd_transpose(void *p) {
    Nd *a = p; if (!a) return NULL;
    long sh[MAXD], st[MAXD], idx[MAXD] = {0};
    for (int i = 0; i < a->nd; i++) sh[i] = a->shape[a->nd - 1 - i];
    Nd *r = alloc_shape(a->nd, sh); if (!r) return NULL;
    strides(a, st);
    for (long k = 0; k < r->size; k++) {
        long off = 0;
        for (int i = 0; i < r->nd; i++) off += idx[i] * st[a->nd - 1 - i];
        r->d[k] = a->d[off];
        for (int i = r->nd - 1; i >= 0; i--) { if (++idx[i] < r->shape[i]) break; idx[i] = 0; }
    }
    return r;
}

static long norm_index(long i, long n) { return i < 0 ? i + n : i; }

void *mnd_slice(void *p, long axis, long start, long end, long step) {
    Nd *a = p; if (!a) return NULL;
    if (axis < 0 || axis >= a->nd) { snprintf(err, sizeof err, "slice: no axis %ld", axis); return NULL; }
    if (step <= 0) { snprintf(err, sizeof err, "slice: step must be positive"); return NULL; }
    long n = a->shape[axis];
    start = norm_index(start, n); end = norm_index(end, n);
    if (start < 0) start = 0;
    if (end > n) end = n;
    if (start > end) start = end;
    long cnt = (end - start + step - 1) / step;
    long sh[MAXD]; memcpy(sh, a->shape, sizeof sh); sh[axis] = cnt;
    Nd *r = alloc_shape(a->nd, sh); if (!r) return NULL;
    long st[MAXD], idx[MAXD] = {0}; strides(a, st);
    for (long k = 0; k < r->size; k++) {
        long off = 0;
        for (int i = 0; i < r->nd; i++) off += (i == axis ? start + idx[i] * step : idx[i]) * st[i];
        r->d[k] = a->d[off];
        for (int i = r->nd - 1; i >= 0; i--) { if (++idx[i] < r->shape[i]) break; idx[i] = 0; }
    }
    return r;
}

void *mnd_index(void *p, long i) {
    Nd *a = p; if (!a) return NULL;
    if (a->nd == 0) { snprintf(err, sizeof err, "index: a scalar has no axes"); return NULL; }
    i = norm_index(i, a->shape[0]);
    if (i < 0 || i >= a->shape[0]) { snprintf(err, sizeof err, "index %ld out of range for axis of %ld", i, a->shape[0]); return NULL; }
    Nd *r = alloc_shape(a->nd - 1, a->shape + 1); if (!r) return NULL;
    memcpy(r->d, a->d + i * r->size, r->size * sizeof(double));
    return r;
}

void *mnd_concat(void *pa, void *pb, long axis) {
    Nd *a = pa, *b = pb; if (!a || !b) return NULL;
    if (a->nd != b->nd || axis < 0 || axis >= a->nd) { snprintf(err, sizeof err, "concat: shapes do not match"); return NULL; }
    for (int i = 0; i < a->nd; i++) if (i != axis && a->shape[i] != b->shape[i]) { snprintf(err, sizeof err, "concat: shapes do not match"); return NULL; }
    long sh[MAXD]; memcpy(sh, a->shape, sizeof sh); sh[axis] += b->shape[axis];
    Nd *r = alloc_shape(a->nd, sh); if (!r) return NULL;
    long outer = 1, ia = 1, ib = 1;
    for (int i = 0; i < axis; i++) outer *= a->shape[i];
    for (int i = axis; i < a->nd; i++) { ia *= a->shape[i]; ib *= b->shape[i]; }
    double *o = r->d;
    for (long k = 0; k < outer; k++) {
        memcpy(o, a->d + k * ia, ia * sizeof(double)); o += ia;
        memcpy(o, b->d + k * ib, ib * sizeof(double)); o += ib;
    }
    return r;
}

static double apply2(double x, double y, long op) {
    switch (op) {
    case 0: return x + y; case 1: return x - y; case 2: return x * y; case 3: return x / y;
    case 4: return pow(x, y); case 5: return x < y ? x : y; case 6: return x > y ? x : y;
    case 7: return x == y; case 8: return x < y; case 9: return x <= y; case 10: return x > y;
    case 11: return x >= y; case 12: return x != y;
    case 13: { double m = fmod(x, y); return (m != 0 && ((m < 0) != (y < 0))) ? m + y : m; }
    }
    return NAN;
}

void *mnd_binary(void *pa, void *pb, long op) {
    Nd *a = pa, *b = pb; if (!a || !b) return NULL;
    int nd = a->nd > b->nd ? a->nd : b->nd;
    long sh[MAXD], sa[MAXD], sb[MAXD], st[MAXD];
    strides(a, st);
    for (int i = 0; i < nd; i++) {
        int ia = i - (nd - a->nd), ib = i - (nd - b->nd);
        long da = ia >= 0 ? a->shape[ia] : 1, db = ib >= 0 ? b->shape[ib] : 1;
        if (da != db && da != 1 && db != 1) {
            snprintf(err, sizeof err, "broadcast: shapes do not match (axis %d: %ld vs %ld)", i, da, db);
            return NULL;
        }
        sh[i] = da == 1 ? db : da;
    }
    /* strides with 0 on broadcast axes */
    { long s = 1; for (int i = nd - 1; i >= 0; i--) { int ia = i - (nd - a->nd); long da = ia >= 0 ? a->shape[ia] : 1; sa[i] = da == 1 ? 0 : s; s *= da; } }
    { long s = 1; for (int i = nd - 1; i >= 0; i--) { int ib = i - (nd - b->nd); long db = ib >= 0 ? b->shape[ib] : 1; sb[i] = db == 1 ? 0 : s; s *= db; } }
    Nd *r = alloc_shape(nd, sh); if (!r) return NULL;
    long idx[MAXD] = {0};
    for (long k = 0; k < r->size; k++) {
        long oa = 0, ob = 0;
        for (int i = 0; i < nd; i++) { oa += idx[i] * sa[i]; ob += idx[i] * sb[i]; }
        r->d[k] = apply2(a->d[oa], b->d[ob], op);
        for (int i = nd - 1; i >= 0; i--) { if (++idx[i] < sh[i]) break; idx[i] = 0; }
    }
    return r;
}

void *mnd_scalar(void *pa, double x, long op, long first) {
    Nd *a = pa; if (!a) return NULL;
    Nd *r = alloc_shape(a->nd, a->shape); if (!r) return NULL;
    for (long k = 0; k < a->size; k++) r->d[k] = first ? apply2(x, a->d[k], op) : apply2(a->d[k], x, op);
    return r;
}

void *mnd_unary(void *pa, long op) {
    Nd *a = pa; if (!a) return NULL;
    Nd *r = alloc_shape(a->nd, a->shape); if (!r) return NULL;
    for (long k = 0; k < a->size; k++) {
        double x = a->d[k], y;
        switch (op) {
        case 0: y = -x; break; case 1: y = fabs(x); break; case 2: y = sqrt(x); break;
        case 3: y = exp(x); break; case 4: y = log(x); break; case 5: y = sin(x); break;
        case 6: y = cos(x); break; case 7: y = tan(x); break; case 8: y = floor(x); break;
        case 9: y = ceil(x); break; case 10: y = round(x); break; case 11: y = tanh(x); break;
        case 12: y = (x > 0) - (x < 0); break; default: y = NAN;
        }
        r->d[k] = y;
    }
    return r;
}

/* reduce n values at stride st starting at base */
static double reduce_run(const double *d, long base, long n, long st, long op) {
    if (n == 0) return op == 0 ? 0 : op == 1 ? 1 : NAN;
    double acc = d[base], m = 0, s = 0; long at = 0;
    switch (op) {
    case 0: case 4: case 7: acc = 0; for (long i = 0; i < n; i++) acc += d[base + i * st];
        if (op == 0) return acc;
        m = acc / n; if (op == 4) return m;
        for (long i = 0; i < n; i++) { double e = d[base + i * st] - m; s += e * e; }
        return s / n;
    case 1: acc = 1; for (long i = 0; i < n; i++) acc *= d[base + i * st]; return acc;
    case 2: case 5: for (long i = 1; i < n; i++) if (d[base + i * st] < acc) { acc = d[base + i * st]; at = i; } return op == 2 ? acc : (double)at;
    case 3: case 6: for (long i = 1; i < n; i++) if (d[base + i * st] > acc) { acc = d[base + i * st]; at = i; } return op == 3 ? acc : (double)at;
    }
    return NAN;
}

void *mnd_reduce(void *pa, long op, long axis) {
    Nd *a = pa; if (!a) return NULL;
    if (axis < 0) {
        Nd *r = alloc_shape(0, NULL); if (!r) return NULL;
        r->d[0] = reduce_run(a->d, 0, a->size, 1, op);
        return r;
    }
    if (axis >= a->nd) { snprintf(err, sizeof err, "reduce: no axis %ld", axis); return NULL; }
    long sh[MAXD]; int nd = 0;
    for (int i = 0; i < a->nd; i++) if (i != axis) sh[nd++] = a->shape[i];
    Nd *r = alloc_shape(nd, sh); if (!r) return NULL;
    long inner = 1, outer = 1, n = a->shape[axis];
    for (int i = axis + 1; i < a->nd; i++) inner *= a->shape[i];
    for (int i = 0; i < axis; i++) outer *= a->shape[i];
    for (long o = 0; o < outer; o++)
        for (long in = 0; in < inner; in++)
            r->d[o * inner + in] = reduce_run(a->d, o * n * inner + in, n, inner, op);
    return r;
}

void *mnd_cumsum(void *pa, long axis) {
    Nd *a = pa; if (!a) return NULL;
    if (axis < 0) {
        Nd *r = alloc_shape(1, &a->size); if (!r) return NULL;
        double s = 0; for (long k = 0; k < a->size; k++) { s += a->d[k]; r->d[k] = s; }
        return r;
    }
    if (axis >= a->nd) { snprintf(err, sizeof err, "cumsum: no axis %ld", axis); return NULL; }
    Nd *r = mnd_copy(a); if (!r) return NULL;
    long inner = 1, outer = 1, n = a->shape[axis];
    for (int i = axis + 1; i < a->nd; i++) inner *= a->shape[i];
    for (int i = 0; i < axis; i++) outer *= a->shape[i];
    for (long o = 0; o < outer; o++)
        for (long in = 0; in < inner; in++)
            for (long i = 1; i < n; i++) r->d[(o * n + i) * inner + in] += r->d[(o * n + i - 1) * inner + in];
    return r;
}

void *mnd_matmul(void *pa, void *pb) {
    Nd *a = pa, *b = pb; if (!a || !b) return NULL;
    if (a->nd == 1 && b->nd == 1) {
        if (a->size != b->size) { snprintf(err, sizeof err, "dot: lengths %ld and %ld differ", a->size, b->size); return NULL; }
        Nd *r = alloc_shape(0, NULL); if (!r) return NULL;
        double s = 0; for (long i = 0; i < a->size; i++) s += a->d[i] * b->d[i];
        r->d[0] = s; return r;
    }
    long m = a->nd == 1 ? 1 : a->shape[0], k = a->nd == 1 ? a->shape[0] : a->shape[1];
    long k2 = b->shape[0], n = b->nd == 1 ? 1 : b->shape[1];
    if (a->nd > 2 || b->nd > 2 || a->nd == 0 || b->nd == 0 || k != k2) {
        snprintf(err, sizeof err, "matmul: shapes do not match (inner %ld vs %ld)", k, k2);
        return NULL;
    }
    long sh[2]; int nd = 0;
    if (a->nd == 2) sh[nd++] = m;
    if (b->nd == 2) sh[nd++] = n;
    Nd *r = alloc_shape(nd, sh); if (!r) return NULL;
    for (long i = 0; i < m; i++)
        for (long p = 0; p < k; p++) {
            double x = a->d[i * k + p];
            for (long j = 0; j < n; j++) r->d[i * n + j] += x * b->d[p * n + j];
        }
    return r;
}

static int square(Nd *a, const char *what) {
    if (!a || a->nd != 2 || a->shape[0] != a->shape[1]) { snprintf(err, sizeof err, "%s: needs a square matrix", what); return 0; }
    return 1;
}

/* Gaussian elimination with partial pivoting on an n x n matrix m (in
 * place) and n x c right-hand side x: returns the determinant */
static double eliminate(double *m, long n, double *x, long c) {
    double det = 1;
    for (long col = 0; col < n; col++) {
        long piv = col;
        for (long r = col + 1; r < n; r++) if (fabs(m[r * n + col]) > fabs(m[piv * n + col])) piv = r;
        if (m[piv * n + col] == 0) return 0;
        if (piv != col) {
            for (long j = 0; j < n; j++) { double t = m[col * n + j]; m[col * n + j] = m[piv * n + j]; m[piv * n + j] = t; }
            for (long j = 0; j < c; j++) { double t = x[col * c + j]; x[col * c + j] = x[piv * c + j]; x[piv * c + j] = t; }
            det = -det;
        }
        double p = m[col * n + col];
        det *= p;
        for (long r = 0; r < n; r++) {
            if (r == col) continue;
            double f = m[r * n + col] / p;
            if (f == 0) continue;
            for (long j = col; j < n; j++) m[r * n + j] -= f * m[col * n + j];
            for (long j = 0; j < c; j++) x[r * c + j] -= f * x[col * c + j];
        }
    }
    for (long r = 0; r < n; r++) for (long j = 0; j < c; j++) x[r * c + j] /= m[r * n + r];
    return det;
}

double mnd_det(void *pa) {
    Nd *a = pa; if (!square(a, "det")) return NAN;
    long n = a->shape[0];
    double *m = malloc((n * n + 1) * sizeof(double));
    if (!m) return NAN;
    memcpy(m, a->d, n * n * sizeof(double));
    double d = eliminate(m, n, NULL, 0);
    free(m);
    return d;
}

static void *solve_into(Nd *a, Nd *rhs, const char *what) {
    long n = a->shape[0];
    double *m = malloc((n * n + 1) * sizeof(double));
    if (!m) { mnd_free(rhs); return NULL; }
    memcpy(m, a->d, n * n * sizeof(double));
    long c = rhs->nd == 1 ? 1 : rhs->shape[1];
    double d = eliminate(m, n, rhs->d, c);
    free(m);
    if (d == 0) { snprintf(err, sizeof err, "%s: the matrix is singular", what); mnd_free(rhs); return NULL; }
    return rhs;
}

void *mnd_inv(void *pa) {
    Nd *a = pa; if (!square(a, "inv")) return NULL;
    Nd *id = mnd_eye(a->shape[0]); if (!id) return NULL;
    return solve_into(a, id, "inv");
}

void *mnd_solve(void *pa, void *pb) {
    Nd *a = pa, *b = pb; if (!square(a, "solve") || !b) return NULL;
    if (b->nd < 1 || b->nd > 2 || b->shape[0] != a->shape[0]) { snprintf(err, sizeof err, "solve: right-hand side has the wrong shape"); return NULL; }
    Nd *x = mnd_copy(b); if (!x) return NULL;
    return solve_into(a, x, "solve");
}

void *mnd_arange(double start, double stop, double step) {
    if (step == 0) { snprintf(err, sizeof err, "arange: step is 0"); return NULL; }
    long n = (long)ceil((stop - start) / step); if (n < 0) n = 0;
    Nd *r = alloc_shape(1, &n); if (!r) return NULL;
    for (long i = 0; i < n; i++) r->d[i] = start + i * step;
    return r;
}

void *mnd_linspace(double a, double b, long n) {
    if (n < 0) n = 0;
    Nd *r = alloc_shape(1, &n); if (!r) return NULL;
    for (long i = 0; i < n; i++) r->d[i] = n == 1 ? a : a + (b - a) * i / (n - 1);
    return r;
}

void *mnd_eye(long n) {
    long sh[2] = {n, n};
    Nd *r = alloc_shape(2, sh); if (!r) return NULL;
    for (long i = 0; i < n; i++) r->d[i * n + i] = 1;
    return r;
}
