#pragma once
#include "base.h"

namespace gs {

struct Path {
    float visible = 1;
    float mass = -1;
    float detour = 0;
    float reach() const {
        float share = detour < 0 ? 0 : 1 - smooth(1.f, 6.f, detour);
        return visible + (1 - visible) * share;
    }
};

template <class Cast>
Path findPath(Cast cast, Vec3 me, Vec3 src) {
    Path p;
    const Vec3 d = src - me;
    const float l = len(d);
    if (l < .6f) return p;
    const Vec3 dir = d * (1 / l), side{-dir.y, dir.x, 0}, up{0, 0, 1};
    int seen = 0;
    for (int i = -1; i <= 1; i++)
        for (int j = -1; j <= 1; j++) seen += cast(me, src + side * (i * .6f) + up * (j * .5f)) < 0;
    p.visible = seen / 9.f;
    const float a = cast(me, src), b = cast(src, me);
    if (a < 0 || b < 0) return p;
    const Vec3 front = me + dir * std::max(0.f, a - .1f), back = src - dir * std::max(0.f, b - .1f);
    p.detour = -1;
    auto attempt = [&](Vec3 off) {
        const Vec3 A = front + off, B = back + off;
        if (cast(me, A) >= 0 || cast(A, B) >= 0 || cast(B, src) >= 0) return false;
        const float extra = len(A - me) + len(B - A) + len(src - B) - l;
        if (p.detour < 0 || extra < p.detour) p.detour = extra;
        return true;
    };
    for (float h : {.3f, .6f, 1.f, 1.5f, 2.5f, 4.f, 7.f})
        if (attempt(up * h)) break;
    for (float s : {.5f, 1.f, 1.7f, 2.6f, 4.f, 6.f})
        if (attempt(side * s)) break;
    for (float s : {.5f, 1.f, 1.7f, 2.6f, 4.f, 6.f})
        if (attempt(side * -s)) break;
    return p;
}

inline float weigh(Material m, float thick) {
    static const struct {
        float least, most, density;
    } t[kMaterials] = {{.12f, 1.5f, 2300},   {.08f, .4f, 250}, {.03f, .3f, 500},  {.002f, .004f, 7800},
                       {.006f, .012f, 2500}, {.3f, 6, 3},      {.2f, 1.5f, 1900}, {.2f, 1.5f, 1600}};
    return std::clamp(thick, t[m].least, t[m].most) * t[m].density;
}
template <class Cast>
float massBetween(Cast cast, Vec3 a, Vec3 b) {
    const float l = len(b - a);
    if (l < .1f) return 0;
    const Vec3 d = (b - a) * (1 / l);
    constexpr int kMost = 5;
    struct Face {
        float at;
        Material m;
    };
    auto faces = [&](Vec3 o, Vec3 w, Face* f) {
        int n = 0;
        for (float gone = 0; n < kMost && gone < l - .05f;) {
            const RayHit h = cast(o + w * gone, w, l - gone - .02f);
            if (!h.hit) break;
            gone += h.dist;
            f[n++] = {gone, h.mat};
            gone += .03f;
        }
        return n;
    };
    Face in[kMost], out[kMost];
    const int n = faces(a, d, in), k = faces(b, d * -1, out);
    float mass = 0;
    if (!n)
        for (int i = 0; i < k; i++) mass += weigh(out[i].m, 0);
    for (int i = 0; i < n; i++) {
        float end = -1;
        for (int q = 0; q < k; q++) {
            const float x = l - out[q].at;
            if (x > in[i].at - .02f && (end < 0 || x < end)) end = x;
        }
        if (i + 1 < n && end > in[i + 1].at) end = -1;
        mass += weigh(in[i].m, end < 0 ? 0 : end - in[i].at);
    }
    return std::min(mass, 5000.f);
}
inline float aroundEdge(float detour, float hz) {
    const float fresnel = 2 * std::max(0.f, detour) * hz / kSound;
    return 1 / std::sqrt(std::min(150.f, (3 + 20 * fresnel) / 2));
}
struct Muffle {
    float hz, gain;
};
inline Muffle throughWall(float mass, float strength) {
    const float m = (mass < 0 ? 500 : mass) * strength * strength;
    return {std::clamp(20000 / (1 + std::sqrt(m / .3f)), 110.f, 20000.f), db(-1.6f * std::log2(1 + m / 15))};
}
inline float throughAir(float metres, float strength) {
    return std::clamp(20000.f / (1 + strength * std::pow(std::max(0.f, metres) / 42, 1.25f)), 250.f, 20000.f);
}
inline float worn(float metres, float walls, float strength) {
    return std::clamp(20000 / (1 + strength * (2 * std::pow(std::max(0.f, metres) / 42, 1.25f) + walls)), 250.f, 20000.f);
}
inline float passed(float hz, float cut) {
    if (cut >= 19000) return 1;
    const float x = 1 + hz * hz / (cut * cut);
    return 1 / (x * x);
}
inline float both(float a, float b) {
    return a >= 19000 ? b : b >= 19000 ? a : 1 / std::sqrt(1 / (a * a) + 1 / (b * b));
}

}
