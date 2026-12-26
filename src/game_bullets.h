// Bullets in flight, read from the game's memory.
#pragma once
#include "mod.h"

static uint8_t* g_base;  // the game's program in memory

// The game keeps a list of the bullets in flight: up to 100 groups of up to 16 bullets, each with both ends of the path it has just
// travelled. This code only reads it. The addresses come from the game's own "is a bullet in this area?" code, whose bytes are compared
// at start-up.
constexpr uint32_t kRounds = 0x95871D8, kRoundsN = 0x95874F8, kWalk = 0x253D017, kTouch = 0x253CD0A;
static const uint8_t kWalkBytes[] = {0x48, 0x63, 0x05, 0xda, 0xa4, 0x04, 0x07, 0x48, 0x85, 0xc0, 0x7e, 0x4d, 0xc5, 0xf8, 0x28, 0x39,
                                     0x4c, 0x89, 0xc6, 0xc5, 0xf8, 0x28, 0xf1, 0x48, 0x8d, 0x1c, 0xc5, 0xf8, 0xff, 0xff, 0xff, 0x45,
                                     0x31, 0xf6, 0x4c, 0x8d, 0x3d, 0x98, 0xa1, 0x04, 0x07, 0x48, 0x8d, 0x7c, 0x24, 0x20};
static const uint8_t kTouchBytes[] = {0x48, 0x8b, 0x51, 0x48, 0x4c, 0x39, 0xca, 0x74, 0x16, 0x48, 0x85, 0xc0, 0x41, 0x0f, 0x94, 0xc0, 0x48,
                                      0x39, 0xc2, 0x0f, 0x95, 0xc0, 0x44, 0x08, 0xc0, 0x0f, 0x85, 0xcf, 0x00, 0x00, 0x00, 0x48, 0x63, 0x91,
                                      0xf0, 0x01, 0x00, 0x00, 0x48, 0x85, 0xd2, 0x0f, 0x8e, 0xbf, 0x00, 0x00, 0x00, 0xc5, 0xea, 0x59, 0xc2,
                                      0xc4, 0xe2, 0x79, 0x18, 0x15, 0x92, 0xa1, 0xa8, 0x03, 0xc4, 0xe2, 0x79, 0x18, 0x1d, 0xe5, 0xd2, 0xc1,
                                      0x03, 0x48, 0xff, 0xca, 0x45, 0x31, 0xc0, 0xc5, 0xf0, 0x57, 0xc9, 0x4a, 0x8b, 0x84, 0xc1, 0x70, 0x01,
                                      0x00, 0x00, 0xc5, 0xf8, 0x28, 0x68, 0x10, 0xc5, 0xf8, 0x28, 0x20, 0xc5, 0xd8, 0x5c, 0xe5};
static bool g_rounds;      // the list is where we expect it
static int g_roundFaults;  // failed reads: the list may change while it is being read
struct Round {
    float a[4], b[4];
};
static int rounds(Round* out, int cap) {
    if (!g_rounds) return 0;
    int n = 0;
    __try {
        const int groups = *(const int*)(g_base + kRoundsN);
        if (groups < 0 || groups > 100) return 0;
        for (int i = 0; i < groups; i++) {
            const uint8_t* g = ((uint8_t* const*)(g_base + kRounds))[i];
            if (!g) continue;
            const int k = *(const int*)(g + 0x1F0);
            if (k < 0 || k > 16) continue;
            for (int q = 0; q < k && n < cap; q++)
                if (const void* r = ((void* const*)(g + 0x170))[q]) memcpy(&out[n++], r, sizeof(Round));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (++g_roundFaults >= 50) g_rounds = false;
        return 0;
    }
    return n;
}
// Finds the bullet this shooter has just fired: its line starts at the shooter and leads away. With several pellets, picks the one that
// passes closest to the listener.
static bool roundOf(const Round* r, int n, Vec3 shooter, Vec3 me, Vec3& muzzle, Vec3& dir) {
    float best = 1e9f;
    for (int i = 0; i < n; i++) {
        Vec3 a{r[i].a[0], r[i].a[1], r[i].a[2]}, b{r[i].b[0], r[i].b[1], r[i].b[2]};
        if (len(b - shooter) < len(a - shooter)) std::swap(a, b);
        const Vec3 d = b - a;
        const float l = len(d);
        if (!(l > .3f && l < 2000)) continue;  // a: the end closest to the shooter
        const Vec3 u = d * (1 / l), s = shooter - a;
        const float along = -dot(s, u);
        const Vec3 foot = a - u * std::max(0.f, along);
        const float off = len(shooter - foot);
        if (off > 1.6f || along > 45 || along < -2.5f) continue;
        const Vec3 m = me - foot;
        const float miss = len(m - u * std::max(0.f, dot(m, u))), score = off + .05f * std::fabs(along) + .03f * std::min(miss, 20.f);
        if (score < best) best = score, muzzle = foot, dir = u;
    }
    return best < 1e8f;
}
static void openRounds() {
    g_rounds = !memcmp(g_base + kWalk, kWalkBytes, sizeof kWalkBytes) && !memcmp(g_base + kTouch, kTouchBytes, sizeof kTouchBytes);
}
