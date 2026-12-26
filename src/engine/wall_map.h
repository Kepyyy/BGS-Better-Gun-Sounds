// Map: a copy of the game's walls, learned little by little from a few rays. The bounces are then traced in it on another CPU core,
// without asking the game for anything.
//
// The world is cut into one-metre cubes. Each cube holds up to 4 pieces of wall: a plane, its material, and a 4 x 4 grid (25 cm squares)
// that tells where the wall was hit and where a ray went through (door, window, object that moved away). A square that was never seen is
// assumed to be solid: a wall continues beyond the point that was hit until proven otherwise.
#pragma once
#include <memory>
#include <unordered_map>
#include "bounces.h"

namespace gs {

class Map {
    static constexpr int kSide = 8;  // cubes along each side of a block
    struct Patch {
        Vec3 n;
        float d;
        uint16_t hit, free, next;
        Material mat;
        uint8_t axis;
        uint16_t born = 0;
    };  // born: scan that guessed it
    struct Block {
        uint16_t first[kSide * kSide * kSide] = {};
        std::vector<Patch> p;
        uint64_t open[kSide * kSide * kSide] = {};
    };  // open: 25 cm sub-cubes a ray went through
    std::unordered_map<uint64_t, std::unique_ptr<Block>> blocks;

    static int fl(float v) { return int(std::floor(v)); }
    static uint64_t key(int x, int y, int z) {
        return uint64_t(uint32_t(x) & 0x1FFFFF) << 42 | uint64_t(uint32_t(y) & 0x1FFFFF) << 21 | uint64_t(uint32_t(z) & 0x1FFFFF);
    }
    static int cellOf(int x, int y, int z) { return (x & 7) | (y & 7) << 3 | (z & 7) << 6; }
    const Block* find(int bx, int by, int bz) const {
        auto i = blocks.find(key(bx, by, bz));
        return i == blocks.end() ? nullptr : i->second.get();
    }
    static float get(const Vec3& v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; }
    static int square(const Vec3& p, int axis) {  // square of the 4 x 4 grid that contains this point
        const float u = axis == 0 ? p.y : p.x, v = axis == 2 ? p.y : p.z;
        return std::clamp(int((u - std::floor(u)) * 4), 0, 3) | std::clamp(int((v - std::floor(v)) * 4), 0, 3) << 2;
    }
    uint16_t age = 0;
    bool stale(const Patch& p) const { return !p.hit && p.born != age; }  // guessed by an older scan and never hit: no longer counts
    static bool solid(const Patch& p, int sq) { return (p.hit >> sq & 1) || !(p.free >> sq & 1); }

    // Walks along the ray cube by cube. visit(block, x, y, z, entry, exit) -> true to stop. Empty blocks are skipped.
    template <class Visit>
    void walk(Vec3 o, Vec3 d, float far_, Visit visit) const {
        const float O[3] = {o.x, o.y, o.z}, D[3] = {d.x, d.y, d.z};
        float t = 0;
        int guard = 0;
        while (t < far_ && guard++ < 4000) {
            const float in = t + 1e-4f;
            int b[3];
            float out = far_;
            for (int k = 0; k < 3; k++) {
                b[k] = fl((O[k] + D[k] * in) / kSide);
                if (std::fabs(D[k]) > 1e-9f) out = std::min(out, ((b[k] + (D[k] > 0)) * float(kSide) - O[k]) / D[k]);
            }
            if (const Block* block = find(b[0], b[1], b[2])) {
                float s = t;
                while (s < out - 1e-5f && guard++ < 4000) {
                    const float i2 = s + 1e-4f;
                    int c[3];
                    float e = out;
                    for (int k = 0; k < 3; k++) {
                        c[k] = std::clamp(fl(O[k] + D[k] * i2), b[k] * kSide, b[k] * kSide + kSide - 1);
                        if (std::fabs(D[k]) > 1e-9f) {
                            const float q = (c[k] + (D[k] > 0) - O[k]) / D[k];
                            if (q > s) e = std::min(e, q);
                        }
                    }
                    if (visit(block, c[0], c[1], c[2], s, e)) return;
                    s = std::max(e, s + 1e-4f);
                }
            }
            t = std::max(out, t + 1e-3f);
        }
    }
    static bool crosses(const Patch& p, Vec3 o, Vec3 d, float in, float out, float& t) {
        const float c = dot(p.n, d);
        if (std::fabs(c) < 1e-5f) return false;
        t = (p.d - dot(p.n, o)) / c;
        return t > in - .03f && t < out + .03f && t > 1e-3f;
    }
    Block& block(int x, int y, int z) {
        auto& b = blocks[key(fl(x / 8.f), fl(y / 8.f), fl(z / 8.f))];
        if (!b) {
            b = std::make_unique<Block>();
            b->p.push_back({});
        }
        return *b;
    }

    void put(Vec3 at, Vec3 n, Material m, bool seen) {
        const int x = fl(at.x), y = fl(at.y), z = fl(at.z), c = cellOf(x, y, z);
        Block& b = block(x, y, z);
        const float d = dot(n, at);
        const int axis =
            std::fabs(n.x) > std::fabs(n.y) ? (std::fabs(n.x) > std::fabs(n.z) ? 0 : 2) : (std::fabs(n.y) > std::fabs(n.z) ? 1 : 2);
        int count = 0, known = 0;
        uint16_t worst = 0;
        for (uint16_t i = b.first[c]; i; i = b.p[i].next) {
            Patch& p = b.p[i];
            const float k = dot(p.n, n);
            if (std::fabs(k) > .94f && std::fabs((k > 0 ? p.d : -p.d) - d) < .10f) {
                if (seen) {
                    const uint16_t bit = uint16_t(1 << square(at, p.axis));
                    if (!p.hit) {
                        p.n = n;
                        p.d = d;
                        p.axis = uint8_t(axis);
                    }
                    p.mat = m;
                    p.hit |= bit;
                    p.free &= ~bit;
                } else if (!p.hit)
                    p.born = age;
                return;
            }
            count++;
            known += !stale(p);
            if (!p.hit) worst = i;
        }
        if (!seen && known) return;  // a guess is never added to what is already known
        Patch p{n, d, 0, 0, 0, m, uint8_t(axis), age};
        if (seen)
            p.hit = uint16_t(1 << square(at, axis));
        else if (b.open[c])
            for (int v = 0; v < 4; v++)
                for (int u = 0; u < 4; u++) {  // where a ray already went through, there is no wall
                    float q[3];
                    const float fu = (u + .5f) / 4, fv = (v + .5f) / 4;
                    q[axis == 0 ? 1 : 0] = (axis == 0 ? y : x) + fu;
                    q[axis == 2 ? 1 : 2] = (axis == 2 ? y : z) + fv;
                    q[axis] = 0;
                    q[axis] = (d - n.x * q[0] - n.y * q[1] - n.z * q[2]) / get(n, axis);
                    const float w = q[axis] - (axis == 0 ? x : axis == 1 ? y : z);
                    if (w < 0 || w >= 1) {
                        p.free |= uint16_t(1 << (u | v << 2));
                        continue;
                    }
                    const int s[3] = {axis == 0 ? int(w * 4) : u, axis == 1 ? int(w * 4) : axis == 0 ? u : v, axis == 2 ? int(w * 4) : v};
                    if (b.open[c] >> (s[0] | s[1] << 2 | s[2] << 4) & 1) p.free |= uint16_t(1 << (u | v << 2));
                }
        if (worst) {
            p.next = b.p[worst].next;
            b.p[worst] = p;
            return;
        }
        if (count >= 4 || b.p.size() > 60000) return;
        p.next = b.first[c];
        b.first[c] = uint16_t(b.p.size());
        b.p.push_back(p);
    }

public:
    Map() = default;
    Map(const Map&) = delete;
    void renew() { age++; }  // new full scan: old guesses are dropped, what was hit stays
    size_t hits = 0;         // rays learned

    RayHit operator()(Vec3 o, Vec3 d, float far_) const {
        RayHit r;
        r.dir = d;
        r.dist = far_;
        walk(o, d, far_, [&](const Block* b, int x, int y, int z, float in, float out) {
            for (uint16_t i = b->first[cellOf(x, y, z)]; i; i = b->p[i].next) {
                const Patch& p = b->p[i];
                float t;
                if (stale(p) || !crosses(p, o, d, in, out, t) || t >= r.dist) continue;
                if (solid(p, square(o + d * t, p.axis))) {
                    r.hit = true;
                    r.dist = t;
                    r.normal = p.n;
                    r.mat = p.mat;
                }
            }
            return r.hit;
        });
        return r;
    }

    // The path of a ray: nothing solid until its end point. Only existing blocks remember it.
    void carve(Vec3 o, Vec3 d, const RayHit& h) {
        const float reach = h.hit ? h.dist : kMaxRay;
        walk(o, d, std::max(0.f, reach - .2f), [&](const Block* cb, int x, int y, int z, float in, float out) {
            Block* b = const_cast<Block*>(cb);
            const int c = cellOf(x, y, z);
            for (uint16_t i = b->first[c]; i; i = b->p[i].next) {
                Patch& p = b->p[i];
                float t;
                if (crosses(p, o, d, in, out, t) && t < reach - .2f && t > .05f) {
                    const uint16_t bit = uint16_t(1 << square(o + d * t, p.axis));
                    p.free |= bit;
                    p.hit &= ~bit;
                }
            }
            for (float t = in + .06f; t < out; t += .12f) {
                const Vec3 q = o + d * t;
                const int s = (int(std::clamp((q.x - x) * 4, 0.f, 3.f))) | (int(std::clamp((q.y - y) * 4, 0.f, 3.f))) << 2 |
                              (int(std::clamp((q.z - z) * 4, 0.f, 3.f))) << 4;
                b->open[c] |= uint64_t(1) << s;
            }
            return false;
        });
    }
    // One ray of the game: what it hit, and everything it went through before that. solid_: false if a person stopped it. gap: distance
    // between neighbouring rays per metre travelled. With few rays, the wall is assumed to continue up to the next one.
    void learn(Vec3 o, Vec3 d, const RayHit& h, bool solid_ = true, float gap = 0) {
        hits++;
        carve(o, d, h);
        if (!h.hit || !solid_ || len(h.normal) < .5f) return;
        const Vec3 n = h.normal * (1 / len(h.normal)), at = o + d * h.dist;
        put(at, n, h.mat, true);
        // The wall probably continues a little. Farther away the rays are more spread out, so the guess is wider.
        const int least = h.mat == Vegetation ? 0 : h.dist < 25 ? 1 : h.dist < 60 ? 2 : 3;
        Vec3 a = std::fabs(n.z) < .9f ? Vec3{-n.y, n.x, 0} : Vec3{1, 0, 0};
        const float c = std::fabs(dot(d, n));
        int u = least, v = least;
        if (gap > 0 && least) {
            const Vec3 lean = d - n * dot(d, n);
            if (len(lean) > .1f) a = lean;
            const float r = gap * h.dist;
            v = std::clamp(int(std::ceil(r)), least, 9);
            u = std::clamp(int(std::ceil(r / std::max(.2f, c))), least, 14);
        }
        a = a - n * dot(a, n);
        a = a * (1 / len(a));
        const Vec3 b{n.y * a.z - n.z * a.y, n.z * a.x - n.x * a.z, n.x * a.y - n.y * a.x};
        for (int i = -u; i <= u; i++)
            for (int j = -v; j <= v; j++)
                if (i || j) put(at + a * float(i) + b * float(j), n, h.mat, false);
    }

    void forget(Vec3 me, float far_ = 150) {  // forgets what is far away
        for (auto i = blocks.begin(); i != blocks.end();) {
            auto part = [&](int s) {
                int v = int(i->first >> s & 0x1FFFFF);
                return (v & 0x100000 ? v - 0x200000 : v) * 8.f + 4;
            };
            i = len(Vec3{part(42), part(21), part(0)} - me) > far_ ? blocks.erase(i) : std::next(i);
        }
    }
    size_t size() const { return blocks.size(); }
    size_t patches() const {
        size_t n = 0;
        for (auto& b : blocks) n += b.second->p.size() - 1;
        return n;
    }
};

// The scout: a walker that bounces through the game like sound does, to learn the walls that matter.
struct Scout {
    uint32_t rng = 0x2545F491u;
    int bounce = 0;
    Vec3 pos, dir;
    float rnd() {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return float(rng & 0xffffff) / 16777216.f;
    }
    Vec3 sphere() {
        const float z = rnd() * 2 - 1, r = std::sqrt(1 - z * z), a = rnd() * 2 * kPi;
        return {r * std::cos(a), r * std::sin(a), z};
    }
    // cast(origin, direction, range, &wall) -> RayHit. sink(origin, direction, hit, wall) receives every ray.
    template <class Cast, class Sink>
    void step(Cast cast, Sink sink, Vec3 from) {
        if (!bounce) {
            pos = from;
            dir = sphere();
            if (dir.z < -.6f && rnd() < .7f) dir.z = -dir.z;
        }  // the ground under the feet is quickly known
        bool wall = true;
        const RayHit h = cast(pos, dir, kMaxRay, wall);
        sink(pos, dir, h, wall);
        if (!h.hit || !wall || len(h.normal) < .5f || ++bounce >= 5) {
            bounce = 0;
            return;
        }
        const Vec3 n = dot(h.normal, dir) > 0 ? h.normal * -1 : h.normal;
        pos = pos + dir * h.dist + n * .03f;
        Vec3 s = sphere();
        if (dot(s, n) < 0) s = s * -1;
        const Vec3 r = dir - n * (2 * dot(dir, n));
        dir = r * .5f + s * .5f;
        dir = dir * (1 / std::max(.01f, len(dir)));
        if (dot(dir, n) < .02f) dir = s;
    }
};

}  // namespace gs
