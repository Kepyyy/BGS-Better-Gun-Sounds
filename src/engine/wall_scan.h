// Scan: a few hundred of the game's rays at the moment of a shot, and none between shots. Evenly spread rays leave the ear, then bounces
// explore what it cannot see. Every wall that is hit is assumed to continue up to the neighbouring ray.
#pragma once
#include "wall_map.h"
#include "sieve.h"

namespace gs {

struct Seen {
    Vec3 o, d;
    RayHit h;
    bool wall;
    float gap;
    bool renew = false;
};  // renew: start of a full scan, old guesses are dropped

class Survey {
    struct Face {
        Vec3 n;
        float d;
        Vec3 at;
    };
    std::vector<Face> faces;
    Scout scout;

public:
    // raw(origin, direction, range, &kind) -> RayHit. budget: total number of game rays, probes included. Returns the number used.
    template <class Raw>
    int run(Raw raw, Sieve& sieve, Vec3 from, int budget, uint32_t seed, std::vector<Seen>& out, float share = .8f,
            int dense = 0) {  // dense: a small scan that completes a larger one guesses as finely as the larger one
        int used = 0;
        faces.clear();
        scout.rng = (seed * 2654435761u ^ 0x2545F491u) | 1;
        scout.bounce = 0;
        auto count = [&](Vec3 o, Vec3 d, float f, Kind& k) {
            used++;
            return raw(o, d, f, k);
        };
        // A wall already known to be large (same plane, not too far) is not probed again.
        auto cast = [&](Vec3 o, Vec3 d, bool& wall) {
            RayHit h = sieve.cast(count, o, d, kMaxRay, wall, [&](Vec3 at, Vec3 n) {
                for (auto& f : faces)
                    if (dot(f.n, n) > .97f && std::fabs(dot(f.n, at) - f.d) < .15f && len(at - f.at) < 25) return true;
                return false;
            });
            if (h.hit && wall && len(h.normal) > .5f) {
                const Vec3 n = h.normal * (1 / len(h.normal)), at = o + d * h.dist;
                faces.push_back({n, dot(n, at), at});
            }
            return h;
        };
        const int first = std::max(12, int(budget * share));
        const float gap = .62f * std::sqrt(4 * kPi / std::max(first, int(dense * share))), turn = scout.rnd() * 2 * kPi;
        for (int i = 0; i < first && used < int(budget * (share + .15f));
             i++) {  // a prime step: even when cut short, the round stays evenly spread
            static constexpr int kStep = 1009;
            const int k = int(int64_t(i) * kStep % first);
            const float z = 1 - 2 * (k + .5f) / first, r = std::sqrt(1 - z * z), a = turn + k * 2.39996323f;
            if (z < -.55f && k % 3) continue;  // the ground under the feet is quickly known
            const Vec3 d{r * std::cos(a), r * std::sin(a), z};
            bool wall = true;
            const RayHit h = cast(from, d, wall);
            out.push_back({from, d, h, wall, gap});
        }
        while (used < budget)
            scout.step([&](Vec3 o, Vec3 d, float, bool& w) { return cast(o, d, w); },
                       [&](Vec3 o, Vec3 d, const RayHit& h, bool w) { out.push_back({o, d, h, w, gap}); }, from);
        return used;
    }
};
// Stores a scan: walls first, then all the paths, so that a guess never blocks a place another ray went through.
inline void keep(Map& map, const std::vector<Seen>& v) {
    for (auto& r : v)
        if (r.renew) {
            map.renew();
            break;
        }
    for (auto& r : v) map.learn(r.o, r.d, r.h, r.wall, r.gap);
    for (auto& r : v) map.carve(r.o, r.d, r.h);
}

}  // namespace gs
