// The bullet: path, shock wave (the crack), impacts and ricochets. Its sound is in bullet_sound.h.
// No recordings: everything is computed. Works with any world, like bounces.h.
#pragma once
#include "bounces.h"

namespace gs {

// v: muzzle speed, m/s; k: slowdown per metre; d, l: diameter and length, m; pen: penetrating power
struct Ballistics {
    float v = 900, k = .0011f, d = .0057f, l = .023f, mass = .004f, pen = 1.5f;
    int pellets = 1;
    float spread = .2f;
};  // spread: degrees

struct Leg {  // a straight piece of the path, with speed v * exp(-k x)
    Vec3 a, dir;
    float len, v, k, t;
    bool tumble;  // t: start time; tumble: deformed bullet that spins
    Vec3 at(float x) const { return a + dir * x; }
    float speed(float x) const { return v * std::exp(-k * x); }
    float time(float x) const { return t + std::expm1(k * x) / (k * v); }
    float reached(float u) const { return std::log1p(k * v * std::max(0.f, u - t)) / k; }
};
struct Strike {
    Vec3 p, n;
    Material m;
    float v, t, graze;
    bool out, skip;
};  // graze: grazing angle, degrees; out: leaves the wall; skip: ricochet
struct Flight {
    std::vector<Leg> legs;
    std::vector<Strike> strikes;
    int shot = 0, pellet = 0;
};

// Resistance per metre of thickness, and angle below which the bullet ricochets
struct Armour {
    float resist, skip;
};
inline const Armour& armour(Material m) {
    static const Armour t[kMaterials] = {{40, 14}, {6, 0}, {12, 5}, {40, 20}, {3, 0}, {.25f, 0}, {60, 14}, {60, 6}};
    return t[m];
}

template <class Cast>
Flight fly(Cast cast, Vec3 from, Vec3 dir, const Ballistics& b) {
    Flight f;
    Vec3 p = from, d = dir * (1 / len(dir));
    float v = b.v, k = b.k, t = 0, left = 240;
    bool tumble = false;
    for (int j = 0; j < 7 && left > .5f && v > 60; j++) {
        RayHit h = cast(p, d, left);
        Leg g{p, d, h.hit ? h.dist : left, v, k, t, tumble};
        f.legs.push_back(g);
        if (!h.hit) break;
        left -= g.len;
        t = g.time(g.len);
        v = g.speed(g.len);
        const Vec3 n = dot(h.normal, d) > 0 ? h.normal * -1 : h.normal, at = g.at(g.len);
        const float graze = std::asin(clamp01(-dot(n, d))) * 180 / kPi;
        const Armour& a = armour(h.mat);
        f.strikes.push_back({at, n, h.mat, v, t, graze, false, false});
        if (!tumble && graze < a.skip) {  // grazes something hard: it bounces off, deformed
            Vec3 along = d + n * -dot(d, n);
            along = along * (1 / std::max(1e-4f, len(along)));
            d = along + n * std::tan((graze * .6f + 1.5f) * kPi / 180);
            d = d * (1 / len(d));
            f.strikes.back().skip = true;
            v *= .62f;
            k = .006f;
            tumble = true;
            p = at + n * .02f;
            continue;
        }
        float thick = -1;
        for (float L : {.12f, .3f, .6f, 1.f, 2.f, 4.f, 8.f}) {
            RayHit r = cast(at + d * L, d * -1, L);
            if (r.hit && r.dist < L - .001f) {
                thick = L - r.dist;
                break;
            }
        }
        if (thick < 0) break;
        const float keep = std::exp(-a.resist * thick / b.pen);
        if (v * keep < 110) break;
        v *= keep;
        if (h.mat != Glass && h.mat != Vegetation) k = std::max(k, b.k * 2);
        p = at + d * (thick + .01f);
        left -= thick;
        f.strikes.push_back({p, d, h.mat, v, t, graze, true, false});
    }
    return f;
}

// The crack: a bullet faster than sound drags a cone behind it. The cone reaches the ear at a precise moment and seems to come from the
// point of the path where it left, not from the shooter. If there is no such point, there is no crack.
struct Crack {
    Vec3 from, toward;
    float t, path, miss, mach, gain, cutoff;
    int order;
    Path way;
};  // toward: where it seems to come from

inline bool shockPoint(const Leg& g, Vec3 ear, float& x) {
    auto T = [&](float u) { return double(g.time(u)) + double(len(ear - g.at(u))) / kSound; };
    double lo = 0, hi = g.len;
    for (int i = 0; i < 70; i++) {
        double a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
        if (T(float(a)) < T(float(b)))
            hi = b;
        else
            lo = a;
    }
    x = float((lo + hi) / 2);
    return x > .05f && x < g.len - .05f && g.speed(x) > kSound * 1.003f;
}
inline float missOf(const Leg& g, Vec3 ear) {
    Vec3 u = ear - g.a;
    return std::max(.2f, len(u - g.dir * dot(u, g.dir)));
}

template <class Cast, class Route>
std::vector<Crack> cracks(Cast cast, Route route, const Flight& f, const std::vector<Plane>& planes, Vec3 me, bool mirrored) {
    std::vector<Crack> v;
    float x;
    for (auto& g : f.legs) {
        if (g.tumble || g.v < kSound) continue;
        if (shockPoint(g, me, x)) {
            Vec3 e = g.at(x);
            v.push_back({e, e - me, g.time(x), len(e - me), missOf(g, me), g.speed(x) / kSound, 1, 20000, 0, route(me, e)});
        }
        if (!mirrored) continue;
        auto wall = [&](Vec3 n, float d, Material m) {  // the same cone reflected by a wall: the ear seen in a mirror
            const Vec3 ear = me - n * (2 * d);
            if (!shockPoint(g, ear, x)) return;
            const Vec3 e = g.at(x), to = ear - e;
            const float full = len(to);
            if (full < .1f || full > kMaxRay) return;
            const Vec3 dir = to * (1 / full);
            const float c = -dot(n, dir);
            if (c < .02f) return;
            const float s = (dot(e - me, n) + d) / c;
            if (s <= .02f || s >= full) return;  // the wall must be between the two
            RayHit h = cast(e, dir, full);
            if (!h.hit || std::fabs(h.dist - s) > .2f) return;
            const Vec3 q = e + dir * s + n * .02f, back = me - q;
            const float l = len(back);
            if (l > .1f && cast(q, back * (1 / l), l - .05f).hit) return;
            const Surface& u = surface(m);
            const float gain = std::sqrt((1 - u.absorb[2]) * (1 - u.scatter * c));
            v.push_back({e, q - me, g.time(x), full, missOf(g, ear), g.speed(x) / kSound, gain, info(m).cutoff, 1, {}});
        };
        for (auto& p : planes) wall(p.n, p.d, p.mat);
        RayHit down = cast(me, {0, 0, -1}, 4);
        if (down.hit) wall({0, 0, 1}, down.dist, down.mat);
    }
    return v;
}

// Whitham N-wave: pressure (Pa) and duration (s) at distance r from the path
struct NWave {
    float pressure, length;
};
inline NWave nwave(const Ballistics& b, float mach, float r) {
    const float m = std::max(.004f, mach * mach - 1);
    return {.53f * 101325 * std::pow(m, .125f) * b.d / (std::pow(b.l, .25f) * std::pow(r, .75f)),
            1.82f * mach * b.d / (kSound * std::pow(m, .375f)) * std::pow(r / b.l, .25f)};
}

struct BulletField {  // everything the bullets of a shot make audible here
    Ballistics gun;
    std::vector<Flight> flights;
    std::vector<std::vector<Crack>> shocks;
    std::vector<Path> passes;
    Bounces shockRoom, airRoom;
    bool hasShock = false, hasAir = false;
    float airDist = 1;  // airRoom: the surroundings heard from the passing bullet
};

template <class Cast, class Route>
BulletField bulletField(Cast cast, Route route, const Ballistics& gun, const std::vector<Plane>& planes, const Listener& me, Vec3 muzzle,
                        Vec3 dir, int shots, uint32_t seed) {
    BulletField f;
    f.gun = gun;
    uint32_t rng = seed * 48271u + 11;
    auto rnd = [&] {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return float(rng & 0xffffff) / 8388608.f - 1;
    };
    dir = dir * (1 / len(dir));
    Vec3 side{-dir.y, dir.x, 0};
    side = side * (1 / std::max(1e-3f, len(side)));
    const Vec3 up{side.y * dir.z - side.z * dir.y, side.z * dir.x - side.x * dir.z, side.x * dir.y - side.y * dir.x};
    for (int s = 0; s < shots; s++)
        for (int p = 0; p < gun.pellets; p++) {
            const float open = s || p ? std::tan(gun.spread * kPi / 180) : 0;  // the first bullet goes exactly where it is aimed
            Flight a = fly(cast, muzzle, dir + side * (open * rnd()) - up * (open * rnd()), gun);
            a.shot = s;
            a.pellet = p;
            f.shocks.push_back(cracks(cast, route, a, planes, me.pos, p == 0));
            // the air noise is only audible close to the path: one test, at the closest point
            Path near_;
            float best = 1e9f;
            for (auto& g : a.legs) {
                float x = std::clamp(dot(me.pos - g.a, g.dir), 0.f, g.len), r = len(g.at(x) - me.pos);
                if (r < best) {
                    best = r;
                    if (p < 3 && r > .3f && r < 60) near_ = route(me.pos, g.at(x));
                }
            }
            f.passes.push_back(near_);
            f.flights.push_back(std::move(a));
        }
    for (auto& c : f.shocks[0])
        if (!f.hasShock) {
            f.hasShock = true;
            f.shockRoom = trace(cast, c.from, me, 192);
        }
    for (auto& a : f.flights)
        for (auto& g : a.legs)
            if (!f.hasAir) {
                const float x = std::clamp(dot(me.pos - g.a, g.dir), 0.f, g.len);
                const Vec3 q = g.at(x);
                if (!g.tumble && missOf(g, me.pos) < 9) {
                    f.hasAir = true;
                    f.airDist = len(q - me.pos);
                    f.airRoom = trace(cast, q, me, 192);
                }
            }
    return f;
}

// In the game: a bullet whose line is already known, from the muzzle to the wall that stops it. No impact or ricochet, the game handles
// those.
template <class Cast, class Route>
BulletField passBy(Cast cast, Route route, const Ballistics& gun, const std::vector<Plane>& planes, const Listener& me, Vec3 muzzle,
                   Vec3 dir, float reach) {
    BulletField f;
    f.gun = gun;
    f.gun.pellets = 1;
    Flight a;
    a.legs.push_back({muzzle, dir, reach, gun.v, gun.k, 0, false});
    const Leg& g = a.legs[0];
    f.shocks.push_back(cracks(cast, route, a, planes, me.pos, true));
    if (auto& c = f.shocks[0]; !c.empty() && c[0].order == 0 && c[0].way.reach() < .5f)
        for (auto& k : c) k.way = c[0].way;  // behind a wall: so are its reflections

    const Vec3 q = g.at(std::clamp(dot(me.pos - g.a, g.dir), 0.f, g.len));
    const float r = len(q - me.pos);
    f.passes.push_back(r > .3f && r < 9 ? route(me.pos, q) : Path{});
    if (!f.shocks[0].empty()) {
        f.hasShock = true;
        f.shockRoom = trace(cast, f.shocks[0][0].from, me, 192);
    }
    if (missOf(g, me.pos) < 9) {
        f.hasAir = true;
        f.airDist = r;
        f.airRoom = trace(cast, q, me, 192);
    }
    f.flights.push_back(std::move(a));
    return f;
}

inline float bulletSeconds(const BulletField& f, const Settings& s, Vec3 me) {  // length of sound needed after the shot
    float t = 0;
    for (auto& a : f.shocks)
        for (auto& c : a)
            if (s.crack > 0) t = std::max(t, c.t + c.path / kSound + 1.2f + std::min(2.5f, f.shockRoom.rt60));
    if (s.whizz > 0)
        for (auto& a : f.flights)
            for (auto& g : a.legs)
                if (!g.tumble && missOf(g, me) < 9) {
                    const float x = std::clamp(dot(me - g.a, g.dir), 0.f, g.len);
                    t = std::max(t, std::min(g.time(x) + len(g.at(x) - me) / kSound, g.t + len(g.a - me) / kSound + 2.6f) + .7f +
                                        std::min(2.f, f.airRoom.rt60));
                }
    return t;
}

}  // namespace gs
