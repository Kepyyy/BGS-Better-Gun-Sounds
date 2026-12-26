// The distance: what hills, tree lines and buildings send back from hundreds of metres away. Outdoors only. Nothing is synthetic: every
// echo is a real gunshot tail recorded outdoors, with the delay, the side and the dullness of the surface that reflects it. About twenty
// overlapping echoes make the rumble.
#pragma once
#include <immintrin.h>
#include "engine.h"

namespace gs {

struct Horizon {  // seen around the listener; dist = 0: nothing in this direction; negative: blocked by a nearby wall
    static constexpr int kWays = 48;
    float dist[kWays] = {};
    bool leaves[kWays] = {};
    static Vec3 way(int k) {
        const float a = 2 * kPi * k / kWays;
        return {std::sin(a), std::cos(a), 0};
    }
    int seen() const {
        int n = 0;
        for (float d : dist) n += d > 0;
        return n;
    }
};

constexpr float kFarStart = .2f, kFarEnd = 6.5f;  // nothing in the first 200 ms: nearby sound belongs to the bounces

struct FarEcho {
    float t, gain, attack, hz, pitch, width;
    Vec3 dir;
    int tail;
    bool swap;
};

// seconds: time to drop by 60 dB. A visible surface always echoes at the same time from the same side; the rest changes with every shot
// (seed).
inline std::vector<FarEcho> farEchoes(const Horizon& h, Vec3 me, Vec3 from, float seconds, uint32_t seed) {
    std::vector<FarEcho> v;
    uint32_t g = (seed * 2654435761u ^ 0x9E3779B9u) | 1;
    auto rnd = [&] {
        g ^= g << 13;
        g ^= g >> 17;
        g ^= g << 5;
        return float(g & 0xffffff) / 16777216.f;
    };
    for (int k = 0; k < 8; k++) rnd();
    const float direct = len(from - me);
    auto add = [&](float t, float force, Vec3 dir, bool leaves) {
        if (t < kFarStart || t > kFarEnd - .8f) return;
        FarEcho e;
        e.t = t;
        e.dir = dir;
        e.gain = force * std::pow(10.f, -3 * (t - kFarStart) / seconds) * (.75f + .5f * rnd()) * (1 + .5f * (1 - smooth(.25f, .8f, t)));
        e.attack = .012f + .05f * smooth(.2f, 2.5f, t) + (leaves ? .03f : 0);
        e.hz = (leaves ? 4500 : 6000) / (1 + .45f * t);
        e.pitch = .88f + .2f * rnd();
        e.tail = v.size() < 2 ? 0 : 1 + int(rnd() * 97);
        e.swap = rnd() < .5f;
        e.width = .62f - .22f * smooth(.3f, 3, t);
        v.push_back(e);  // the later it is, the more it comes from everywhere
    };
    // 1. What is visible: neighbouring directions at the same distance make one surface, so one echo.
    for (int i = 0; i < Horizon::kWays;) {
        if (h.dist[i] <= 0) {
            i++;
            continue;
        }
        int j = i + 1;
        float sum = h.dist[i];
        while (j < Horizon::kWays && j - i < 6 && h.dist[j] > 0 && std::fabs(h.dist[j] - h.dist[i]) < .2f * h.dist[i]) sum += h.dist[j++];
        const float d = sum / (j - i);
        const Vec3 dir = Horizon::way((i + j - 1) / 2), p = me + dir * d;
        add((d + len(p - from) - direct) / kSound, .7f + .3f * std::sqrt(float(j - i) / 3), dir, h.leaves[i]);
        i = j;
    }
    if (v.size() > 14) {
        std::sort(v.begin(), v.end(), [](const FarEcho& a, const FarEcho& b) { return a.gain > b.gain; });
        v.resize(14);
    }
    // 2. The terrain that is not visible fills the gaps, more quietly, so that the decay stays even.
    std::sort(v.begin(), v.end(), [](const FarEcho& a, const FarEcho& b) { return a.t < b.t; });
    std::vector<float> at;
    for (auto& e : v) at.push_back(e.t);
    at.push_back(kFarEnd);
    // These echoes come from directions where nothing was seen, turning by a golden angle each time: never several in a row from the
    // same side.
    float turn = rnd();
    auto blind = [&] {
        turn += .381966f;
        const int k = int(turn * Horizon::kWays) % Horizon::kWays;
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < Horizon::kWays / 2; i++)
                for (int q : {k + i, k - i + Horizon::kWays})
                    if (const float d = h.dist[q % Horizon::kWays]; pass ? d > 0 : d == 0) return q % Horizon::kWays;
        return k;
    };
    float t = .24f + .1f * rnd();
    for (float next : at) {
        while (t < next - .1f && t < kFarEnd) {
            add(t, .6f, Horizon::way(blind()), true);
            t += (.16f + .22f * rnd()) * (1 + .16f * t);
        }
        t = std::max(t, next + .14f + .12f * rnd());
    }
    return v;
}

namespace detail {
struct Twin {  // the two-pole low-pass, for both channels at once
    __m128 a1, b0, y1 = _mm_setzero_ps(), y2 = _mm_setzero_ps();
    explicit Twin(float hz) {
        LowPass p;
        p.set(hz);
        a1 = _mm_set1_ps(p.a1);
        b0 = _mm_set1_ps(p.b0);
    }
    __m128 run(__m128 x) {
        y1 = _mm_fmadd_ps(a1, y1, _mm_mul_ps(b0, x));
        y2 = _mm_fmadd_ps(a1, y2, _mm_mul_ps(b0, y1));
        return y2;
    }
};
// Both channels of a recording, interpolated together (same formula as Sample::at)
inline __m128 both(const Sample& s, double pos) {
    const int i = int(pos);
    if (s.channels != 2 || i < 1 || i + 2 >= s.frames()) return _mm_setr_ps(s.at(pos, 0), s.at(pos, 1), 0, 0);
    const __m128 ab = _mm_loadu_ps(&s.data[size_t(i - 1) * 2]), cd = _mm_loadu_ps(&s.data[size_t(i + 1) * 2]);
    const __m128 a = ab, b = _mm_movehl_ps(ab, ab), c = cd, d = _mm_movehl_ps(cd, cd), f = _mm_set1_ps(float(pos - i));
    const auto k = [](float v) { return _mm_set1_ps(v); };
    const __m128 cube = _mm_add_ps(_mm_mul_ps(k(3), _mm_sub_ps(b, c)), _mm_sub_ps(d, a));
    const __m128 square = _mm_sub_ps(_mm_add_ps(_mm_mul_ps(k(2), a), _mm_mul_ps(k(4), c)), _mm_add_ps(_mm_mul_ps(k(5), b), d));
    const __m128 slope = _mm_add_ps(_mm_sub_ps(c, a), _mm_mul_ps(f, _mm_add_ps(square, _mm_mul_ps(f, cube))));
    return _mm_add_ps(b, _mm_mul_ps(_mm_mul_ps(k(.5f), f), slope));
}
}  // namespace detail

struct FarSound {
    const Sample* own = nullptr;                      // the tail of this weapon
    const std::vector<const Sample*>* all = nullptr;  // those of the others, so that two echoes are never the same copy
    float gain = 1;
    float quiet = 0;  // suppressor (1 = full): the echo keeps more treble and less body
    float speed = 1;
    float dark = 20000;  // low-pass for everything the sound already went through (distance, walls), in Hz
};

// Adds the distance to L and R, starting at sample shift. Returns its energy.
inline double addFar(const std::vector<FarEcho>& echoes, const FarSound& f, const Listener& me, int shift, std::vector<float>& L,
                     std::vector<float>& R) {
    const int n = int(L.size());
    const bool choice = f.all && !f.all->empty();
    const float level = f.own ? f.own->gain : choice ? (*f.all)[0]->gain : 0, step = f.speed / kRate, lift = db(5 * f.quiet) - 1;
    double energy = 0;
    for (const FarEcho& e : echoes) {
        const Sample* s = choice && (e.tail || !f.own) ? (*f.all)[e.tail % f.all->size()] : f.own;
        const int from = int(e.t / f.speed * kRate) + shift, m = std::min(n - from, int(1.25f / f.speed * kRate));
        if (!s || from < 0) continue;
        const float g = f.gain * e.gain * level;
        // point: the share that comes from the surface; the rest surrounds the listener
        const float point = .45f + .75f * e.width, around = 1 - .75f * point;
        Spat place;
        place.set(hear(e.dir * 100, me), f.speed);
        detail::Twin top(both(e.hz * (1 + .6f * f.quiet), f.dark) * f.speed), low((200 + 160 * f.quiet) * f.speed), split(1800 * f.speed);
        const double pace = double(e.pitch) * f.speed * s->rate / kRate, first = .1 * s->rate;
        const __m128 more = _mm_set1_ps(lift);
        for (int i = 0; i < m; i++) {
            const double p = first + i * pace;
            if (p >= s->frames()) break;
            const float x = i * step;
            float w = g;
            if (x < e.attack) w *= smooth(0, e.attack, x);
            if (x > .6f) w *= 1 - smooth(.6f, 1.2f, x);  // the end of the recording is only hiss, so it is not used
            __m128 v = top.run(detail::both(*s, p));
            v = _mm_sub_ps(v, low.run(v));
            v = _mm_mul_ps(_mm_fmadd_ps(_mm_sub_ps(v, split.run(v)), more, v), _mm_set1_ps(w));
            float l = _mm_cvtss_f32(v), r = _mm_cvtss_f32(_mm_movehdup_ps(v));
            if (e.swap) std::swap(l, r);
            energy += place.add((l + r) * .67f * point, from + i, L, R);
            L[from + i] += l * around;
            R[from + i] += r * around;
            energy += (l * l + r * r) * around * around;
        }
    }
    return energy;
}

}  // namespace gs
