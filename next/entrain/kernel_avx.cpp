#include <immintrin.h>

#include "entrain/kernel.h"

namespace entrain {

namespace {

struct V {
    __m256d v;
};
inline V load(const double* p) { return {_mm256_loadu_pd(p)}; }
inline void store(double* p, V a) { _mm256_storeu_pd(p, a.v); }
inline V splat(double x) { return {_mm256_set1_pd(x)}; }
inline V operator+(V a, V b) { return {_mm256_add_pd(a.v, b.v)}; }
inline V operator-(V a, V b) { return {_mm256_sub_pd(a.v, b.v)}; }
inline V operator*(V a, V b) { return {_mm256_mul_pd(a.v, b.v)}; }
inline V larger(V a, V b) { return {_mm256_max_pd(a.v, b.v)}; }
inline V smaller(V a, V b) { return {_mm256_min_pd(a.v, b.v)}; }
inline V size_of(V a) { return {_mm256_andnot_pd(_mm256_set1_pd(-0.0), a.v)}; }
inline void give(float* out, V l, V r, float level) {
    const __m128 k = _mm_set1_ps(level);
    const __m128 a = _mm_mul_ps(_mm256_cvtpd_ps(l.v), k);
    const __m128 b = _mm_mul_ps(_mm256_cvtpd_ps(r.v), k);
    _mm_storeu_ps(out, _mm_unpacklo_ps(a, b));
    _mm_storeu_ps(out + 4, _mm_unpackhi_ps(a, b));
}

}  // namespace

}  // namespace entrain

#include "entrain/kernel.inl"

namespace entrain {

const Kernel AVX{add, scale, measure, finish};

}  // namespace entrain
