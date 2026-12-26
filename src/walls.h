// What we know about the walls. Rays are only cast when someone shoots, a few hundred at most.
#pragma once
#include <shared_mutex>
#include "engine/wall_map.h"
#include "engine/wall_scan.h"
#include "game_rays.h"

static Map g_map;
static std::shared_mutex g_mapLock;
static std::mutex g_seenLock;
static std::vector<Seen> g_seen;  // results of the latest rays, waiting to be stored
// Called by the first worker that needs it, never on the game thread. g_seenLock stays locked: the next worker waits until its walls are
// there
static void absorb(Vec3 me) {
    std::lock_guard q(g_seenLock);
    static double last = 0;
    const bool old = now() - last > 10000;
    if (g_seen.empty() && !old) return;
    std::unique_lock l(g_mapLock);
    keep(g_map, g_seen);
    g_seen.clear();
    if (old) {
        last = now();
        g_map.forget(me);
    }
}
static RayHit wall(Vec3 o, Vec3 d, float far_) { return g_map(o, d, far_); }  // needs g_mapLock

struct Spot {
    Vec3 at;
    double t;
};
static std::vector<Spot> g_spots;  // places scanned less than 15 s ago: the map already knows them
static bool fresh(Vec3 p, float r, double t) {
    std::erase_if(g_spots, [&](const Spot& s) { return t - s.t > 15000; });
    for (auto& s : g_spots)
        if (len(s.at - p) < r) return true;
    return false;
}
static void scan(Vec3 from, Entity skip, int budget, std::vector<Seen>& out, int dense = 0) {
    static Survey survey;
    static uint32_t seed = 0;
    survey.run([&](Vec3 o, Vec3 d, float f, Kind& k) { return rawRay(o, d, f, k, skip); }, g_sieve, from, budget, ++seed, out, .8f, dense);
}
static void hand(std::vector<Seen>& v) {
    std::unique_lock l(g_seenLock, std::try_to_lock);
    static std::vector<Seen> late;
    late.insert(late.end(), v.begin(), v.end());
    if (!l) return;
    g_seen.insert(g_seen.end(), late.begin(), late.end());
    late.clear();
}  // the game never waits for a worker
static bool g_looked[Horizon::kWays];
static Horizon g_horizon;  // game thread only; copied into every shot
static void look(Vec3 head, Entity skip,
                 int budget) {  // large surfaces far away, while there are rays left; the next shot continues the round
    static const float up[3] = {.012f, .06f, .16f};
    constexpr int N = Horizon::kWays;
    static Vec3 from[N];
    bool* const known = g_looked;
    static int next = 0;
    const int end = g_rays + budget;
    for (int n = 0; n < N && g_rays < end; n++) {
        const int k = next++ * 7 % N;
        const Vec3 w = Horizon::way(k);
        float best = 0;
        bool leaf = false;
        int shut = 0;
        for (int e = 0; e < 3 && best == 0; e++) {
            Vec3 d{w.x, w.y, up[e]};
            d = d * (1 / len(d));
            float gone = 0;
            for (int step = 0; step < 4; step++) {
                Kind kind;
                const RayHit h = rawRay(head + d * gone, d, 800 - gone, kind, skip);
                if (!h.hit) break;
                gone += h.dist;
                if (kind == Kind::Wall || (kind == Kind::Through && gone > 45)) {
                    if (gone < 31)
                        shut++;
                    else
                        best = gone, leaf = kind == Kind::Through;
                    break;
                }
                gone += .6f;
            }
        }
        g_horizon.dist[k] = shut == 3 ? -1.f : best;
        g_horizon.leaves[k] = leaf;
        from[k] = head;
        known[k] = true;
    }
    next %= N;
    const Horizon seen = g_horizon;
    // Not checked from here yet: use the neighbouring direction
    auto good = [&](int k) { return known[k] && len(from[k] - head) < 40; };
    for (int k = 0; k < N; k++)
        if (!good(k)) {
            g_horizon.dist[k] = 0;
            for (int i = 1; i <= N / 2; i++) {
                const int a = (k + i) % N, b = (k - i + N) % N, q = good(a) ? a : good(b) ? b : -1;
                if (q >= 0) {
                    g_horizon.dist[k] = seen.dist[q];
                    g_horizon.leaves[k] = seen.leaves[q];
                    break;
                }
            }
        }
}
// The surroundings: walls first, then the distance if the sky is visible. A place already scanned is only refined, without new guesses.
static void around(Vec3 head, Entity skip, int budget, double t) {
    const bool again = fresh(head, 2.5f, t);
    const int full = again ? 100000 : budget * 2 / 3;
    if (again)
        budget /= 3;
    else
        g_spots.assign(1, {head, t});
    const int before = g_rays;
    std::vector<Seen> v;
    scan(head, skip, budget * 2 / 3, v, full);
    if (!again && !v.empty()) v[0].renew = true;
    int high = 0, sky = 0;
    for (auto& r : v)
        if (r.gap > 0 && len(r.o - head) < .01f && r.d.z > .1f) {
            high++;
            sky += !r.h.hit;
        }
    if (sky > high / 40)
        look(head, skip, budget - (g_rays - before));
    else {
        for (float& d : g_horizon.dist) d = -1;
        for (bool& b : g_looked) b = false;
        scan(head, skip, budget - (g_rays - before), v, full);
    }
    hand(v);
}
