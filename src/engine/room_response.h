// The response of the surroundings: turns the energy of the bounces into a sound that the convolution applies to the gunshot.
#pragma once
#include "convolution.h"
#include "bounces.h"

namespace gs {

struct Response {
    Stereo ir;
    float near2 = 0, far2 = 0;  // energy of the near bounces and of the simulated distance
};

struct Echoing {  // what should be heard of the surroundings
    float amount = 1;
    float dist = 0;      // from the shooter to the ear; the falloff is softened like that of the direct sound
    float length = 1;    // makes it longer or shorter
    float far_ = 0;      // the simulated distance (hills, buildings out of reach)
    float farDelay = 0;  // its delay, s
    float speed = 1;     // slow motion
    uint32_t seed = 1;
    int most = 1 << 30;   // computes only the start, in samples
    float airHz = 20000;  // what the air removed on the way from the shooter...
    float metres = 0;     // ... over this distance: the bounces already include its basic absorption
    float farHz = 20000;  // the same for the distance, walls included
    float wear = 0;       // muffling by distance travelled and number of walls hit
    bool blend = false;   // blends bounces that are too sparse and would be heard one by one
};

namespace detail {

using Ways = Bounces::Ways;
constexpr int kLanes = 8 * kBands;  // eight directions of four bands, stored in a row

// The simulated distance: irregular puffs, each from one side, duller and duller. Returns its energy.
template <class Rnd>
float addDistance(std::vector<Ways>& energy, int bins, const Echoing& e, const Bands& left, float open, Rnd rnd) {
    static constexpr Bands tone = {.7f, 1.2f, 1.f, .25f}, fade = {1.25f, 1.05f, .8f, .4f};
    struct Lump {
        float t, w, g;
        int way;
    } lumps[9];
    float at = .09f;
    for (auto& u : lumps) {
        u.t = at, u.w = .035f + at * .13f;
        u.g = .55f + .45f * rnd();
        u.way = int((rnd() + 1) * 4) & 7;
        at *= 1.3f + .12f * rnd();
    }
    double norm = 0;
    std::vector<std::array<float, 8>> ways(kBins);
    std::vector<float> all(kBins, 0.f);
    for (int i = 0; i < kBins; i++) {
        const float t = i * kBin - e.farDelay;
        const float base = t <= 0 ? 0 : smooth(.03f, .14f, t) * (std::exp(-13.8f * t / 1.1f) + .003f * std::exp(-13.8f * t / 3));
        if (base < 1e-9f) continue;
        ways[i].fill(base * .35f / 8);
        all[i] = base * .35f;
        for (auto& u : lumps) {
            const float x = (t - u.t) / u.w;
            if (std::fabs(x) > 4) continue;
            const float y = base * u.g * 1.6f * std::exp(-x * x);
            ways[i][u.way] += y * .7f;
            ways[i][(u.way + 1) & 7] += y * .3f;
            all[i] += y;
        }
        norm += all[i];
    }
    if (norm <= 0) return 0;
    const float e0 = .0165f * e.far_ * e.far_ * 4 * smooth(0, .35f, open);
    float total = 0;
    for (int i = 0; i < bins; i++) {
        if (all[i] <= 0) continue;
        for (int q = 0; q < kBands; q++) {
            const float late = std::max(0.f, i * kBin - e.farDelay);
            const float f = float(e0 / norm) * tone[q] * left[q] * std::exp(-5.5f * late * (1 / fade[q] - 1 / 1.25f));
            for (int d = 0; d < 8; d++) energy[i].e[d][q] += f * ways[i][d];
            total += f * all[i] / kBands;
        }
    }
    return total;
}

// Eight different noises, one per direction, each placed between the two ears. If a single wall responds, there is a single noise, so a
// precise position. out: for each moment, the four bands on the left, then the four on the right.
inline void noise(const std::vector<Ways>& energy, int last, float per, const Listener& me, uint32_t rng, int n, std::vector<float>& out) {
    struct Side {
        int l, r;  // delay of each ear, in samples
        alignas(16) float gl[4], gr[4];
    } side[8];
    for (int d = 0; d < 8; d++) {
        const float a = d * kPi / 4;
        const Hear h = hear({std::sin(a), std::cos(a), 0}, me);
        const int late = std::min(60, int(std::lround(std::fabs(h.late) * kRate)));
        side[d].l = h.late > 0 ? late : 0;
        side[d].r = h.late > 0 ? 0 : late;
        std::copy_n(h.l, 4, side[d].gl);
        std::copy_n(h.r, 4, side[d].gr);
    }
    std::vector<Ways> amp(size_t(last) + 3);
    const __m256 share = _mm256_set1_ps(1 / per);
    for (size_t i = 0; i < std::min<size_t>(amp.size(), kBins); i++)
        for (int q = 0; q < kLanes; q += 8)
            _mm256_storeu_ps(&amp[i].e[0][0] + q, _mm256_sqrt_ps(_mm256_mul_ps(_mm256_loadu_ps(&energy[i].e[0][0] + q), share)));
    // The signs of the noise: four random bits become four signs.
    static const auto signs = [] {
        std::array<std::array<float, 4>, 16> t{};
        for (int i = 0; i < 16; i++)
            for (int q = 0; q < 4; q++) t[i][q] = i >> q & 1 ? 1.f : -1.f;
        return t;
    }();
    uint64_t dice = (uint64_t(rng) << 32 | rng) ^ 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < n; i++) {
        const float x = std::max(0.f, i / per - .5f);
        const int j = int(x);
        if (j + 1 >= int(amp.size())) break;
        dice ^= dice << 13;
        dice ^= dice >> 7;
        dice ^= dice << 17;
        const uint32_t bits = uint32_t(dice >> 24);
        const __m128 f = _mm_set1_ps(x - j);
        for (int d = 0; d < 8; d++) {
            const __m128 a0 = _mm_loadu_ps(amp[j].e[d]), a1 = _mm_loadu_ps(amp[j + 1].e[d]);
            const __m128 y = _mm_mul_ps(_mm_loadu_ps(signs[bits >> (d * 4) & 15].data()), _mm_fmadd_ps(_mm_sub_ps(a1, a0), f, a0));
            float *l = &out[size_t(i + side[d].l) * 8], *r = &out[size_t(i + side[d].r) * 8 + 4];
            _mm_storeu_ps(l, _mm_fmadd_ps(y, _mm_load_ps(side[d].gl), _mm_loadu_ps(l)));
            _mm_storeu_ps(r, _mm_fmadd_ps(y, _mm_load_ps(side[d].gr), _mm_loadu_ps(r)));
        }
    }
}

// Each band keeps only its own frequencies: a low-pass at the top, then what is below is removed. The eight filters run together.
inline void bandsToSound(const std::vector<float>& in, float speed, Stereo& out) {
    static constexpr Bands color = {.65f, 1.f, 1.25f, 1.15f};  // less bass, more detail
    static constexpr float edge[5] = {0, 250, 1000, 4000, 0};
    alignas(32) float gain[8], topA[8], topB[8], lowA[8], lowB[8];
    for (int q = 0; q < 8; q++) {
        const int band = q & 3;
        LowPass top, low;
        if (band < 3) top.set(edge[band + 1] * speed);
        if (band > 0)
            low.set(edge[band] * speed);
        else
            low.b0 = 0;
        gain[q] = color[band];
        topA[q] = top.a1, topB[q] = top.b0, lowA[q] = low.a1, lowB[q] = low.b0;
    }
    const __m256 g = _mm256_load_ps(gain), ta = _mm256_load_ps(topA), tb = _mm256_load_ps(topB), la = _mm256_load_ps(lowA),
                 lb = _mm256_load_ps(lowB);
    __m256 t1 = _mm256_setzero_ps(), t2 = t1, l1 = t1, l2 = t1;
    for (size_t i = 0; i < out.size(); i++) {
        const __m256 x = _mm256_mul_ps(_mm256_loadu_ps(&in[i * 8]), g);
        t1 = _mm256_fmadd_ps(ta, t1, _mm256_mul_ps(tb, x));
        t2 = _mm256_fmadd_ps(ta, t2, _mm256_mul_ps(tb, t1));
        l1 = _mm256_fmadd_ps(la, l1, _mm256_mul_ps(lb, x));
        l2 = _mm256_fmadd_ps(la, l2, _mm256_mul_ps(lb, l1));
        __m256 y = _mm256_sub_ps(t2, l2);
        y = _mm256_hadd_ps(y, y);
        y = _mm256_hadd_ps(y, y);
        out.l[i] = _mm256_cvtss_f32(y);
        out.r[i] = _mm_cvtss_f32(_mm256_extractf128_ps(y, 1));
    }
}

// Number of equally strong arrivals around each moment (over 10 ms), indoors. 0: too few, 1: enough to place them one by one without
// hearing separate clicks. Outdoors, the first bounces always stay sharp.
inline std::vector<float> crowded(const Bounces& b, int bins) {
    std::vector<float> c(bins, 1.f);
    const float closed = 1 - smooth(.05f, .5f, b.open());
    for (int i = 0; i < bins; i++) {
        double sum = 0, squares = 1e-30;
        for (int j = std::max(0, i - 2); j <= std::min(kBins - 1, i + 2); j++) {
            for (auto& way : b.ways[j].e) sum += way[1] + way[2];
            squares += b.squares[j];
        }
        c[i] = 1 - closed * (1 - smooth(20, 60, float(sum * sum / squares)));
    }
    return c;
}

// How many slices to spread each slice over. A closed place responds with thousands of dense arrivals; from far away the computation
// only finds a few dozen, and each would sound like a small crack of wood. So the width grows until there are enough of them.
inline std::vector<int> widths(const Bounces& b, int reach) {
    constexpr float kEnough = 60;
    const int most = int(45 * (1 - smooth(.05f, .5f, b.open())));  // 90 ms; outdoors, echoes must stay separate
    std::vector<double> sum(kBins + 1, 0), squares(kBins + 1, 0);
    for (int i = 0; i < kBins; i++) {
        double mid = 0;
        for (auto& way : b.ways[i].e) mid += way[1] + way[2];
        sum[i + 1] = sum[i] + mid;
        squares[i + 1] = squares[i] + b.squares[i];
    }
    std::vector<int> w(reach);
    for (int i = 0; i < reach; i++) {
        w[i] = 1 + int(i * .05f);
        for (; w[i] < most; w[i]++) {
            const int from = std::max(0, i - w[i]), to = std::min(kBins, i + w[i] + 1);
            const double all = sum[to] - sum[from];
            if (all * all >= kEnough * (squares[to] - squares[from])) break;
        }
    }
    return w;
}

}  // namespace detail

inline Response response(const Bounces& b, const Echoing& e) {
    Response o;
    uint32_t rng = e.seed * 747796405u + 77;
    auto rnd = [&] {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return float(rng & 0xffffff) / 8388608.f - 1;
    };
    const float shorter = 13.8f / std::max(.08f, b.rt60) * (1 / std::max(.2f, e.length) - 1);  // length correction
    // A real gunshot fills the space far more than headphones can, so weak places are raised a little. Outdoors, a weak place must stay
    // weak. The strength of a place is judged at equal distance.
    const float m = std::max(1.f, e.dist), most = 3.2f - 1.9f * smooth(.05f, .6f, b.open());
    const float lift = e.amount * 1.3f * std::clamp(std::pow(std::max(1e-4f, b.level * m), -.5f), .6f, most) * std::pow(m, .53f);
    const bool blend = e.blend && !b.squares.empty();
    const float per = kBin / e.speed * kRate;  // samples per slice
    const int bins = int(std::min<double>(kBins, e.most / per + 4)),
              // What comes later spreads back to here
        reach = std::min(kBins, std::max(int(bins / .95f) + 4, blend ? bins + 46 : 0));

    // What the air and the walls leave of each band, for the distance (left) and for the bounces (veil)
    Bands left, veil;
    const bool dull = e.airHz < 19000;
    static constexpr Bands hz = {125, 500, 2000, 6000};
    for (int q = 0; q < kBands; q++) {
        left[q] = passed(hz[q], e.farHz);
        veil[q] = dull ? std::min(1.f, passed(hz[q], e.airHz) / std::exp(-kAirLoss[q] * e.metres)) : 1.f;
    }

    // The energy of each slice, spread over its neighbours, wider and wider over time
    std::vector<detail::Ways> energy(kBins);
    const auto tone = [&](int bin) {  // what is left of each band at this moment
        Bands x = veil;
        if (e.wear > 0 && bin < int(b.walls.size())) {
            const float hertz = worn(bin * kBin * kSound, b.walls[bin].mean(), e.wear);
            for (int q = 0; q < kBands; q++) x[q] *= passed(hz[q], hertz);
        }
        return x;
    };
    const std::vector<int> width = blend ? detail::widths(b, reach) : std::vector<int>();
    // 82 ms: after that, everything is noise
    const std::vector<float> crowd = blend ? detail::crowded(b, 41) : std::vector<float>(41, 1.f);
    const auto single = [&](float t) { return (1 - smooth(.05f, .08f, t)) * crowd[std::min(40, int(t / kBin))]; };
    int first = 0;  // nothing before the first arrival
    while (blend && first < reach - 1 && b.squares[first] <= 0) first++;
    for (int i = 0; i < reach; i++) {
        const float* from = &b.ways[i].e[0][0];
        __m256 any = _mm256_setzero_ps();
        for (int q = 0; q < detail::kLanes; q += 8) any = _mm256_or_ps(any, _mm256_loadu_ps(from + q));
        if (_mm256_testz_si256(_mm256_castps_si256(any), _mm256_castps_si256(any))) continue;
        const int least = 1 + int(i * .05f), w = blend ? width[i] : least, begin = std::max(w > least ? first : 0, i - w);
        const float t = i * kBin, late = 1 - single(t), full = lift * lift * std::min(20.f, std::exp(-shorter * t));
        float mid = 0;
        for (auto& way : b.ways[i].e) mid += way[1] + way[2];
        o.near2 += full * mid / 2;
        if (late <= 0) continue;                       // the very first bounces are placed one by one, below
        const int cut = std::max(0, w - (i - begin));  // what the triangle loses before the first arrival is given back to the rest
        const Bands now = tone(i);
        const __m256 shade = _mm256_setr_ps(now[0], now[1], now[2], now[3], now[0], now[1], now[2], now[3]);
        const __m256 scale =
            _mm256_mul_ps(_mm256_set1_ps(late * full / float((w + 1) * (w + 1) - (begin == 0 ? 0 : cut * (cut + 1) / 2))), shade);
        __m256 add[detail::kLanes / 8];
        for (int q = 0; q < 4; q++) add[q] = _mm256_mul_ps(_mm256_loadu_ps(from + q * 8), scale);
        for (int j = begin; j <= std::min(bins - 1, i + w); j++) {
            const __m256 c = _mm256_set1_ps(float(w + 1 - std::abs(i - j)));
            float* to = &energy[j].e[0][0];
            for (int q = 0; q < 4; q++) _mm256_storeu_ps(to + q * 8, _mm256_fmadd_ps(c, add[q], _mm256_loadu_ps(to + q * 8)));
        }
    }
    float open = 0;
    for (float x : b.horizon) open += x / kBands;
    if (e.far_ > 0 && open > .002f) o.far2 = detail::addDistance(energy, bins, e, left, open, rnd);

    int last = 0;
    for (int i = 0; i < bins; i++) {
        float sum = 0;
        for (auto& way : energy[i].e)
            for (float x : way) sum += x;
        if (sum > 5e-10f) last = i;
    }
    const int n = std::min(e.most, int((last + 2) * per) + int(.1f / e.speed * kRate));
    std::vector<float> lanes((size_t(n) + 64) * 8, 0.f);
    detail::noise(energy, last, per, b.me, rng, n, lanes);
    for (auto& i : b.early) {  // the first bounces, at their exact time
        const int at = int(i.t / e.speed * kRate);
        if (at >= n) continue;
        const float g = lift * std::sqrt(single(i.t)) * std::min(4.f, std::exp(-shorter * i.t / 2));
        const Bands now = tone(int(i.t / kBin));
        for (int q = 0; q < kBands; q++) {
            const float k = g * std::sqrt(now[q]);
            lanes[size_t(at) * 8 + q] += i.l[q] * k;
            lanes[size_t(at) * 8 + 4 + q] += i.r[q] * k;
        }
    }
    o.ir.resize(n);
    detail::bandsToSound(lanes, e.speed, o.ir);
    return o;
}

}  // namespace gs
