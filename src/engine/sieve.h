// Sieve: sound goes around things smaller than itself. Poles, trunks, signs, small furniture: rays go through them. An object counts if
// it continues for about 70 cm in width AND height around the point that was hit. The result is remembered per one-metre cube, so a
// known wall costs nothing more.
#pragma once
#include <unordered_map>
#include "engine.h"

namespace gs {

enum class Kind { Wall, Body, Through };  // Body: person or car, it moves. Through: foliage, fence, railing.

class Sieve {
    std::unordered_map<uint64_t, bool> known;
    static constexpr float kReach = .7f;

    // raw(origin, direction, range, &kind) -> RayHit
    template <class Raw>
    bool big(Raw& raw, Vec3 at, Vec3 n) {
        const int axis =
            std::fabs(n.x) > std::fabs(n.y) ? (std::fabs(n.x) > std::fabs(n.z) ? 0 : 2) : (std::fabs(n.y) > std::fabs(n.z) ? 1 : 2);
        auto part = [](float v) { return uint64_t(uint32_t(int(std::floor(v))) & 0xFFFFF); };
        const uint64_t key = part(at.x) << 43 | part(at.y) << 23 | part(at.z) << 3 | uint64_t(axis) << 1 |
                             uint64_t((axis == 0   ? n.x
                                       : axis == 1 ? n.y
                                                   : n.z) > 0);
        if (auto i = known.find(key); i != known.end()) return i->second;
        Vec3 wide = std::fabs(n.z) < .9f ? Vec3{-n.y, n.x, 0} : Vec3{1, 0, 0};
        wide = wide - n * dot(wide, n);
        wide = wide * (1 / len(wide));
        const Vec3 high{n.y * wide.z - n.z * wide.y, n.z * wide.x - n.x * wide.z, n.x * wide.y - n.y * wide.x}, q = at + n * .4f;
        bool sure = true;
        auto goes = [&](Vec3 side) {
            Kind k;
            const RayHit h = raw(q + side, n * -1, 1.f, k);
            probes++;
            if (h.hit && k == Kind::Body) sure = false;
            return h.hit && k == Kind::Wall && std::fabs(h.dist - .4f) < .45f;
        };
        const bool r = (goes(wide * kReach) || goes(wide * -kReach)) && (goes(high * kReach) || goes(high * -kReach));
        if (!r && !sure) return true;  // someone is in front: do not decide and do not remember
        if (known.size() > 200000) known.clear();
        known[key] = r;
        if (!r) tiny++;
        return r;
    }

public:
    size_t probes = 0, tiny = 0;  // probes made, places found too small

    // The first obstacle that counts. solid: false if the path gets lost in bodies or leaves with nothing useful behind them.
    // sure(point, normal): true if this wall is already known to be large, so that it is not probed.
    template <class Raw>
    RayHit cast(Raw raw, Vec3 o, Vec3 d, float far_, bool& solid) {
        return cast(raw, o, d, far_, solid, [](Vec3, Vec3) { return false; });
    }
    template <class Raw, class Sure>
    RayHit cast(Raw raw, Vec3 o, Vec3 d, float far_, bool& solid, Sure sure) {
        RayHit miss;
        miss.dir = d;
        miss.dist = far_;
        solid = true;
        float gone = 0;
        for (int step = 0; step < 6; step++) {
            Kind k;
            RayHit h = raw(o + d * gone, d, far_ - gone, k);
            if (!h.hit) return miss;
            const float l = len(h.normal);
            const Vec3 n = l > .5f ? (dot(h.normal, d) > 0 ? h.normal * (-1 / l) : h.normal * (1 / l)) : Vec3{};
            if (k != Kind::Body && n.z > .7f)
                k = Kind::Wall;
            else if (k == Kind::Wall && l > .5f && !sure(o + d * (gone + h.dist), n) && !big(raw, o + d * (gone + h.dist), n))
                k = Kind::Through;  // the ground always counts
            if (k == Kind::Wall) {
                h.dir = d;
                h.dist += gone;
                return h;
            }
            gone += h.dist + (k == Kind::Body ? .4f : .25f);
            if (gone >= far_ - .01f) return miss;
        }
        solid = false;
        miss.hit = true;
        miss.dist = gone;
        return miss;
    }
};

}  // namespace gs
