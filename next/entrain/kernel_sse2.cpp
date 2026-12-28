#include <immintrin.h>
#include <intrin.h>

#include "entrain/kernel.h"

namespace entrain {

namespace {

struct V {
    __m128d a, b;
};
inline V load(const double* p) { return {_mm_loadu_pd(p), _mm_loadu_pd(p + 2)}; }
inline void store(double* p, V x) {
    _mm_storeu_pd(p, x.a);
    _mm_storeu_pd(p + 2, x.b);
}
inline V splat(double x) { return {_mm_set1_pd(x), _mm_set1_pd(x)}; }
inline V operator+(V x, V y) { return {_mm_add_pd(x.a, y.a), _mm_add_pd(x.b, y.b)}; }
inline V operator-(V x, V y) { return {_mm_sub_pd(x.a, y.a), _mm_sub_pd(x.b, y.b)}; }
inline V operator*(V x, V y) { return {_mm_mul_pd(x.a, y.a), _mm_mul_pd(x.b, y.b)}; }
inline V larger(V x, V y) { return {_mm_max_pd(x.a, y.a), _mm_max_pd(x.b, y.b)}; }
inline V smaller(V x, V y) { return {_mm_min_pd(x.a, y.a), _mm_min_pd(x.b, y.b)}; }
inline V size_of(V x) {
    const __m128d sign = _mm_set1_pd(-0.0);
    return {_mm_andnot_pd(sign, x.a), _mm_andnot_pd(sign, x.b)};
}
inline void give(float* out, V l, V r, float level) {
    const __m128 k = _mm_set1_ps(level);
    const __m128 a = _mm_mul_ps(_mm_movelh_ps(_mm_cvtpd_ps(l.a), _mm_cvtpd_ps(l.b)), k);
    const __m128 b = _mm_mul_ps(_mm_movelh_ps(_mm_cvtpd_ps(r.a), _mm_cvtpd_ps(r.b)), k);
    _mm_storeu_ps(out, _mm_unpacklo_ps(a, b));
    _mm_storeu_ps(out + 4, _mm_unpackhi_ps(a, b));
}

}  // namespace

}  // namespace entrain

#include "entrain/kernel.inl"

namespace entrain {

const Kernel SSE2{add, scale, measure, finish};

const Kernel& kernel() {
    static const bool avx = [] {
        int r[4];
        __cpuid(r, 1);
        // The processor has it, and Windows saves its registers.
        return (r[2] & 1 << 27) != 0 && (r[2] & 1 << 28) != 0 && (_xgetbv(0) & 6) == 6;
    }();
    return avx ? AVX : SSE2;
}

}  // namespace entrain
