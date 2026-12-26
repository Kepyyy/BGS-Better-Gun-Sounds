// Engine basics: constants, vectors, small functions, materials and rays.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace gs {

constexpr float kRate = 48000.f;
constexpr float kSound = 343.f;   // speed of sound, m/s
constexpr float kMaxRay = 120.f;  // range of the rays, m
constexpr float kPi = 3.14159265f;

struct Vec3 {
    float x = 0, y = 0, z = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float len(Vec3 a) { return std::sqrt(dot(a, a)); }
inline float clamp01(float v) { return std::clamp(v, 0.f, 1.f); }
inline float smooth(float a, float b, float v) {
    v = clamp01((v - a) / (b - a));
    return v * v * (3 - 2 * v);
}
inline float db(float v) { return std::pow(10.f, v / 20.f); }

// ---------------------------------------------------------------- materials
enum Material : uint8_t { Concrete, Plaster, Wood, Metal, Glass, Vegetation, Ground, Grass, kMaterials };
struct MaterialInfo {
    const char* name;
    float absorb;
    float cutoff;
};  // cutoff: treble that is reflected
inline const MaterialInfo& info(Material m) {
    static const MaterialInfo t[kMaterials] = {{"concrete", .10f, 9000}, {"plaster", .22f, 5500}, {"wood", .28f, 4000},
                                               {"metal", .12f, 11000},   {"glass", .10f, 8000},   {"vegetation", .75f, 2000},
                                               {"ground", .10f, 7000},   {"grass", .45f, 2500}};
    return t[m];
}

// ---------------------------------------------------------------- rays
struct RayHit {
    Vec3 dir;
    bool hit = false;
    float dist = kMaxRay;
    Vec3 normal;
    Material mat = Concrete;
};

}  // namespace gs
