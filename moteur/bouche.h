#pragma once
#include "base.h"

namespace gs {

struct Muzzle {
    Vec3 aim{0, 1, 0};
    float amount = 0;
    float gain(Vec3 way, int band) const {
        const float l = len(way);
        if (amount <= 0 || l < 1e-3f) return 1;
        static constexpr float kHalf[4] = {2, 3, 4.5f, 6};
        const float a = kHalf[band] * amount * .11512925f;
        return std::exp(a * dot(way, aim) / l) / std::sqrt(std::sinh(2 * a) / (2 * a));
    }
    float low(Vec3 way) const { return (gain(way, 0) + gain(way, 1)) / 2; }
    float high(Vec3 way) const { return (gain(way, 2) + gain(way, 3)) / 2; }
};

}
