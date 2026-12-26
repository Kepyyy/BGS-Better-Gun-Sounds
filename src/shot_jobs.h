// Computes a shot on several threads: the crack and the start first, then the rest while the start is already playing.
#pragma once
#include <condition_variable>
#include <deque>
#include <thread>
#include "walls.h"
#include "audio_output.h"

// A shot as seen on the game thread, plus what the worker threads add to it.
struct Job {
    enum Step { All, CrackOnly, CrackRoom, Rest, Far } step = All;
    int n = 0;
    uint32_t seed = 1;
    std::shared_ptr<Group> g;
    const Weapon* gun = nullptr;
    Settings s;
    Listener me;
    Vec3 from;
    Path path;
    float dist = 0, ground = .05f;
    bool mine = true;
    Horizon horizon;
    // The bullet, if it passes near the listener
    // open: nothing between it and the listener according to the game's rays; otherwise see mass
    bool bullet = false, probed = false, open = true;
    float mass = -1, reach = 0;
    Vec3 muzzle, dir;
    Vec3 aim;  // where the shot is going, if known: louder in front of the barrel than behind
    bool aimed = false;
    // Filled in by the worker threads
    std::vector<Plane> planes;  // the large walls around the listener
    std::shared_ptr<const BulletField> ball;
    std::shared_ptr<const Acoustics> ac;
    std::shared_ptr<const Source> source;  // the gunshot itself, shared by every part
    bool loud = false;                     // the crack uses the loud output
    float zero = -1;                       // time of the crack, s: it plays at once and the gunshot follows
    int cut = 0;                           // the same, in samples
    float farFrom = 0, farTo = 0;          // one batch of distant echoes
};

// ---------------------------------------------------------------- the queue
// Order: the player's shots and those whose bullet passes close, other shots, echoes of the cracks, everything else.
class Queue {
    enum { kUrgent, kHead, kRoom, kRest, kLines };
    std::mutex lock;
    std::condition_variable wake;
    std::deque<Job> lines[kLines];
    static int line(const Job& j) {
        if (j.step == Job::CrackRoom) return kRoom;
        if (j.step == Job::Rest || j.step == Job::Far) return kRest;
        return j.mine || j.bullet ? kUrgent : kHead;
    }
    size_t count(int n) const {
        size_t c = 0;
        for (int k = 0; k < n; k++) c += lines[k].size();
        return c;
    }

public:
    bool add(Job&& j) {  // false: too much work waiting, this shot is dropped
        {
            std::lock_guard l(lock);
            const int at = line(j);
            if (at == kHead && count(kRoom) >= 14) return false;
            if (j.step == Job::Far && count(kLines) >= 40) return false;
            lines[at].push_back(std::move(j));
        }
        wake.notify_one();
        return true;
    }
    bool take(Job& j) {  // blocks until there is work; false: shutting down
        std::unique_lock l(lock);
        for (;;) {
            if (g_stop) return false;
            for (auto& q : lines)
                if (!q.empty()) {
                    j = std::move(q.front());
                    q.pop_front();
                    return true;
                }
            wake.wait(l);
        }
    }
    size_t waiting() {
        std::lock_guard l(lock);
        return count(kLines);
    }
    void stop() {
        {
            std::lock_guard l(lock);
            g_stop = true;
        }
        wake.notify_all();
    }
};
static Queue g_queue;

// Distant echoes arrive over several seconds, long enough for the player to turn around. They are computed in batches, each with the
// current head direction. The first batch plays with the rest of the shot.
constexpr float kFarSteps[] = {0, .8f, 1.5f, 2.4f, 3.6f, 1e9f};
struct Turn {
    Job j;
    double due;
};
static std::mutex g_turnLock;
static std::vector<Turn> g_turns;
static void farLater(const Job& j) {
    if (j.s.distant <= 0 || j.ac->open < .25f) return;
    std::lock_guard l(g_turnLock);
    if (g_turns.size() > 400) return;
    for (int k = 1; k < 5; k++) {
        Turn t{j, j.g->at + kFarSteps[k] * 1000 - 130};
        t.j.step = Job::Far;
        t.j.farFrom = kFarSteps[k];
        t.j.farTo = kFarSteps[k + 1];
        t.j.ball = nullptr;
        t.j.s.echo = t.j.s.reverb = t.j.s.tail = 0;
        g_turns.push_back(std::move(t));
    }
}
static void farNow(double t, float heading) {  // every frame
    std::lock_guard l(g_turnLock);
    for (size_t k = 0; k < g_turns.size();) {
        if (t < g_turns[k].due) {
            k++;
            continue;
        }
        Job j = std::move(g_turns[k].j);
        if (k + 1 < g_turns.size()) g_turns[k] = std::move(g_turns.back());
        g_turns.pop_back();
        j.me.heading = heading;
        g_queue.add(std::move(j));
    }
}

// ---------------------------------------------------------------- the surroundings
static std::vector<Plane> planesAround(Vec3 me) {  // needs g_mapLock
    static const auto dirs = rayDirections();
    std::vector<RayHit> hits;
    for (auto d : dirs) hits.push_back(wall(me, d, kMaxRay));
    return flatWalls(hits);
}
static std::shared_ptr<const Acoustics> listen(const Job& j) {  // everything the engine knows about the surroundings for this shot
    auto ac = std::make_shared<Acoustics>();
    ac->horizon = j.horizon;
    std::shared_lock l(g_mapLock);
    const Muzzle muzzle{j.aim, j.aimed ? j.s.muzzle * (1 - .5f * j.s.suppressor) : 0.f};
    const auto bounces = [&](const Listener& ear) { return trace(wall, j.from, ear, 384, 16, .10f, 0, j.ground, muzzle); };
    ac->mine = bounces(j.me);
    std::vector<Plane> planes = j.planes;
    if (j.s.floor > 0) addFloor(wall, j.me.pos, planes);
    ac->mirrors = mirrors(wall, planes, j.me.pos, j.from, j.s.facade);
    ac->open = openness(ac->mine);
    if (!j.mine) {
        const float here = openness(trace(wall, j.me.pos, j.me, 128));
        ac->sky = .15f + .85f * smooth(0, .15f, here);
        ac->open = std::sqrt(ac->open * here);
        if (j.path.reach() < .98f) ac->his = bounces({j.from, j.me.heading, j.me.wide});
    }
    return ac;
}
static BulletField passing(const Job& j) {  // the bullet, and how the surroundings change its noise
    Ballistics gun = j.gun->gun;
    if (j.s.suppressor > 0 && gun.v < 420) gun.v = std::min(gun.v, 320.f);  // suppressed small gun: subsonic ammunition
    const auto probe = [](Vec3 a, Vec3 b) {
        const Vec3 d = b - a;
        const float n = len(d);
        if (n < .02f) return -1.f;
        const RayHit r = wall(a, d * (1 / n), n);
        return r.hit && r.dist < n - .05f ? r.dist : -1.f;
    };
    const float strong = j.s.walls * j.s.walls;  // the muffling by walls is already part of the mass
    const auto route = [&](Vec3 a, Vec3 b) {
        Path p;
        if (j.probed) {
            if (!j.open) p.visible = 0, p.detour = -1, p.mass = (j.mass > 0 ? j.mass : 500) * strong;
            return p;
        }
        p = findPath(probe, a, b);
        if (p.reach() < .98f) {
            const float m = massBetween(wall, a, b);
            p.mass = (m > 0 ? m : 500) * strong;
        }
        return p;
    };
    std::shared_lock l(g_mapLock);
    return passBy(wall, route, gun, j.planes, j.me, j.muzzle, j.dir, j.reach);
}

// ---------------------------------------------------------------- the parts of a shot
// Turns two channels into a part ready to play, from "from" to the end of the sound, with an optional fade-in (seconds).
static bool slice(Voice& v, const Job& j, const std::vector<float>& L, const std::vector<float>& R, int from, float fade) {
    int end = int(L.size());
    while (end > from && std::fabs(L[end - 1]) + std::fabs(R[end - 1]) < 2e-6f) end--;
    if (end <= from) return false;
    v.g = j.g;
    v.loud = j.loud;
    v.from = from - j.cut;
    v.pcm.resize(size_t(end - from) * 2);
    for (int i = from; i < end; i++) {
        const float w = .6f * (fade > 0 ? smooth(0, fade, (i - from) / kRate) : 1.f);
        v.pcm[size_t(i - from) * 2] = L[i] * w;
        v.pcm[size_t(i - from) * 2 + 1] = R[i] * w;
    }
    return true;
}
// The crack alone, played at the moment of the shot: in the game, bullets hit at once. The gunshot follows with its real delay.
static bool crackle(Job& j, Voice& v) {
    j.ball = std::make_shared<const BulletField>(passing(j));
    const BulletField& f = *j.ball;
    const Leg& g = f.flights[0].legs[0];
    const Crack* c = nullptr;
    for (auto& k : f.shocks[0])
        if (k.order == 0) c = &k;
    j.loud = c && j.s.crack > 0;
    if (j.loud) j.s.whizz /= kCrackGain;  // the bullet's air noise keeps its level
    if (!c && !(f.hasAir && j.s.whizz > 0 && dot(j.me.pos - g.a, g.dir) < g.len)) return false;
    const float x = std::clamp(dot(j.me.pos - g.a, g.dir), 0.f, g.len);
    const float zero = c ? c->t + c->path / kSound : std::max(0.f, g.time(x) + len(g.at(x) - j.me.pos) / kSound - .04f);
    j.cut = int(zero * kRate);
    std::vector<float> L(int((zero + .35f) * kRate), 0.f), R = L;
    addBullets(j.s, j.me, f, {0}, 1, j.seed, L, R, Layers::Direct);
    if (!slice(v, j, L, R, j.cut, c ? 0 : .004f)) return false;
    if (c) j.zero = zero;
    const Vec3 near_ = g.at(x) - j.me.pos;
    const bool right = near_.x * std::cos(j.me.heading) - near_.y * std::sin(j.me.heading) > 0;
    note("BULLET n=%d miss_m=%.1f side=%s crack=%d wall=%.0f shooter_m=%.0f gunshot_after_ms=%.0f ready_ms=%.1f", j.n, missOf(g, j.me.pos),
         right ? "right" : "left", c != nullptr, j.open ? 0.f : j.mass, j.dist, c ? (j.dist / kSound - zero) * 1000 : 0.f, now() - j.g->at);
    return true;
}
static void crackleRoom(const Job& j) {  // then the response of the surroundings
    if (!j.ball || j.s.reverb <= 0) return;
    const float from = j.cut / kRate;
    const int n = int(std::clamp(bulletSeconds(*j.ball, j.s, j.me.pos), from + .2f, from + 3.f) * kRate);
    std::vector<float> L(n, 0.f), R(n, 0.f);
    addBullets(j.s, j.me, *j.ball, {0}, 1, j.seed, L, R, Layers::Room);
    const int late = int((now() - j.g->at - kDelay + 12) * kRate / 1000);  // if computing took too long, fade in from the current position
    Voice v;
    if (slice(v, j, L, R, j.cut + std::max(int(.012f * kRate), late), .004f)) play(std::move(v));
}
static Shot shotOf(const Job& j) {
    Shot s;
    s.pos = j.from;
    s.path = j.path;
    s.takes = &j.gun->refs;
    s.blast = j.gun->blast;
    s.tail = j.gun->tailFrom >= 0 ? &weapons[j.gun->tailFrom].tail : j.gun->hasTail ? &j.gun->tail : nullptr;
    s.tails = &allTails();
    s.seed = j.seed;
    s.aim = j.aim;
    s.aimed = j.aimed;
    return s;
}
constexpr int kHead = 8192;                       // the start: 170 ms of room response
static bool blast(Job& j, Part part, Voice& v) {  // one part of the gunshot
    const Shot shot = shotOf(j);
    if (!j.source) j.source = std::make_shared<const Source>(fire(j.s, shot, int(12 * kRate)));
    part.raw = true;
    part.skip = int((j.zero >= 0 ? j.zero : j.dist / kSound - hitGap(j.gun->gun, j.dist)) * kRate);
    Settings set = j.s;
    set.volume = 1;
    Result r = render(set, j.me, *j.ac, shot, part, j.source.get());
    const size_t skip = size_t(part.from) * 2;
    if (r.pcm.size() <= skip) return false;
    v.g = j.g;
    v.from = part.from;
    if (skip) r.pcm.erase(r.pcm.begin(), r.pcm.begin() + skip);
    v.pcm = std::move(r.pcm);
    if (j.s.suppressor > 0) {  // the volume comes after the peak limit, which would otherwise cancel it
        float& hold = j.g->hold;
        for (size_t i = 0; i + 1 < v.pcm.size(); i += 2) {
            const float top = std::max(std::fabs(v.pcm[i]), std::fabs(v.pcm[i + 1])), need = top > 2.4f ? 2.4f / top : 1.f;
            hold = need < hold ? need : hold + (1 - hold) * .0002f;
            v.pcm[i] *= hold * j.s.volume;
            v.pcm[i + 1] *= hold * j.s.volume;
        }
    }
    return true;
}

// ---------------------------------------------------------------- the worker threads
static std::atomic<int> g_noRoom;  // cracks left without echo for lack of time
static void head(Job j, double t) {
    absorb(j.me.pos);
    {
        std::shared_lock l(g_mapLock);
        j.planes = planesAround(j.me.pos);
    }
    Voice crack, gun;
    if (j.step == Job::CrackOnly) {
        if (!crackle(j, crack)) return;
        play(std::move(crack));
        j.step = Job::CrackRoom;
        g_queue.add(std::move(j));
        return;
    }
    j.ac = listen(j);
    const double heard = now();
    const bool ball = j.bullet && crackle(j, crack);
    bool together = ball;
    if (ball && j.zero >= 0 && j.dist / kSound - j.zero > .02f) {  // the gunshot comes much later: the crack does not wait for it
        play(std::move(crack));
        together = false;
    }
    const bool any = blast(j, {true, 0, kHead}, gun);
    if (any && together)
        play(std::move(crack), std::move(gun));
    else if (any || together)
        play(std::move(any ? gun : crack));
    if (ball) {
        Job room = j;
        room.step = Job::CrackRoom;
        g_queue.add(std::move(room));
    }
    const Bounces& b = j.ac->mine;
    const double end = now(), all = end - j.g->at;
    note("START n=%d wait_ms=%.1f bounces_ms=%.1f start_ms=%.1f ready_ms=%.1f late_ms=%.1f | length_s=%.2f strength_db=%.1f escape=%.0f%% "
         "open=%.2f mirrors=%zu horizon=%d",
         j.n, t - j.g->at, heard - t, end - heard, all, std::max(0., all - kDelay), b.rt60, 20 * std::log10(std::max(1e-6f, b.level)),
         b.escape * 100, j.ac->open, j.ac->mirrors.size(), j.horizon.seen());
    j.step = Job::Rest;
    g_queue.add(std::move(j));
}
static void work(Job j) {
    const double t = now();
    Voice v;
    Part part{false, kHead};
    switch (j.step) {
    case Job::All:
    case Job::CrackOnly: head(std::move(j), t); break;
    case Job::CrackRoom:  // in a firefight this echo would be drowned out: keep the time for the shots
        if (g_queue.waiting() < 16 && t - j.g->at < 170)
            crackleRoom(j);
        else
            g_noRoom++;
        break;
    case Job::Rest:
        part.farTo = kFarSteps[1];
        if (blast(j, part, v)) play(std::move(v));
        farLater(j);
        note("REST n=%d compute_ms=%.1f margin_ms=%.0f", j.n, now() - t, j.g->start < 0 ? 170. : 170 + kDelay - (now() - j.g->at));
        break;
    case Job::Far:
        part.from = std::max(0, int((j.farFrom - .02f) * kRate));
        part.farFrom = j.farFrom;
        part.farTo = j.farTo;
        if (blast(j, part, v)) play(std::move(v));
        break;
    }
}
static void worker() {
    _mm_setcsr(_mm_getcsr() | 0x8040);  // flush denormals: the near-silent end of a sound would be a hundred times slower to compute
    Job j;
    while (g_queue.take(j)) try {
            work(std::move(j));
        } catch (const std::exception& e) {  // a missing sound is better than a crash
            note("ERROR worker: %s", e.what());
        }
}
