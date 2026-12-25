#pragma once
#include "balle.h"
#include "reponse.h"

namespace gs {

struct Through {
    float seen, low, high, wall;
    LowPass edge, thick;
    explicit Through(const Path& p) {
        seen = clamp01(p.visible);
        const float around = p.reach() - seen;
        low = aroundEdge(p.detour, 250) * around;
        high = aroundEdge(p.detour, 2500) * around;
        const Muffle m = throughWall(p.mass, 1);
        wall = .8f * m.gain * (1 - p.reach());
        edge.set(900);
        thick.set(m.hz);
    }
    float run(float x) {
        const float lo = edge.run(x);
        return x * seen + lo * low + (x - lo) * high + thick.run(x) * wall;
    }
};

struct BulletEnergy {
    float shock = 0;
};
enum class Layers { All, Direct, Room };

inline float kShockRoom = 2.7f, kShockFar = 2.5f, kPush = 1.5f, kRoar = 4.6f, kGrip = 2.4f;

class BulletSound {
    const Settings& s;
    const Listener& me;
    const BulletField& f;
    const std::vector<int>& starts;
    const float speed, step, many;
    const bool direct, room;
    uint32_t rng;
    std::vector<float>&L, &R;
    const int n;
    struct Dry {
        std::vector<float> v;
        size_t end = 0;
        void add(int i, float x) {
            if (i < 0 || i >= int(v.size())) return;
            v[i] += x;
            end = std::max(end, size_t(i) + 1);
        }
    } shock, air;

    float rnd() {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return float(rng & 0xffffff) / 8388608.f - 1;
    }
    int frames(float t) const { return int(t / speed * kRate); }

    struct Hiss {
        LowPass a, b, floor;
        Hiss(float top, float low) {
            a.set(top);
            b.set(top);
            floor.set(low);
        }
        float run(float x) {
            const float y = b.run(a.run(x));
            return y - floor.run(y);
        }
    };
    static float rise(float x, float over) { return x < over ? smooth(0, over, x) : 1.f; }

    void crack(const Flight& flight, const Crack& c) {
        const NWave wave = nwave(f.gun, c.mach, c.miss);
        const float amp = s.crack * 1.5f * std::pow(wave.pressure / 978, .6f) * c.gain * many * smooth(1, 1.06f, c.mach) *
                          std::pow(std::max(1.f, c.miss / 2.5f), -.35f);
        const float unit = std::pow(c.miss, .45f), heavy = s.heft * std::clamp(std::pow(f.gun.d / .0057f, .5f), .8f, 1.5f);
        const float t1 = .0010f * (1 + .12f * rnd()), t2 = .0034f * (1 + .12f * rnd());
        const int born = starts[flight.shot] + frames(c.t), at = starts[flight.shot] + frames(c.t + c.path / kSound), most = frames(.7f);
        LowPass far_, low, low2, body, soft, split;
        far_.set(std::min({c.cutoff * 2.2f, 22000.f / (1 + c.path / 150), 10000.f}));
        low.set(4200 * speed);
        low2.set(4200 * speed);
        body.set(5000 * speed);
        soft.set(5000 * speed);
        split.set(3500 * speed);
        Hiss middle(1500 * speed, 230 * speed), snap(9500 * speed, 3200 * speed), deep(1100 * speed, 130 * speed),
            grip(4200 * speed, 1000 * speed);
        Through way(c.way), wayToRoom(c.way);
        Spat place;
        place.set(hear(c.toward, me), speed);
        const auto sum = [&](float u) {
            u = std::clamp(u, 0.f, wave.length);
            return u - u * u / wave.length;
        };
        const float shine = db(s.edge) - 1, back = s.edge > 0 ? db(-s.edge * .3f) : 1.f;
        Fade f8(.008f, step), f3(.0032f, step), f2(.0024f, step), f18(.018f, step), f100(.10f, step), f16(.016f, step), f55(.055f, step),
            f9(.009f, step), f35(.035f, step);
        for (int j = 0; j < most; j++) {
            const float x = j * step;
            if (x > .03f && amp * (.018f * f100.v + .10f * f18.v + 1.4f * heavy * f55.v) < 1e-4f) break;
            float z = rnd();
            z -= low.run(z);
            z -= low2.run(z);
            float v = (sum(x + step) - sum(x)) / step;
            v += .8f * (v - body.run(v));
            const float whip = middle.run(rnd()) * .95f * f8.next(), slap = snap.run(rnd()) * 1.5f * f3.next();
            const float sizzle = z * (1.75f * f2.next() + .13f * f18.next() + .016f * f100.next());
            v = .74f * amp * (.62f * v + (whip + slap) * rise(x, .0002f) + sizzle * rise(x, .00015f));
            if (heavy > 0 && x < .45f) {
                const float roar = deep.run(rnd()) * kRoar * (f16.next() + .28f * f55.next()) * rise(x, .0012f);
                const float grit = grip.run(rnd()) * kGrip * (f9.next() + .2f * f35.next()) * rise(x, .0005f);
                const float late = std::max(0.f, x - .0006f), a = late / t1, b = late / t2;
                const float push = x > .06f ? 0.f : a * std::exp(1 - a) - t1 / t2 * b * std::exp(1 - b);
                v += amp * heavy * (kPush * push + roar + grit);
            }
            if (s.edge != 0) v = (v + shine * (v - split.run(v))) * back;
            if (room && c.order == 0) shock.add(born + j, soft.run(wayToRoom.run(v)) * unit);
            if (direct && at + j < n) out.shock += place.add(way.run(far_.run(v)), at + j, L, R);
        }
    }

    void whoosh(const Flight& flight, const Leg& g, float x0, const Path& path, bool cracked) {
        const float x = cracked ? x0 : std::clamp(dot(me.pos - g.a, g.dir), x0, g.len), v = g.speed(x);
        const float r = cracked ? missOf(g, me.pos) : len(g.at(x) - me.pos), lead = cracked ? .045f : .25f;
        const float before = cracked ? .018f : .032f + .004f * r, after = .034f + .005f * r;
        const float fast = std::sqrt(v / 340), peak = (cracked ? .085f : .10f) * std::pow(std::min(v, 440.f) / 340, 2.f) *
                                                      std::sqrt(f.gun.d / .009f) / std::sqrt(r * r + .5f);
        const float top = g.time(x) + len(g.at(x) - me.pos) / kSound + (cracked ? lead : 0.f), from = std::max(0.f, top - lead) - top;
        const Vec3 nearest = g.at(std::clamp(dot(me.pos - g.a, g.dir), 0.f, g.len)) - me.pos;
        const int base = starts[flight.shot] + frames(std::max(0.f, top - lead)), back = frames(f.airDist / kSound), most = frames(.9f);
        Through way(path);
        LowPass a1, a2, b, c1, c2;
        c1.set(4500 * speed);
        c2.set(12000 * speed);
        Sweep place;
        for (int j = 0; base + j < n && j < most; j++) {
            const float t = from + j * step, u = t / (t < 0 ? before : after), e = 1 / (1 + u * u), z = rnd();
            const float in = smooth(0, std::min(.1f, -from * .7f) + .002f, j * step);
            if (j % 32 == 0) {
                const float hz = (t < 0 ? 500 + 2300 * e : 330 + 2470 * std::pow(e, .8f)) * 1.5f * speed * fast;
                a1.set(hz);
                a2.set(hz * 1.3f);
                b.set(hz * .28f);
                place.to(hear(nearest + g.dir * (u * (r + .6f) * 1.1f), me), speed);
            }
            float y = a2.run(a1.run(z));
            y -= b.run(y);
            float h = c2.run(z);
            h -= c1.run(h);
            y = (y * 2.6f + h * .30f * e * e) * peak * e * std::sqrt(e) * in * (1 - smooth(.4f, .6f, t)) * s.whizz * many * 1.4f;
            if (room) air.add(base + j - back, y * .5f);
            if (!direct) continue;
            float l, r_;
            place.run(way.run(y), l, r_);
            L[base + j] += l;
            R[base + j] += r_;
            out.shock += l * l + r_ * r_;
        }
    }

    void answer(const Bounces& b, const Dry& dry, float dist, float& energy, float more = 1, float far_ = 0) {
        if (!dry.end) return;
        Echoing e;
        e.amount = s.reverb * more;
        e.dist = dist;
        e.length = s.length;
        e.far_ = far_;
        e.farDelay = dist / kSound;
        e.speed = speed;
        e.blend = s.blend > 0;
        e.wear = s.wear;
        e.seed = 9;
        e.most = n;
        Stereo y = std::move(response(b, e).ir);
        convolve(dry.v, dry.end, y);
        for (int i = 0; i < std::min(n, int(y.size())); i++) {
            L[i] += y.l[i];
            R[i] += y.r[i];
            energy += y.l[i] * y.l[i] + y.r[i] * y.r[i];
        }
    }

public:
    BulletEnergy out;

    BulletSound(const Settings& s, const Listener& me, const BulletField& f, const std::vector<int>& starts, float speed, uint32_t seed,
                std::vector<float>& L, std::vector<float>& R, Layers want)
        : s(s),
          me(me),
          f(f),
          starts(starts),
          speed(speed),
          step(speed / kRate),
          many(1 / std::sqrt(float(f.gun.pellets))),
          direct(want != Layers::Room),
          room(want != Layers::Direct && s.reverb > 0),
          rng(seed * 69621u + 5),
          L(L),
          R(R),
          n(int(L.size())) {
        if (room)
            for (Dry* d : {&shock, &air}) d->v.assign(n, 0.f);
    }

    void run() {
        const size_t shots = f.flights.size();
        if (s.crack > 0)
            for (size_t i = 0; i < shots; i++)
                for (auto& c : f.shocks[i]) crack(f.flights[i], c);
        if (s.whizz > 0)
            for (size_t i = 0; i < shots; i++)
                for (auto& g : f.flights[i].legs) {
                    if (f.flights[i].pellet >= 3 || g.tumble || missOf(g, me.pos) > 9) continue;
                    float x0 = 0;
                    const bool cracked = g.v > kSound && shockPoint(g, me.pos, x0);
                    if (g.v > kSound && !cracked) {
                        x0 = std::log(g.v / (kSound * .985f)) / g.k;
                        if (x0 > g.len - .5f) continue;
                    }
                    whoosh(f.flights[i], g, x0, f.passes[i], cracked);
                }
        if (f.hasShock) answer(f.shockRoom, shock, f.shocks[0][0].path, out.shock, kShockRoom, kShockFar * std::sqrt(s.tail));
        if (f.hasAir) answer(f.airRoom, air, f.airDist, out.shock);
    }
};

inline BulletEnergy addBullets(const Settings& s, const Listener& me, const BulletField& f, const std::vector<int>& starts, float speed,
                               uint32_t seed, std::vector<float>& L, std::vector<float>& R, Layers want = Layers::All) {
    BulletSound b(s, me, f, starts, speed, seed, L, R, want);
    b.run();
    return b.out;
}

}
