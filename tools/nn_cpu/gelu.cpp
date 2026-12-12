// Offline x86-64 AVX2 experiment for a float32 GELU. No global dispatch.
#include <pybind11/numpy.h>
#include <immintrin.h>
#include <cmath>
#include <stdexcept>

namespace py = pybind11;

static inline __m256d splat(double x) { return _mm256_set1_pd(x); }

// For -64 <= x <= 0, split exp(x) into 2^k and a small residual.
// |r| <= ln(2)/2. Degree 13 has truncation error below 7e-18.
static inline __m256d exp_negative(__m256d x) {
    auto k = _mm256_round_pd(_mm256_mul_pd(x, splat(1.4426950408889634)),
                             _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
    auto r = _mm256_sub_pd(x, _mm256_mul_pd(k, splat(0.6931471805599453)));
    auto bits = _mm256_slli_epi64(_mm256_cvtepi32_epi64(
        _mm256_cvtpd_epi32(_mm256_add_pd(k, splat(1023.0)))), 52);
    auto p = splat(1.0 / 6227020800.0);
    for (double c : {1.0/479001600, 1.0/39916800, 1.0/3628800, 1.0/362880,
                     1.0/40320, 1.0/5040, 1.0/720, 1.0/120, 1.0/24,
                     1.0/6, 0.5, 1.0, 1.0}) {
        p = _mm256_add_pd(splat(c), _mm256_mul_pd(r, p));
    }
    return _mm256_mul_pd(p, _mm256_castsi256_pd(bits));
}

// Match the reference operation order, including rounding x/sqrt(2) to float
// before the double-precision Abramowitz-Stegun 7.1.26 approximation.
static inline __m128 activate(__m128 x) {
    auto u = _mm_div_ps(x, _mm_set1_ps(std::sqrt(2.0f)));
    auto z = _mm256_cvtps_pd(_mm_andnot_ps(_mm_set1_ps(-0.0f), u));
    auto t = _mm256_div_pd(splat(1), _mm256_add_pd(splat(1), _mm256_mul_pd(splat(0.3275911), z)));
    auto p = splat(1.061405429);
    for (double c : {-1.453152027, 1.421413741, -0.284496736, 0.254829592}) {
        p = _mm256_add_pd(splat(c), _mm256_mul_pd(t, p));
    }
    // Beyond 8 the reference erf has already rounded to 1 in double.
    auto neg = _mm256_sub_pd(splat(0), _mm256_min_pd(_mm256_mul_pd(z, z), splat(64)));
    auto tail = _mm256_mul_pd(_mm256_mul_pd(t, p), exp_negative(neg));
    auto mag = _mm256_sub_pd(splat(1), tail);
    auto sign = _mm256_and_pd(_mm256_cvtps_pd(u), splat(-0.0));
    auto factor = _mm256_add_pd(splat(1), _mm256_xor_pd(sign, mag));
    return _mm256_cvtpd_ps(_mm256_mul_pd(factor, _mm256_cvtps_pd(_mm_mul_ps(x, _mm_set1_ps(0.5f)))));
}

static py::array_t<float> gelu(const py::array_t<float, py::array::c_style>& x) {
    if (x.size() % 4) throw std::invalid_argument("Expected a multiple of four float32 elements");
    py::array_t<float> out(x.request().shape);
    const float* src = x.data();
    float* dst = out.mutable_data();
    for (py::ssize_t i = 0; i < x.size(); i += 4)
        _mm_storeu_ps(dst+i, activate(_mm_loadu_ps(src+i)));
    return out;
}

PYBIND11_MODULE(nn_gelu_avx2, m) {
    m.def("gelu", &gelu, py::arg("x").noconvert());
}
