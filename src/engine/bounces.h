// Bounces: follows the sound from wall to wall, from the shooter to the ear. Works with any world: cast(origin, direction, range) ->
// RayHit.
#pragma once
#include "muzzle.h"
#include "engine.h"

namespace gs {

constexpr int kBands = 4;  // < 250, 250-1000, 1000-4000, > 4000 Hz
constexpr float kBin = .002f;
constexpr int kBins = 2000;  // 4 s
using Bands = std::array<float, kBands>;
constexpr Bands kAirLoss = {.0001f, .0006f, .003f, .014f};  // energy absorbed by the air, per metre

struct Surface {
    Bands absorb;
    float scatter;
};  // scatter: share reflected in every direction
inline const Surface& surface(Material m) {
    static const Surface t[kMaterials] = {{{.04f, .05f, .07f, .11f}, .35f},   // concrete
                                          {{.22f, .20f, .20f, .24f}, .35f},   // plaster, with what hangs on it
                                          {{.18f, .15f, .13f, .18f}, .45f},   // wood
                                          {{.07f, .07f, .09f, .14f}, .40f},   // metal
                                          {{.22f, .10f, .06f, .07f}, .15f},   // glass
                                          {{.30f, .50f, .70f, .85f}, .95f},   // vegetation
                                          {{.04f, .05f, .08f, .14f}, .40f},   // hard ground
                                          {{.15f, .35f, .55f, .70f}, .85f}};  // grass
    return t[m];
}

struct Impulse {
    float t;
    Bands l, r;
    bool floor = false;
};  // first bounces, one by one
struct Bounces {
    std::vector<Impulse> early;
    struct Ways {
        float e[8][kBands] = {};
    };  // eight directions around the listener, 45 degrees each; 0 = +y, then towards +x
    std::vector<Ways> ways;
    std::vector<float> squares;  // sum of squares: tells whether a slice depends on a few lucky paths or on many
    struct Walls {
        float energy = 0, count = 0;
        float mean() const { return energy > 0 ? count / energy : 0; }
    };
    std::vector<Walls> walls;               // average number of walls hit by what arrives at this moment
    Listener me;                            // afterwards: energy per 2 ms slice and per direction
    Bands horizon{};                        // energy sent towards the horizon
    float level = 0, rt60 = 0, escape = 0;  // amplitude relative to the direct sound at 1 m; length; share lost in the sky
    int casts = 0;
    float open() const { return clamp01((2 * escape - .04f) / .92f); }  // 0: closed, 1: open sky
    std::vector<std::vector<Vec3>> shown;                               // a few paths, for display
    std::vector<bool> shownOut;
};

template <class Cast>
Bounces trace(Cast cast, Vec3 src, const Listener& me, int paths = 384, int maxBounces = 16, float clutter = .10f, int show = 0,
              float ground = .05f, const Muzzle& muzzle = {}) {  // ground: share of the ground kept outdoors
    Bounces o;
    o.me = me;
    o.ways.assign(kBins, {});
    o.squares.assign(kBins, 0.f);
    o.walls.assign(kBins, {});
    const auto touched = [&](int bin, float mid, int walls) {
        o.walls[bin].energy += mid;
        o.walls[bin].count += mid * float(walls);
    };
    std::vector<float> groundSquares(150, 0.f);
    std::vector<Bounces::Ways> ground_(150);  // ground_: what the ground alone reflects
    uint32_t rng = 0x9E3779B9u;
    auto rnd = [&] {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return float(rng & 0xffffff) / 16777216.f;
    };
    auto add = [&](float t, const Bands& e, Vec3 from, bool floor, int walls) {
        if (t < .08f) {
            const Hear h = hear(from, me);
            Impulse i{t, {}, {}, floor};
            float s = rnd() < .5f ? -1.f : 1.f;
            for (int k = 0; k < kBands; k++) {
                float a = s * std::sqrt(e[k]);
                i.l[k] = a * h.l[k];
                i.r[k] = a * h.r[k];
            }
            if (std::fabs(h.late) < 1e-5f)
                o.early.push_back(i);
            else {
                o.early.push_back({t + std::max(0.f, h.late), i.l, {}, floor});
                o.early.push_back({t + std::max(0.f, -h.late), {}, i.r, floor});
            }
        }
        int b = int(t / kBin);
        if (b < 0 || b >= kBins) return;
        touched(b, e[1] + e[2], walls);
        const bool apart = floor && b < int(ground_.size());
        auto& to = apart ? ground_[b] : o.ways[b];
        (apart ? groundSquares[b] : o.squares[b]) += (e[1] + e[2]) * (e[1] + e[2]);
        const float flat = std::sqrt(from.x * from.x + from.y * from.y), h = flat / std::max(1e-4f, len(from));
        float p = std::atan2(from.x, from.y) * (4 / kPi);
        if (p < 0) p += 8;
        const int w = int(p) & 7;
        const float f = p - std::floor(p);
        for (int k = 0; k < kBands; k++) {
            to.e[w][k] += e[k] * h * (1 - f);
            to.e[(w + 1) & 7][k] += e[k] * h * f;
        }
        if (h < .98f)
            for (int d = 0; d < 8; d++)
                for (int k = 0; k < kBands; k++) to.e[d][k] += e[k] * (1 - h) / 8;  // from above or below: everywhere
    };
    struct Rest {
        Bands e, loss;
        float dist, step, gain;
    };
    std::vector<Rest> rest;
    int segments = 0, escapes = 0;
    for (int i = 0; i < paths; i++) {
        float z = 1 - 2 * (i + .5f) / paths, q = std::sqrt(1 - z * z), a = i * 2.39996323f;
        Vec3 dir{q * std::cos(a), q * std::sin(a), z}, pos = src;
        Bands e, sent;  // sent: what the barrel sends that way
        for (int k = 0; k < kBands; k++) {
            sent[k] = muzzle.gain(dir, k) * muzzle.gain(dir, k);
            e[k] = 1.f / paths * sent[k];
        }
        float dist = 0, gains = 0;
        int b = 0;
        bool floor = true;
        const bool keep = show && i % std::max(1, paths / show) == 0;
        bool out = false;
        std::vector<Vec3> line;
        if (keep) line.push_back(pos);
        for (; b < maxBounces; b++) {
            RayHit h = cast(pos, dir, kMaxRay);
            o.casts++;
            segments++;
            if (!h.hit) {
                escapes++;
                out = true;
                if (b == 0) o.escape += 1.f / paths;
                if (dir.z > -.05f && dir.z < .4f)
                    for (int k = 0; k < kBands; k++) o.horizon[k] += e[k];
                if (keep) line.push_back(pos + dir * 60);
                break;
            }
            Vec3 n = dot(h.normal, dir) > 0 ? h.normal * -1 : h.normal;
            const Surface& s = surface(h.mat);
            dist += h.dist;
            pos = pos + dir * h.dist + n * .02f;
            if (keep) line.push_back(pos);
            floor = floor && n.z > .7f;
            float best = 0;
            for (int k = 0; k < kBands; k++) {
                e[k] *= (1 - std::min(.95f, s.absorb[k] + clutter)) * std::exp(-kAirLoss[k] * h.dist);
                best = std::max(best, e[k]);
            }
            if (best * paths < 1e-7f) {
                out = true;
                break;
            }
            // What this point of the wall sends to the ear. The sharp reflection of the first bounce is handled separately.
            Vec3 to = me.pos - pos;
            float r = std::max(.05f, len(to)), c = dot(n, to) / r;
            if (c > 0) {
                bool clear = !cast(pos, to * (1 / r), r - .02f).hit;
                o.casts++;
                if (clear) {
                    float g = 4 * c / std::max(1.f, r * r) * (b ? 1.f : s.scatter);
                    gains += g;
                    Bands x;
                    for (int k = 0; k < kBands; k++) x[k] = e[k] * g * std::exp(-kAirLoss[k] * r);
                    add((dist + r) / kSound, x, pos - me.pos, floor, b + 1);
                }
            }
            if (rnd() < s.scatter) {  // diffuse bounce
                float u = 2 * kPi * rnd(), v = rnd(), w = std::sqrt(v);
                Vec3 t = std::fabs(n.z) < .9f ? Vec3{-n.y, n.x, 0} : Vec3{1, 0, 0};
                t = t * (1 / len(t));
                Vec3 bt{n.y * t.z - n.z * t.y, n.z * t.x - n.x * t.z, n.x * t.y - n.y * t.x};
                dir = t * (w * std::cos(u)) + bt * (w * std::sin(u)) + n * std::sqrt(1 - v);
            } else
                dir = dir - n * (2 * dot(dir, n));  // mirror bounce
        }
        if (keep) {
            o.shown.push_back(line);
            o.shownOut.push_back(out && line.size() > 1);
        }
        if (!out && b == maxBounces) {
            Rest x;
            x.e = e;
            x.dist = dist;
            x.step = dist / b;
            x.gain = gains / b;
            for (int k = 0; k < kBands; k++) x.loss[k] = std::pow(std::max(1e-9f, e[k] * paths / sent[k]), 1.f / b);
            rest.push_back(x);
        }
    }
    // Paths that are still alive: extended with their own average, without more rays.
    const float stay = 1 - float(escapes) / std::max(1, segments);
    for (auto& x : rest)
        for (int j = 0; j < 400; j++) {
            float best = 0;
            for (int k = 0; k < kBands; k++) {
                x.e[k] *= x.loss[k] * stay;
                best = std::max(best, x.e[k]);
            }
            x.dist += x.step;
            if (best * paths < 1e-6f || x.dist > kSound * 4) break;
            const int b_ = int(x.dist / kSound / kBin), w = int(rnd() * 8) & 7;
            if (b_ >= kBins) continue;
            for (int k = 0; k < kBands; k++) o.ways[b_].e[w][k] += x.e[k] * x.gain;
            const float mid = (x.e[1] + x.e[2]) * x.gain;
            o.squares[b_] += mid * mid;
            touched(b_, mid, maxBounces + j + 1);
        }
    // Outdoors, the ground returns the shot within 10 to 50 ms from every direction, and the ear merges it with the shot itself. Kept in
    // full, it sounds like nearby walls in open country. In a room, it counts like the other surfaces.
    const float keep_ = 1 - (1 - ground) * smooth(.05f, .5f, o.open());
    for (auto& i : o.early)
        if (i.floor)
            for (int k = 0; k < kBands; k++) {
                i.l[k] *= std::sqrt(keep_);
                i.r[k] *= std::sqrt(keep_);
            }
    for (size_t i = 0; i < ground_.size(); i++) o.squares[i] += groundSquares[i] * keep_ * keep_;
    for (size_t i = 0; i < ground_.size(); i++)
        for (int d = 0; d < 8; d++)
            for (int k = 0; k < kBands; k++) o.ways[i].e[d][k] += ground_[i].e[d][k] * keep_;
    // Strength and length, from the midrange
    double total = 0;
    std::vector<double> sum(kBins + 1, 0);
    for (int i = kBins; i-- > 0;) {
        double m = 0;
        for (auto& w : o.ways[i].e)
            for (int k = 0; k < kBands; k++) {
                total += w[k] / kBands;
                if (k == 1 || k == 2) m += 2 * w[k];
            }
        sum[i] = sum[i + 1] + m;
    }
    o.level = float(std::sqrt(total));
    int p5 = -1, p25 = -1;
    if (sum[0] > 0)
        for (int i = 0; i < kBins; i++) {
            double d = 10 * std::log10(sum[i] / sum[0] + 1e-30);
            if (p5 < 0 && d < -5) p5 = i;
            if (p25 < 0 && d < -25) {
                p25 = i;
                break;
            }
        }
    o.rt60 = p25 > p5 && p5 >= 0 ? 3 * (p25 - p5) * kBin : 0;
    return o;
}

// The floor under the ear: flat walls are only searched above the horizon.
template <class Cast>
bool addFloor(Cast cast, Vec3 me, std::vector<Plane>& planes) {
    const RayHit h = cast(me, {0, 0, -1}, 4);
    if (h.hit) planes.push_back({{0, 0, 1}, h.dist, 1, h.mat});
    return h.hit;
}

// Sharp reflections: exact position of the shooter's image in a wall, or in two walls facing each other (an alley sends the shot from
// wall to wall to the ear). Every path is checked with rays.
struct Mirror {
    float path, gain, cutoff;
    Vec3 from;
    int order;
    std::vector<Vec3> way;    // from the ear to the shooter
    float low = 1, high = 1;  // what a wall that is too small leaves of the bass and the treble
    bool floor = false;       // goes by way of the floor
};
// How far a wall continues around the point that reflects the sound. An inner corner (another wall, the floor, the ceiling) counts as a
// continuation, because its own reflection completes this one. Only a free edge loses sound.
template <class Cast>
float reaches(Cast cast, Vec3 at, Vec3 n, Vec3 along) {
    constexpr float kOff = .3f;
    const Vec3 from = at + n * kOff;
    float last = 0;
    for (float w : {.5f, 1.f, 2.f, 3.5f, 6.f, 10.f, 16.f}) {
        if (cast(from, along, w).hit) return 1e3f;
        const RayHit h = cast(from + along * w, n * -1, kOff + .4f);
        if (!h.hit) return (last + w) / 2;
        last = w;
    }
    return 1e3f;
}
// Share of a reflection kept by a wall of this size at this frequency: Fresnel zone cut by each free edge.
inline float finiteWall(float left, float right, float up, float d1, float d2, float hz) {
    const float scale = std::sqrt(2 * (d1 + d2) * hz / (kSound * std::max(.1f, d1 * d2)));
    const auto edge = [&](float w) { return 1 - .5f * std::exp(-1.5f * w * scale); };
    return std::max(0.f, edge(left) + edge(right) - 1) * edge(up);
}
template <class Cast>
std::vector<Mirror> mirrors(Cast cast, const std::vector<Plane>& planes, Vec3 me, Vec3 src, float facade = 0, int maxOrder = 5) {
    std::vector<Mirror> v;
    std::vector<Vec3> seen;
    auto image = [&](Vec3 x, const Plane& p) { return x - p.n * (2 * (dot(x - me, p.n) + p.d)); };
    auto check = [&](Vec3 img, int order) {
        for (auto& q : seen)
            if (len(q - img) < .3f) return;
        seen.push_back(img);
        Mirror m{len(img - me), 1, 20000, {}, order, {me}};
        if (m.path < .1f || m.path > kMaxRay) return;
        Vec3 dir = (img - me) * (1 / m.path), pos = me;
        m.from = dir;
        float left = m.path;
        for (int k = 0; k < order; k++) {
            RayHit h = cast(pos, dir, left);
            if (!h.hit) return;
            Vec3 n = dot(h.normal, dir) > 0 ? h.normal * -1 : h.normal;
            const Surface& s = surface(h.mat);
            // A wall hit at a low angle reflects better
            m.gain *= std::sqrt((1 - s.absorb[2]) * (1 - s.scatter * std::fabs(dot(n, dir))));
            m.cutoff = both(m.cutoff, info(h.mat).cutoff);  // and every reflection loses treble
            m.floor = m.floor || n.z > .7f;
            pos = pos + dir * h.dist + n * .01f;
            left -= h.dist;
            if (facade > 0 && std::fabs(n.z) < .5f) {
                const Vec3 u = Vec3{-n.y, n.x, 0} * (1 / std::sqrt(n.x * n.x + n.y * n.y));
                // Seen at an angle, a wall looks narrower
                const float slant = std::sqrt(std::max(0.f, 1 - dot(u, dir) * dot(u, dir)));
                const float a = reaches(cast, pos, n, u) * slant, b = reaches(cast, pos, n, u * -1) * slant,
                            c = reaches(cast, pos, n, {0, 0, 1});
                m.low *= 1 + (finiteWall(a, b, c, m.path - left, left, 150) - 1) * facade;
                m.high *= 1 + (finiteWall(a, b, c, m.path - left, left, 2000) - 1) * facade;
            }
            dir = dir - n * (2 * dot(dir, n));
            m.way.push_back(pos);
        }
        Vec3 end = src - pos;
        float l = len(end);
        if (std::fabs(l - left) > .15f + .02f * m.path || len(pos + dir * left - src) > .3f + .03f * m.path) return;
        if (l > .1f && cast(pos, end * (1 / l), l - .05f).hit) return;
        m.way.push_back(src);
        v.push_back(m);
    };
    for (auto& a : planes)
        if (dot(src - me, a.n) + a.d > .05f) check(image(src, a), 1);
    for (auto& a : planes)
        for (auto& b : planes)
            if (dot(a.n, b.n) < -.97f) {
                Vec3 x = image(src, a);
                for (int k = 2; k <= maxOrder; k++) {
                    x = image(x, k % 2 ? a : b);
                    check(x, k);
                }
            }
    return v;
}

}  // namespace gs
