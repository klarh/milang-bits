// cpu: GLSL's types and functions in C++, for the code the shader package
// writes as GLSL (compileFor "cpp"). Generated kernels live in namespace mg.
// (kernels/cpu/prelude.mi holds this file as a string: kernels/cpu/gen_prelude.sh)
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cstddef>
#include <type_traits>
#include <vector>
#if defined(_OPENMP)
#include <omp.h>
#endif

namespace mg {

typedef unsigned int uint;

template<class T, int N> struct V;
template<class T> struct V<T, 2> {
  T x, y;
  V() = default;
  constexpr V(T a, T b) : x(a), y(b) {}
  constexpr explicit V(T a) : x(a), y(a) {}
  template<class U> constexpr explicit V(const V<U, 2>& o) : x(T(o.x)), y(T(o.y)) {}
  T& operator[](int i) { return i == 0 ? x : y; }
  constexpr T operator[](int i) const { return i == 0 ? x : y; }
};
template<class T> struct V<T, 3> {
  T x, y, z;
  V() = default;
  constexpr V(T a, T b, T c) : x(a), y(b), z(c) {}
  constexpr explicit V(T a) : x(a), y(a), z(a) {}
  template<class U> constexpr explicit V(const V<U, 3>& o) : x(T(o.x)), y(T(o.y)), z(T(o.z)) {}
  T& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
  constexpr T operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
};
template<class T> struct V<T, 4> {
  T x, y, z, w;
  V() = default;
  constexpr V(T a, T b, T c, T d) : x(a), y(b), z(c), w(d) {}
  constexpr explicit V(T a) : x(a), y(a), z(a), w(a) {}
  template<class U> constexpr explicit V(const V<U, 4>& o) : x(T(o.x)), y(T(o.y)), z(T(o.z)), w(T(o.w)) {}
  T& operator[](int i) { return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w)); }
  constexpr T operator[](int i) const { return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w)); }
};
typedef V<float, 2> vec2; typedef V<float, 3> vec3; typedef V<float, 4> vec4;
typedef V<int, 2> ivec2; typedef V<int, 3> ivec3; typedef V<int, 4> ivec4;
typedef V<uint, 2> uvec2; typedef V<uint, 3> uvec3; typedef V<uint, 4> uvec4;
typedef V<bool, 2> bvec2; typedef V<bool, 3> bvec3; typedef V<bool, 4> bvec4;

// (f applied to each component)
template<class R, class T, int N, class F> inline V<R, N> each(const V<T, N>& a, F f) {
  V<R, N> r; for (int i = 0; i < N; i++) r[i] = f(a[i]); return r; }
template<class R, class T, int N, class F> inline V<R, N> each2(const V<T, N>& a, const V<T, N>& b, F f) {
  V<R, N> r; for (int i = 0; i < N; i++) r[i] = f(a[i], b[i]); return r; }
template<class S> using Num = typename std::enable_if<std::is_arithmetic<S>::value>::type;

#define MG_VOP(op) \
  template<class T, int N> inline V<T, N> operator op(const V<T, N>& a, const V<T, N>& b) { \
    return each2<T>(a, b, [](T p, T q) { return T(p op q); }); } \
  template<class T, int N, class S, class = Num<S>> inline V<T, N> operator op(const V<T, N>& a, S s) { \
    return each<T>(a, [s](T p) { return T(p op T(s)); }); } \
  template<class T, int N, class S, class = Num<S>> inline V<T, N> operator op(S s, const V<T, N>& b) { \
    return each<T>(b, [s](T q) { return T(T(s) op q); }); }
MG_VOP(+) MG_VOP(-) MG_VOP(*) MG_VOP(/) MG_VOP(%) MG_VOP(&) MG_VOP(|) MG_VOP(^) MG_VOP(<<) MG_VOP(>>)
#undef MG_VOP
template<class T, int N> inline V<T, N> operator-(const V<T, N>& a) { return each<T>(a, [](T p) { return T(-p); }); }
template<class T, int N> inline bool operator==(const V<T, N>& a, const V<T, N>& b) {
  for (int i = 0; i < N; i++) if (!(a[i] == b[i])) return false; return true; }
template<class T, int N> inline bool operator!=(const V<T, N>& a, const V<T, N>& b) { return !(a == b); }
template<class T, int N> inline V<bool, N> lessThan(const V<T, N>& a, const V<T, N>& b) {
  return each2<bool>(a, b, [](T p, T q) { return p < q; }); }
template<class T, int N> inline V<bool, N> equal(const V<T, N>& a, const V<T, N>& b) {
  return each2<bool>(a, b, [](T p, T q) { return p == q; }); }

// ── Scalar functions (of floats: single precision) ──────────────────
#define MG_F1(name, expr) \
  inline float name(float x) { return expr; } \
  template<int N> inline V<float, N> name(const V<float, N>& v) { return each<float>(v, [](float x) { return name(x); }); }
MG_F1(sin, std::sin(x)) MG_F1(cos, std::cos(x)) MG_F1(tan, std::tan(x))
MG_F1(asin, std::asin(x)) MG_F1(acos, std::acos(x))
MG_F1(sinh, std::sinh(x)) MG_F1(cosh, std::cosh(x)) MG_F1(tanh, std::tanh(x))
MG_F1(asinh, std::asinh(x)) MG_F1(acosh, std::acosh(x)) MG_F1(atanh, std::atanh(x))
MG_F1(exp, std::exp(x)) MG_F1(log, std::log(x)) MG_F1(exp2, std::exp2(x)) MG_F1(log2, std::log2(x))
MG_F1(sqrt, std::sqrt(x)) MG_F1(inversesqrt, 1.0f / std::sqrt(x))
MG_F1(floor, std::floor(x)) MG_F1(ceil, std::ceil(x)) MG_F1(round, std::round(x)) MG_F1(trunc, std::trunc(x))
MG_F1(fract, x - std::floor(x))
MG_F1(log10, std::log10(x)) MG_F1(cbrt, std::cbrt(x)) MG_F1(expm1, std::expm1(x)) MG_F1(log1p, std::log1p(x))
#undef MG_F1
inline float atan(float x) { return std::atan(x); }
inline float atan(float y, float x) { return std::atan2(y, x); }
template<int N> inline V<float, N> atan(const V<float, N>& v) { return each<float>(v, [](float x) { return std::atan(x); }); }
template<int N> inline V<float, N> atan(const V<float, N>& a, const V<float, N>& b) {
  return each2<float>(a, b, [](float y, float x) { return std::atan2(y, x); }); }
inline float pow(float x, float y) { return std::pow(x, y); }
template<int N> inline V<float, N> pow(const V<float, N>& a, const V<float, N>& b) {
  return each2<float>(a, b, [](float x, float y) { return std::pow(x, y); }); }

inline float abs(float x) { return std::fabs(x); }
inline int abs(int x) { return x < 0 ? -x : x; }
inline uint abs(uint x) { return x; }
template<class T, int N> inline V<T, N> abs(const V<T, N>& v) { return each<T>(v, [](T x) { return abs(x); }); }
inline float sign(float x) { return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f); }
inline int sign(int x) { return x > 0 ? 1 : (x < 0 ? -1 : 0); }
template<class T, int N> inline V<T, N> sign(const V<T, N>& v) { return each<T>(v, [](T x) { return sign(x); }); }

template<class T> inline T min(T a, T b) { return b < a ? b : a; }
template<class T> inline T max(T a, T b) { return a < b ? b : a; }
inline float min(float a, double b) { return min(a, float(b)); }
inline float min(double a, float b) { return min(float(a), b); }
inline float max(float a, double b) { return max(a, float(b)); }
inline float max(double a, float b) { return max(float(a), b); }
template<class T, int N> inline V<T, N> min(const V<T, N>& a, const V<T, N>& b) { return each2<T>(a, b, [](T p, T q) { return min(p, q); }); }
template<class T, int N> inline V<T, N> max(const V<T, N>& a, const V<T, N>& b) { return each2<T>(a, b, [](T p, T q) { return max(p, q); }); }
template<class T, int N, class S, class = Num<S>> inline V<T, N> min(const V<T, N>& a, S b) { return min(a, V<T, N>(T(b))); }
template<class T, int N, class S, class = Num<S>> inline V<T, N> max(const V<T, N>& a, S b) { return max(a, V<T, N>(T(b))); }
template<class T, class L, class H> inline T clamp(T x, L lo, H hi) { return min(max(x, T(lo)), T(hi)); }
template<class T, int N, class L, class H> inline V<T, N> clamp(const V<T, N>& x, L lo, H hi) {
  V<T, N> r; for (int i = 0; i < N; i++) r[i] = clamp(x[i], lo, hi); return r; }
template<class T, int N> inline V<T, N> clamp(const V<T, N>& x, const V<T, N>& lo, const V<T, N>& hi) {
  V<T, N> r; for (int i = 0; i < N; i++) r[i] = clamp(x[i], lo[i], hi[i]); return r; }

inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline float mix(float a, float b, bool c) { return c ? b : a; }
template<int N> inline V<float, N> mix(const V<float, N>& a, const V<float, N>& b, float t) { return a + (b - a) * t; }
template<int N> inline V<float, N> mix(const V<float, N>& a, const V<float, N>& b, const V<float, N>& t) { return a + (b - a) * t; }
template<class T, int N> inline V<T, N> mix(const V<T, N>& a, const V<T, N>& b, const V<bool, N>& c) {
  V<T, N> r; for (int i = 0; i < N; i++) r[i] = c[i] ? b[i] : a[i]; return r; }
inline float step(float e, float x) { return x < e ? 0.0f : 1.0f; }
template<int N> inline V<float, N> step(const V<float, N>& e, const V<float, N>& x) { return each2<float>(e, x, [](float p, float q) { return step(p, q); }); }
template<int N> inline V<float, N> step(float e, const V<float, N>& x) { return step(V<float, N>(e), x); }
inline float smoothstep(float a, float b, float x) { float t = clamp((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
template<int N> inline V<float, N> smoothstep(const V<float, N>& a, const V<float, N>& b, const V<float, N>& x) {
  V<float, N> r; for (int i = 0; i < N; i++) r[i] = smoothstep(a[i], b[i], x[i]); return r; }
template<int N> inline V<float, N> smoothstep(float a, float b, const V<float, N>& x) { return smoothstep(V<float, N>(a), V<float, N>(b), x); }

// ── Vectors ───────────────────────────────────────────────────────
inline float dot(float a, float b) { return a * b; }
template<int N> inline float dot(const V<float, N>& a, const V<float, N>& b) { float s = 0.0f; for (int i = 0; i < N; i++) s += a[i] * b[i]; return s; }
inline float length(float a) { return std::fabs(a); }
template<int N> inline float length(const V<float, N>& a) { return std::sqrt(dot(a, a)); }
inline float distance(float a, float b) { return std::fabs(a - b); }
template<int N> inline float distance(const V<float, N>& a, const V<float, N>& b) { return length(a - b); }
inline float normalize(float a) { return sign(a); }
template<int N> inline V<float, N> normalize(const V<float, N>& a) { return a / length(a); }
inline vec3 cross(const vec3& a, const vec3& b) { return vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
template<int N> inline V<float, N> reflect(const V<float, N>& i, const V<float, N>& n) { return i - n * (2.0f * dot(n, i)); }
template<int N> inline V<float, N> refract(const V<float, N>& i, const V<float, N>& n, float eta) {
  float d = dot(n, i), k = 1.0f - eta * eta * (1.0f - d * d);
  return k < 0.0f ? V<float, N>(0.0f) : i * eta - n * (eta * d + std::sqrt(k)); }
template<int N> inline V<float, N> faceforward(const V<float, N>& n, const V<float, N>& i, const V<float, N>& r) {
  return dot(r, i) < 0.0f ? n : -n; }

// ── Matrices (of columns) ─────────────────────────────────────────
template<int N> struct M {
  V<float, N> c[N];
  M() = default;
  constexpr M(V<float, N> a, V<float, N> b) : c{a, b} {}
  constexpr M(V<float, N> a, V<float, N> b, V<float, N> d) : c{a, b, d} {}
  constexpr M(V<float, N> a, V<float, N> b, V<float, N> d, V<float, N> e) : c{a, b, d, e} {}
  V<float, N>& operator[](int i) { return c[i]; }
  constexpr const V<float, N>& operator[](int i) const { return c[i]; }
};
typedef M<2> mat2; typedef M<3> mat3; typedef M<4> mat4;
template<int N> inline V<float, N> operator*(const M<N>& m, const V<float, N>& v) {
  V<float, N> r(0.0f); for (int j = 0; j < N; j++) r = r + m[j] * v[j]; return r; }
template<int N> inline M<N> operator*(const M<N>& a, const M<N>& b) { M<N> r; for (int j = 0; j < N; j++) r[j] = a * b[j]; return r; }
template<int N> inline M<N> operator+(const M<N>& a, const M<N>& b) { M<N> r; for (int j = 0; j < N; j++) r[j] = a[j] + b[j]; return r; }
template<int N> inline M<N> operator-(const M<N>& a, const M<N>& b) { M<N> r; for (int j = 0; j < N; j++) r[j] = a[j] - b[j]; return r; }
template<int N, class S, class = Num<S>> inline M<N> operator*(const M<N>& a, S s) { M<N> r; for (int j = 0; j < N; j++) r[j] = a[j] * float(s); return r; }
template<int N, class S, class = Num<S>> inline M<N> operator*(S s, const M<N>& a) { return a * s; }
template<int N> inline M<N> transpose(const M<N>& a) { M<N> r; for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) r[i][j] = a[j][i]; return r; }
inline float determinant(const mat2& m) { return m[0].x * m[1].y - m[1].x * m[0].y; }
inline float determinant(const mat3& m) { return dot(m[0], cross(m[1], m[2])); }
inline float determinant(const mat4& m) {
  float s = 0.0f;
  for (int j = 0; j < 4; j++) {
    mat3 minor; int k = 0;
    for (int c = 0; c < 4; c++) if (c != j) { minor[k] = vec3(m[c].y, m[c].z, m[c].w); k++; }
    s += (j % 2 == 0 ? 1.0f : -1.0f) * m[j].x * determinant(minor);
  }
  return s; }

// ── Bits ──────────────────────────────────────────────────────────
inline uint floatBitsToUint(float f) { uint u; std::memcpy(&u, &f, 4); return u; }
inline int floatBitsToInt(float f) { int u; std::memcpy(&u, &f, 4); return u; }
inline float uintBitsToFloat(uint u) { float f; std::memcpy(&f, &u, 4); return f; }
inline float intBitsToFloat(int u) { float f; std::memcpy(&f, &u, 4); return f; }
inline uint packHalf2x16(const vec2& v) {
  _Float16 a = (_Float16)v.x, b = (_Float16)v.y; uint16_t p, q;
  std::memcpy(&p, &a, 2); std::memcpy(&q, &b, 2); return uint(p) | (uint(q) << 16); }
inline vec2 unpackHalf2x16(uint u) {
  uint16_t p = uint16_t(u & 65535u), q = uint16_t(u >> 16); _Float16 a, b;
  std::memcpy(&a, &p, 2); std::memcpy(&b, &q, 2); return vec2(float(a), float(b)); }

// ── Buffers ───────────────────────────────────────────────────────
// (a buffer a kernel reads: its elements, n of them; outside them, an
// element of zeros, as a GPU's robust reads give: milang code reads no
// memory but its own)
// A buffer read at any index: outside 0 .. n-1 by its edge, zeros (0),
// the nearest element (1, clamp) or i mod n (2, wrap); an empty one reads
// zeros.
template<class T> struct Buf {
  const T* p; long n; int edge = 0;
  T operator[](long i) const {
    if (i < 0 || i >= n) {
      if (n <= 0 || edge == 0) return T{};
      i = edge == 1 ? (i < 0 ? 0 : n - 1) : ((i % n) + n) % n;
    }
    T v; std::memcpy(&v, p + i, sizeof(T)); return v;
  }
};

// ── Running a kernel over 0 .. n-1 ─────────────────────────────────
// The backends, each a namespace of three primitives: parallel_for(n, f)
// calls f(i) for each i in 0 .. n-1, parallel_reduce(n, id, f, c)
// combines f(0) .. f(n-1) with c, associative with identity id, and
// parallel_scan(n, id, f, c, out, excl) writes out[i], the combination of
// f(0) .. f(i) (excl: of f(0) .. f(i-1), id for out[0]). A kernel
// calls its backend's (be_serial::, be_openmp::), so kernels of different
// backends can be compiled together. be_openmp (compiled with -fopenmp):
// the range split over OpenMP's threads, each folding a share of it in
// order from id, the shares then combined in order (the same result for
// the same number of threads); a scan scans each share, then adds to it
// what the shares before it combine to. Another backend is another
// namespace of the same three.
namespace be_serial {
template<class F> void parallel_for(long n, F f) {
  for (long i = 0; i < n; i++) f(i);
}
template<class T, class F, class C> T parallel_reduce(long n, T id, F f, C c) {
  T acc = id;
  for (long i = 0; i < n; i++) acc = c(acc, f(i));
  return acc;
}
template<class T, class F, class C> void parallel_scan(long n, T id, F f, C c, T *out, bool excl) {
  T acc = id;
  for (long i = 0; i < n; i++) {
    T v = f(i);
    if (excl) { out[i] = acc; acc = c(acc, v); } else { acc = c(acc, v); out[i] = acc; }
  }
}
}
#if defined(_OPENMP)
namespace be_openmp {
template<class F> void parallel_for(long n, F f) {
  _Pragma("omp parallel for schedule(static)")
  for (long i = 0; i < n; i++) f(i);
}
template<class T, class F, class C> T parallel_reduce(long n, T id, F f, C c) {
  int nt = n > 0 ? omp_get_max_threads() : 1;
  std::vector<T> part(nt, id);
  _Pragma("omp parallel num_threads(nt)")
  {
    int t = omp_get_thread_num(), m = omp_get_num_threads();
    long lo = n * t / m, hi = n * (t + 1) / m;
    T acc = id;
    for (long i = lo; i < hi; i++) acc = c(acc, f(i));
    part[t] = acc;
  }
  T acc = id;
  for (int t = 0; t < nt; t++) acc = c(acc, part[t]);
  return acc;
}
template<class T, class F, class C> void parallel_scan(long n, T id, F f, C c, T *out, bool excl) {
  int nt = n > 0 ? omp_get_max_threads() : 1;
  std::vector<T> part(nt + 1, id);
  _Pragma("omp parallel num_threads(nt)")
  {
    int t = omp_get_thread_num(), m = omp_get_num_threads();
    long lo = n * t / m, hi = n * (t + 1) / m;
    // (each share scanned from id, its total kept)
    T acc = id;
    for (long i = lo; i < hi; i++) {
      T v = f(i);
      if (excl) { out[i] = acc; acc = c(acc, v); } else { acc = c(acc, v); out[i] = acc; }
    }
    part[t + 1] = acc;
    _Pragma("omp barrier")
    _Pragma("omp single")
    {
      for (int u = 1; u <= m; u++) part[u] = c(part[u - 1], part[u]);
    }
    // (then what the shares before it combine to, put before each)
    T off = part[t];
    if (t > 0) for (long i = lo; i < hi; i++) out[i] = c(off, out[i]);
  }
}
}
#endif

}  // namespace mg
