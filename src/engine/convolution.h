// Fast convolution: applies the response of the surroundings to the gunshot. Radix-4 Fourier transform, eight numbers at a time. The
// forward transform leaves its results out of order and the inverse starts from that same order, so neither has to sort them.
#pragma once
#include <immintrin.h>
#include <memory>
#include <mutex>
#include "base.h"

namespace gs {

struct Stereo {
    std::vector<float> l, r;
    size_t size() const { return l.size(); }
    void resize(size_t n) { l.resize(n), r.resize(n); }
};

namespace fourier {

// Twiddle factors of a stage of size n: w^k, w^2k and w^3k for k < n / 4, with w = exp(-2 i pi / n).
struct Stage {
    std::vector<float> re[3], im[3];
};
inline const Stage& stage(int bits) {  // computed once, shared by all threads
    static std::once_flag once[32];
    static std::unique_ptr<Stage> all[32];
    std::call_once(once[bits], [bits] {
        auto s = std::make_unique<Stage>();
        const size_t n = size_t(1) << bits;
        for (int m = 0; m < 3; m++)
            for (size_t k = 0; k < n / 4; k++) {
                const double a = -2 * 3.141592653589793 * double(k) * (m + 1) / double(n);
                s->re[m].push_back(float(std::cos(a)));
                s->im[m].push_back(float(std::sin(a)));
            }
        all[bits] = std::move(s);
    });
    return *all[bits];
}

// One number or eight at a time: the same computation is written only once.
struct One {
    static constexpr size_t kWide = 1;
    float v;
    static One load(const float* p) { return {*p}; }
    void store(float* p) const { *p = v; }
};
inline One operator+(One a, One b) { return {a.v + b.v}; }
inline One operator-(One a, One b) { return {a.v - b.v}; }
inline One operator*(One a, One b) { return {a.v * b.v}; }
struct Eight {
    static constexpr size_t kWide = 8;
    __m256 v;
    static Eight load(const float* p) { return {_mm256_loadu_ps(p)}; }
    void store(float* p) const { _mm256_storeu_ps(p, v); }
};
inline Eight operator+(Eight a, Eight b) { return {_mm256_add_ps(a.v, b.v)}; }
inline Eight operator-(Eight a, Eight b) { return {_mm256_sub_ps(a.v, b.v)}; }
inline Eight operator*(Eight a, Eight b) { return {_mm256_mul_ps(a.v, b.v)}; }

template <class F, bool back>
void butterflies(float* re, float* im, size_t q, const Stage& w) {
    float *R[4] = {re, re + q, re + 2 * q, re + 3 * q}, *I[4] = {im, im + q, im + 2 * q, im + 3 * q};
    static constexpr int kTurn[4] = {-1, 1, 0, 2};  // the quarters come out in the order 0, 2, 1, 3
    for (size_t k = 0; k < q; k += F::kWide) {
        F r[4], i[4];
        for (int m = 0; m < 4; m++) r[m] = F::load(R[m] + k), i[m] = F::load(I[m] + k);
        if constexpr (back)
            for (int m = 1; m < 4; m++) {
                const F c = F::load(&w.re[kTurn[m]][k]), s = F::load(&w.im[kTurn[m]][k]), x = r[m] * c + i[m] * s;
                i[m] = i[m] * c - r[m] * s;
                r[m] = x;
            }
        F x[4], y[4];
        if constexpr (back) {
            const F ar = r[0] + r[1], ai = i[0] + i[1], br = r[0] - r[1], bi = i[0] - i[1];
            const F cr = r[2] + r[3], ci = i[2] + i[3], dr = i[3] - i[2], di = r[2] - r[3];  // d = i (c2 - c3)
            x[0] = ar + cr, y[0] = ai + ci, x[1] = br + dr, y[1] = bi + di, x[2] = ar - cr, y[2] = ai - ci, x[3] = br - dr, y[3] = bi - di;
        } else {
            const F ar = r[0] + r[2], ai = i[0] + i[2], br = r[1] + r[3], bi = i[1] + i[3];
            const F cr = r[0] - r[2], ci = i[0] - i[2], dr = i[1] - i[3], di = r[3] - r[1];  // d = -i (a1 - a3)
            x[0] = ar + br, y[0] = ai + bi, x[1] = ar - br, y[1] = ai - bi, x[2] = cr + dr, y[2] = ci + di, x[3] = cr - dr, y[3] = ci - di;
            for (int m = 1; m < 4; m++) {
                const F c = F::load(&w.re[kTurn[m]][k]), s = F::load(&w.im[kTurn[m]][k]), z = x[m] * c - y[m] * s;
                y[m] = x[m] * s + y[m] * c;
                x[m] = z;
            }
        }
        for (int m = 0; m < 4; m++) x[m].store(R[m] + k), y[m].store(I[m] + k);
    }
}
inline void pairs(float* re, float* im) {
    const float a = re[0], b = im[0];
    re[0] = a + re[1], im[0] = b + im[1], re[1] = a - re[1], im[1] = b - im[1];
}
// From large to small going forward, the opposite going back. Each quarter is finished before the next one starts, so it stays in the
// CPU cache.
template <bool back>
void run(float* re, float* im, int bits) {
    if (bits == 0) return;
    if (bits == 1) return pairs(re, im);
    const size_t q = size_t(1) << (bits - 2);
    const auto cross = [&] {
        if (q >= 8)
            butterflies<Eight, back>(re, im, q, stage(bits));
        else
            butterflies<One, back>(re, im, q, stage(bits));
    };
    if constexpr (!back) cross();
    if (bits > 2)
        for (int m = 0; m < 4; m++) run<back>(re + m * q, im + m * q, bits - 2);
    if constexpr (back) cross();
}

}  // namespace fourier

// Convolves x (its first "used" numbers) with h, which receives the result. x, h.l and h.r are real: a single complex computation
// handles both ears.
inline void convolve(const std::vector<float>& x, size_t used, Stereo& h) {
    int bits = 3;
    while ((size_t(1) << bits) < used + h.size()) bits++;
    const size_t n = size_t(1) << bits;
    std::vector<float> re(n, 0.f), im(n, 0.f);
    std::copy_n(x.begin(), used, re.begin());
    h.resize(n);
    fourier::run<false>(re.data(), im.data(), bits);
    fourier::run<false>(h.l.data(), h.r.data(), bits);
    const __m256 scale = _mm256_set1_ps(1 / float(n));
    for (size_t i = 0; i < n; i += 8) {
        const __m256 a = _mm256_mul_ps(_mm256_loadu_ps(&re[i]), scale), b = _mm256_mul_ps(_mm256_loadu_ps(&im[i]), scale);
        const __m256 c = _mm256_loadu_ps(&h.l[i]), d = _mm256_loadu_ps(&h.r[i]);
        _mm256_storeu_ps(&h.l[i], _mm256_fmsub_ps(a, c, _mm256_mul_ps(b, d)));
        _mm256_storeu_ps(&h.r[i], _mm256_fmadd_ps(a, d, _mm256_mul_ps(b, c)));
    }
    fourier::run<true>(h.l.data(), h.r.data(), bits);
}

}  // namespace gs
