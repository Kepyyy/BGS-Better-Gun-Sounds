// The surroundings, measured with a few rays around the ear: size, reverb length, flat walls.
#pragma once
#include "base.h"

namespace gs {

struct Plane {
    Vec3 n;
    float d = 0;
    float weight = 0;
    Material mat = Concrete;
};  // d: perpendicular distance

struct Place {
    float escape = 1;     // share of the sound that escapes, 0..1 (solid angle above the ground)
    float size = 0;       // mean free path, m
    float rt60 = .1f;     // reverb length, s
    float level = 0;      // reverb strength, amplitude relative to the direct sound at 1 m
    float cutoff = 6000;  // colour
    std::vector<Plane> planes;
    operator const std::vector<Plane>&() const { return planes; }  // reflections only need these
};

// Directions spread over the half-sphere above the ground (Fibonacci spiral).
inline std::vector<Vec3> rayDirections(int n = 40) {
    std::vector<Vec3> v(n);
    for (int i = 0; i < n; i++) {
        float z = (i + .5f) / n, r = std::sqrt(1 - z * z), a = i * 2.39996323f;
        v[i] = {r * std::cos(a), r * std::sin(a), z};
    }
    return v;
}

// Groups the rays by wall: the delay of an echo depends on the wall, not on the ray that found it.
inline std::vector<Plane> flatWalls(const std::vector<RayHit>& rays) {
    std::vector<Plane> planes;
    struct G {
        Vec3 n;
        float d, cosMax;
        int count;
        Material m;
    };
    std::vector<G> groups;
    for (auto& r : rays) {
        if (!r.hit) continue;
        Vec3 n = r.normal;
        float c = -dot(n, r.dir);
        if (c <= 0) continue;
        float d = r.dist * c;
        bool found = false;
        for (auto& g : groups)
            if (dot(g.n, n) > .97f && std::fabs(g.d - d) < .3f + .04f * d) {
                g.cosMax = std::max(g.cosMax, c);
                g.count++;
                found = true;
                break;
            }
        if (!found) groups.push_back({n, d, c, 1, r.mat});
    }
    for (auto& g : groups) {
        float cover = smooth(.55f, .93f, g.cosMax) * std::min(1.f, .4f + .2f * g.count);
        if (cover > .02f) planes.push_back({g.n, g.d, cover, g.m});
    }
    return planes;
}

// No categories (room, street, hall): volume, surface and absorption give a continuous range of reverbs. A ray that hits nothing counts
// as an opening that swallows all the sound. So does a ray much longer than its neighbours: it went out through a door and hit the
// building across the street, which is not part of this place. furnish: absorption added by furniture, which rays do not see.
inline Place measure(const std::vector<RayHit>& rays, float earHeight = 1.6f, float furnish = .12f) {
    Place p;
    int hits = 0;
    for (auto& r : rays) hits += r.hit;
    // Usual distance at the same elevation: in a wide, low car park, long grazing rays are normal.
    struct Opening {
        float open, dist;
    };  // open share, and distance capped to what is plausible in this place
    auto opening = [&](const RayHit& r) -> Opening {
        if (!r.hit) return {1.f, r.dist};
        // Weighted median, not average: near a door, several rays go out at once.
        std::vector<std::pair<float, float>> v;
        float w = 0;
        for (auto& q : rays)
            if (q.hit) {
                float e = (q.dir.z - r.dir.z) / .12f, k = std::exp(-e * e);
                v.push_back({q.dist, k});
                w += k;
            }
        std::sort(v.begin(), v.end());
        float acc = 0, usual = r.dist;
        for (auto& q : v) {
            acc += q.second;
            if (acc >= w / 2) {
                usual = q.first;
                break;
            }
        }
        usual = std::max(.3f, usual);
        return {smooth(2.f, 3.6f, r.dist / usual), std::min(r.dist, 2.f * usual)};
    };
    std::vector<Opening> openings;
    float sq = 0, sw = 1e-6f, away = 0;
    for (auto& r : rays) {
        openings.push_back(opening(r));
        auto [o, dist] = openings.back();
        away += o;
        if (r.hit) {
            sq += (1 - o) * dist * dist;
            sw += 1 - o;
        }
    }
    p.escape = away / rays.size();
    const float edge = hits ? std::sqrt(sq / sw) : kMaxRay;  // where to put the open edge of the place
    float w = 2 * kPi / rays.size(), vol = 0, surf = 0, absorb = 0, floor = 0, cut = 0, hitSurf = 0, low = 0, lowAbs = 0;
    for (size_t i = 0; i < rays.size(); i++) {
        const RayHit& r = rays[i];
        auto [o, dist] = openings[i];
        float c = r.hit ? std::max(.2f, std::fabs(dot(r.normal, r.dir))) : 1.f;
        float side = std::sqrt(1 - r.dir.z * r.dir.z);
        float d = dist + (edge - dist) * o;
        c += (std::max(.2f, side) - c) * o;
        float nz = (r.hit ? std::fabs(r.normal.z) : 0.f) * (1 - o) + r.dir.z * o;
        float s = w * d * d / c, ab = r.hit ? std::min(.95f, info(r.mat).absorb + furnish) : 1.f;
        ab += (1 - ab) * o;
        vol += w * d * d * d / 3;
        surf += s;
        floor += s * nz;
        absorb += s * ab;
        float lw = 1 - smooth(.15f, .45f, r.dir.z);
        low += lw;
        lowAbs += lw * ab;
        if (r.hit) {
            cut += s * (1 - o) * info(r.mat).cutoff;
            hitSurf += s * (1 - o);
        }
    }
    // Below ear height: the ground, and a strip of wall as open as the low rays.
    const float strip = 2 * std::sqrt(kPi * floor) * earHeight;
    vol += floor * earHeight;
    surf += floor + strip;
    absorb += floor * .25f + strip * lowAbs / low;
    float a = std::clamp(absorb / surf, .02f, .97f);
    p.size = 4 * vol / surf;
    p.rt60 = std::clamp(.0403f * p.size / -std::log(1 - a), .08f, 6.f);
    p.level = std::sqrt(16 * kPi * (1 - a) / (surf * a));
    p.cutoff = hitSurf > 0 ? cut / hitSurf : 6000.f;

    p.planes = flatWalls(rays);
    return p;
}

}  // namespace gs
