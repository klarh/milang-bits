/* N-dimensional arrays of doubles for milang (row-major, up to 8 axes).
 * Arrays are immutable from milang: every operation returns a new array
 * (NULL on a shape error, with the message in mnd_last_error). */
#ifndef MI_NDARRAY_FFI_H
#define MI_NDARRAY_FFI_H

/* shape as text: "2,3" (a scalar: "") */
typedef struct Nd Nd;

Nd *mnd_new(const char *shape);
void mnd_free(Nd *a);
const char *mnd_last_error(void);
long mnd_ok(Nd *a);

long mnd_ndim(Nd *a);
long mnd_dim(Nd *a, long axis);
long mnd_size(Nd *a);
double mnd_get(Nd *a, long flat);
/* only on an array being built (fresh from mnd_new / mnd_copy) */
long mnd_set(Nd *a, long flat, double v);
Nd *mnd_copy(Nd *a);
Nd *mnd_reshape(Nd *a, const char *shape);
Nd *mnd_transpose(Nd *a);
/* along axis: [start, end) with step */
Nd *mnd_slice(Nd *a, long axis, long start, long end, long step);
/* drop axis 0 by taking index i */
Nd *mnd_index(Nd *a, long i);
Nd *mnd_concat(Nd *a, Nd *b, long axis);

/* elementwise with broadcasting; op: 0 + 1 - 2 * 3 / 4 pow 5 min 6 max
 * 7 == 8 < 9 <= 10 > 11 >= 12 != 13 mod */
Nd *mnd_binary(Nd *a, Nd *b, long op);
Nd *mnd_scalar(Nd *a, double x, long op, long scalarFirst);
/* op: 0 neg 1 abs 2 sqrt 3 exp 4 log 5 sin 6 cos 7 tan 8 floor 9 ceil
 * 10 round 11 tanh 12 sign */
Nd *mnd_unary(Nd *a, long op);
/* op: 0 sum 1 prod 2 min 3 max 4 mean 5 argmin 6 argmax 7 var;
 * axis -1: the whole array (a scalar array) */
Nd *mnd_reduce(Nd *a, long op, long axis);
Nd *mnd_cumsum(Nd *a, long axis);

Nd *mnd_matmul(Nd *a, Nd *b);
double mnd_det(Nd *a);
Nd *mnd_inv(Nd *a);
Nd *mnd_solve(Nd *a, Nd *b);

Nd *mnd_arange(double start, double stop, double step);
Nd *mnd_linspace(double a, double b, long n);
Nd *mnd_eye(long n);

#endif
