// The game's rays.
#pragma once
#include "engine/sieve.h"
#include "game_bullets.h"
#include "settings.h"

// Reading a ray with native 0xCB8BC0376085ADD5 creates a script handle for everything it hits, even buildings. The game has a fixed
// number of handles and crashes when they run out (exception 0x80000003 at +0xD3BBEF). So this code does what the native does
// (0x4483120), without the step that creates the handle. The game's bytes are checked at start-up; if they differ, the native is used.
struct Direct {
    int (*take)(uint32_t, void*);
    uint32_t (*name)(const char*, uint32_t);
    void (*lock)(void*);
    void (*unlock)(void*);
};
static Direct g_direct;
static bool g_reads;
constexpr uint32_t kTake = 0x1ABA2A0, kName = 0x4FC21D0, kLock = 0x4B40, kUnlock = 0x4D9DAB0, kGuard = 0xAAD44E0, kThings = 0xABBF348,
                   kMats = 0xA9B33C0, kHandles = 0x98F84A0;
static uint32_t print(uint32_t rva, uint32_t n) {
    uint32_t h = 0x811C9DC5;
    for (uint32_t i = 0; i < n; i++) h = (h ^ g_base[rva + i]) * 0x01000193;
    return h;
}
static void openReader() {
    if (vhTestRay) {
        void* f[4] = {};
        g_reads = vhTestRay(f);
        memcpy(&g_direct, f, sizeof f);
        return;
    }
    g_reads = print(0x445F320, 0x56) == 0xBFCC4307 && print(0x4483120, 0x122) == 0xF0FD4B7A && print(kTake, 0x74) == 0x32654822 &&
              print(kName, 0x6C) == 0xA290D460;
    g_direct = {(int (*)(uint32_t, void*))(g_base + kTake), (uint32_t(*)(const char*, uint32_t))(g_base + kName),
                (void (*)(void*))(g_base + kLock), (void (*)(void*))(g_base + kUnlock)};
}
template <class T>
static T peek(const void* p, size_t at) {
    T v;
    memcpy(&v, (const uint8_t*)p + at, sizeof v);
    return v;
}
static bool handles(int& used, int& all) {
    if (!g_reads) return false;
    const void* p = peek<void*>(g_base, kHandles);
    if (!p) return false;
    all = peek<int>(p, 12);
    used = peek<int>(p, 16);
    return true;
}  // handles in use, and total
static bool readRay(int handle, Vec3& at, Vec3& normal, uint32_t& mat) {  // true: something was hit
    if (!g_reads) {
        alignas(16) uint64_t h[2] = {}, p[2] = {}, n[2] = {}, m[2] = {}, who[2] = {};
        const uint32_t s = call<uint32_t>(kResult, handle, (void*)h, (void*)p, (void*)n, (void*)m, (void*)who);
        if (s != 2 || !(h[0] & 0xFF)) return false;
        memcpy(&at, p, 12);
        memcpy(&normal, n, 12);
        mat = (uint32_t)m[0];
        return true;
    }
    alignas(32) uint8_t r[64] = {};
    const uint64_t none = 0xFFFFFFFF00000000;
    memcpy(r + 32, &none, 8);
    void* const guard = g_base + kGuard;
    g_direct.lock(guard);
    bool hit = false;
    if (g_direct.take((uint32_t)handle, r) == 2) {
        const uint32_t ref = peek<uint32_t>(r, 32);
        const uint8_t* thing = peek<const uint8_t*>(peek<void*>(g_base, kThings), 0x28) + size_t(ref & 0xFFFF) * 16;
        hit = peek<uint16_t>(thing, 8) == ref >> 16 && peek<uint64_t>(thing, 0);
        if (hit) {
            memcpy(&at, r, 12);
            memcpy(&normal, r + 16, 12);
            const void* t = peek<void*>(g_base, kMats);
            uint32_t i = peek<uint32_t>(r, 28) & peek<uint16_t>(t, 16);
            if (i >= peek<uint32_t>(t, 24)) i = 0;
            static std::unordered_map<uint32_t, uint32_t> names;
            auto [k, fresh] = names.try_emplace(i, 0);
            if (fresh) k->second = g_direct.name(peek<const char*>(peek<const uint8_t*>(t, 32) + size_t(peek<uint32_t>(t, 28)) * i, 24), 0);
            mat = k->second;
        }
    }
    g_direct.unlock(guard);
    return hit;
}
static int g_rays;
static RayHit rawRay(Vec3 a, Vec3 dir, float far_, Kind& kind, Entity skip) {
    const Vec3 e = a + dir * far_;
    const Vec4 from{a.x, a.y, a.z, 0}, to{e.x, e.y, e.z, 0};
    const int handle = call<int>(kSync, from, to, -1, skip, 7);
    g_rays++;
    RayHit r;
    r.dir = dir;
    r.dist = far_;
    kind = Kind::Wall;
    Vec3 at;
    uint32_t mat = 0;
    if (!readRay(handle, at, r.normal, mat)) return r;
    r.hit = true;
    r.dist = len(at - a);
    static const auto& mats = gameMaterials();
    const auto i = mats.find(mat);
    r.mat = i == mats.end() ? Concrete : i->second;
    if (r.mat == kNobody) {
        r.mat = Concrete;
        kind = Kind::Body;
    } else if (r.mat == kFence) {
        r.mat = Metal;
        kind = Kind::Through;
    } else if (r.mat == Vegetation)
        kind = Kind::Through;
    return r;
}
static Sieve g_sieve;  // poles, trees, small objects: ignored
static RayHit ray(Vec3 a, Vec3 dir, float far_, bool& solid, Entity skip) {
    return g_sieve.cast([&](Vec3 o, Vec3 d, float f, Kind& k) { return rawRay(o, d, f, k, skip); }, a, dir, far_, solid);
}
