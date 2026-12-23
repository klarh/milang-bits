/* N-dimensional arrays of doubles for milang (row-major, up to 8 axes).
 * Arrays are immutable from milang: every operation returns a new array
 * (NULL on a shape error, with the message in mnd_last_error). */
#ifndef MI_NDARRAY_FFI_H
#define MI_NDARRAY_FFI_H

/* shape as text: "2,3" (a scalar: "") */
void *mnd_new(const char *shape);
void mnd_free(void *a);
const char *mnd_last_error(void);
long mnd_ok(void *a);

long mnd_ndim(void *a);
long mnd_dim(void *a, long axis);
long mnd_size(void *a);
double mnd_get(void *a, long flat);
/* only on an array being built (fresh from mnd_new / mnd_copy) */
long mnd_set(void *a, long flat, double v);
void *mnd_copy(void *a);
void *mnd_reshape(void *a, const char *shape);
void *mnd_transpose(void *a);
/* along axis: [start, end) with step */
void *mnd_slice(void *a, long axis, long start, long end, long step);
/* drop axis 0 by taking index i */
void *mnd_index(void *a, long i);
void *mnd_concat(void *a, void *b, long axis);

/* elementwise with broadcasting; op: 0 + 1 - 2 * 3 / 4 pow 5 min 6 max
 * 7 == 8 < 9 <= 10 > 11 >= 12 != 13 mod */
void *mnd_binary(void *a, void *b, long op);
void *mnd_scalar(void *a, double x, long op, long scalarFirst);
/* op: 0 neg 1 abs 2 sqrt 3 exp 4 log 5 sin 6 cos 7 tan 8 floor 9 ceil
 * 10 round 11 tanh 12 sign */
void *mnd_unary(void *a, long op);
/* op: 0 sum 1 prod 2 min 3 max 4 mean 5 argmin 6 argmax 7 var;
 * axis -1: the whole array (a scalar array) */
void *mnd_reduce(void *a, long op, long axis);
void *mnd_cumsum(void *a, long axis);

void *mnd_matmul(void *a, void *b);
double mnd_det(void *a);
void *mnd_inv(void *a);
void *mnd_solve(void *a, void *b);

void *mnd_arange(double start, double stop, double step);
void *mnd_linspace(double a, double b, long n);
void *mnd_eye(long n);

#endif
