// Two ears: places a sound in space.
#pragma once
#include "filters.h"

namespace gs {

struct Listener {
    Vec3 pos;
    float heading = 0, wide = 1;
};  // heading: radians, 0 = +y

// Where does a sound come from? The far ear hears it later (0.66 ms at most) and in the shadow of the head: a little less bass, much
// less treble. From behind, it loses treble on both sides.
struct Hear {
    float l[4] = {1, 1, 1, 1}, r[4] = {1, 1, 1, 1}, late = 0;
};  // strength per band (125, 500, 2000, 6000 Hz); late: delay in seconds, > 0 for the left ear
inline Hear hear(Vec3 to, const Listener& me, float width = 1) {
    Hear h;
    const float d = len(to), w = width * me.wide;
    if (d < .02f || w <= 0) return h;
    const float c = std::cos(me.heading), s = std::sin(me.heading);
    const float side = std::clamp((to.x * c - to.y * s) / d, -1.f, 1.f),
                back = std::max(0.f, -(to.x * s + to.y * c) / d) * std::min(1.f, w), a = std::fabs(side);
    h.late = std::copysign(.000255f * (std::asin(a) + a) * std::min(w, 1.2f), side);
    static const float shade[4] = {5, 8, 14, 20}, rear[4] = {0, .5f, 2, 5};
    const float amount = std::pow(a, .8f) * w;
    for (int q = 0; q < 4; q++) {
        const float g = db(-std::min(32.f, shade[q] * amount)), near_ = std::sqrt(2 / (1 + g * g)) * db(-rear[q] * back);
        h.l[q] = side > 0 ? near_ * g : near_;
        h.r[q] = side > 0 ? near_ : near_ * g;
    }
    return h;
}
struct Spat {  // places a sound in space: one sound in, two ears out
    float l[3] = {1, 1, 1}, r[3] = {1, 1, 1};
    int dl = 0, dr = 0;
    bool plain = true;
    LowPass a, b;
    void set(const Hear& h, float speed = 1) {
        l[0] = (h.l[0] + h.l[1]) / 2;
        l[1] = h.l[2];
        l[2] = h.l[3];
        r[0] = (h.r[0] + h.r[1]) / 2;
        r[1] = h.r[2];
        r[2] = h.r[3];
        const int d = int(std::lround(std::fabs(h.late) * kRate));
        dl = h.late > 0 ? d : 0;
        dr = h.late > 0 ? 0 : d;
        plain = !d;
        for (int q = 0; q < 3; q++) plain = plain && l[q] == 1 && r[q] == 1;
        a.set(1000 * speed);
        b.set(4000 * speed);
    }
    void split(float x, float& y, float& z) {
        if (plain) {
            y = z = x;
            return;
        }
        const float lo = a.run(x), m = b.run(x), mid = m - lo, hi = x - m;
        y = lo * l[0] + mid * l[1] + hi * l[2];
        z = lo * r[0] + mid * r[1] + hi * r[2];
    }
    float add(float x, int i, std::vector<float>& L, std::vector<float>& R) {
        float y, z;
        split(x, y, z);
        const int n = int(L.size());
        if (i + dl < n) L[i + dl] += y;
        if (i + dr < n) R[i + dr] += z;
        return y * y + z * z;
    }  // returns the energy
};
struct Sweep {  // a moving sound: delay and shadow glide smoothly
    float l[3], r[3], dl = 0, dr = 0;
    bool set_ = false;
    Spat aim;
    float past[2][64] = {};
    int at = 0;
    LowPass a, b;
    void to(const Hear& h, float speed) {
        aim.set(h, speed);
        if (!set_) {
            set_ = true;
            a = aim.a;
            b = aim.b;
            dl = float(aim.dl);
            dr = float(aim.dr);
            for (int q = 0; q < 3; q++) l[q] = aim.l[q], r[q] = aim.r[q];
        }
    }
    void run(float x, float& y, float& z) {
        const float lo = a.run(x), m = b.run(x), part[3] = {lo, m - lo, x - m};
        y = z = 0;
        constexpr float k = .02f;
        for (int q = 0; q < 3; q++) {
            l[q] += (aim.l[q] - l[q]) * k;
            r[q] += (aim.r[q] - r[q]) * k;
            y += part[q] * l[q];
            z += part[q] * r[q];
        }
        dl += (aim.dl - dl) * k;
        dr += (aim.dr - dr) * k;
        past[0][at & 63] = y;
        past[1][at & 63] = z;
        auto tap = [&](const float* p, float d) {
            const int i = int(d);
            const float f = d - i;
            return p[(at - i) & 63] * (1 - f) + p[(at - i - 1) & 63] * f;
        };
        y = tap(past[0], dl);
        z = tap(past[1], dr);
        at++;
    }
};

}  // namespace gs
