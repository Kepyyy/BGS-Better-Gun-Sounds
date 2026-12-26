// BGS - Better Gun Sounds: replaces the game's gunshots with sounds computed for every shot from the real walls around it.
// The game keeps its impacts, ricochets and shell casings. End key: our sounds / the game's. Settings: the .ini, reloaded live.
//
//   game thread      this file: detects shots, looks at the walls with a few rays, prepares each job
//   worker threads   shot_jobs.h: bounces, crack, start of the sound, then the rest while the start plays
//   output thread    audio_output.h: mixes everything and sends it to Windows
//   watch thread     this file: reloads the settings, writes the log, detects the pause menu
//
//   mod.h        name and log         settings.h      the .ini
//   vicehook.h   game natives         vise.h          the same mod under VISE
//   walls.h      map of the walls     game_rays.h     the game's rays
//   mute.h       mutes the game       game_bullets.h  bullets in flight
//   menu.h       settings page        game_peds.h     people nearby
#include "shot_jobs.h"
#include "mute.h"
#include "menu.h"

// The listener's heading. The game gives its angles in radians. Their sign is checked while playing: the camera sits behind the
// character, so it shows which way the character is facing.
class Facing {
    float score = 0;
    bool flipped = false;
    double said = -1e9;

public:
    float at(float raw, Vec3 behind, Vec3 body, bool check, double t) {
        const Vec3 d = body - behind;
        const float flat = std::sqrt(d.x * d.x + d.y * d.y), eye = std::atan2(d.x, d.y);
        const bool seen = check && flat > 1 && flat < 12;
        if (seen) {
            score = std::clamp(score + std::cos(-raw - eye) - std::cos(raw - eye), -600.f, 600.f);
            if ((score < -300 && !flipped) || (score > 300 && flipped)) {
                flipped = !flipped;
                note("HEADING flipped=%d", flipped);
            }
        }
        const float h = flipped ? raw : -raw;
        if (seen && t - said > 10000) {
            said = t;
            note("HEADING game=%.0f camera=%.0f", h * 180 / kPi, eye * 180 / kPi);
        }
        return h;
    }
};

// The people around the player. Asking everyone whether they are shooting took 1 ms per frame with 300 people, so only armed ones are
// asked, and each person's weapon is checked every four frames.
class Crowd {
    struct Ped {
        Entity e;
        uint32_t gun = 0;
        bool shooting = false;
        bool armed() const { return gun && gun != 0xA2FB1CAE; }  // 0xA2FB1CAE: bare hands
    };
    std::vector<Entity> list = std::vector<Entity>(600);
    std::vector<Ped> peds;
    uint32_t frame = 0;

    void refresh(Entity me) {
        const double t = now();
        const int n = std::clamp(vhWorld(0, list.data(), int(list.size())), 0, int(list.size()));
        std::unordered_map<uint64_t, Ped> old;
        for (auto& p : peds) old[p.e.a ^ p.e.b * 31] = p;
        peds.clear();
        for (int i = 0; i < n; i++) {
            if (list[i] == me) continue;
            Ped p{list[i]};
            if (auto k = old.find(p.e.a ^ p.e.b * 31); k != old.end() && k->second.e == p.e)
                p = k->second;
            else
                p.gun = weaponOf(p.e);
            peds.push_back(p);
        }
        slowest = std::max(slowest, now() - t);
    }

public:
    int found = 0;       // already shooting when we noticed their weapon: a shot may have been missed, the game played it
    double slowest = 0;  // ms, for the log
    size_t size() const { return peds.size(); }
    size_t armed() const {
        return std::count_if(peds.begin(), peds.end(), [](const Ped& p) { return p.armed(); });
    }
    void compare() const {  // under ViceHook: does our own reading of the list, used under VISE, give the same result?
        std::vector<Entity> a(2000), b(2000);
        const int n = vhWorld(0, a.data(), 2000), m = pedsHere(0, b.data(), 2000);
        a.resize(std::clamp(n, 0, 2000));
        b.resize(std::clamp(m, 0, 2000));
        const auto both = std::count_if(a.begin(), a.end(), [&](const Entity& e) { return std::find(b.begin(), b.end(), e) != b.end(); });
        note("PEDS vicehook=%d ours=%d common=%d", n, m, int(both));
    }
    template <class Fire>
    void run(Entity me, Fire fire) {  // calls fire(ped) for every new shot
        if (frame++ % 30 == 0) refresh(me);
        for (size_t i = 0; i < peds.size(); i++) {
            Ped& p = peds[i];
            bool fresh = false;
            if ((i + frame) % 4 == 0) {
                const bool before = p.armed();
                p.gun = weaponOf(p.e);
                fresh = p.armed() && !before;
            }
            const bool s = p.armed() && yes(kShooting, p.e);
            if (s && !p.shooting) {
                found += fresh;
                fire(p.e);
            }
            p.shooting = s;
        }
    }
};

class Game {
    // What is seen in this frame
    std::shared_ptr<const Options> o;
    double t = 0;
    float gap = 0;  // ms since the previous frame
    Entity me, skip;
    Vec3 body, head;  // head: where the player listens from
    float heading = 0;
    bool scene = false, live = false;  // scene: cutscene; live: our sounds are playing
    uint32_t held = 0;                 // the player's weapon
    const Weapon* gun = nullptr;       // our sound for it
    int raysBefore = 0;

    Facing facing;
    Crowd crowd;
    const bool ok;  // this is the supported game version
    bool on = true, keyDown = true, iShot = false;
    double last = now(), lastFar = -1e9;

    // Bullets in flight, read at most once per frame
    Round flying[256];
    int flyingN = -1;
    struct Late {  // a shot whose bullet is not visible yet
        Job j;
        Entity shooter;
        double t = 0;
    };
    std::vector<Late> waiting;
    struct Aim {
        Vec3 dir;
        double t = -1e9;
    };
    std::unordered_map<uint64_t, Aim> aims;  // last known direction of each shooter

    // For the log
    struct Counts {
        int shots = 0, unseen = 0, dropped = 0, walled = 0, bullets = 0, late = 0, lost = 0;
    } count;
    double lastShot = -1e9, refusal = 0, missAt = 0;
    struct Period {
        double since = now(), work = 0;
        int frames = 0, rays = 0;
        float worst = 0;
    } period;

    void listener() {
        body = coords(me) + Vec3{0, 0, .7f};
        // In a cutscene the displayed camera leaves the gameplay camera. Listen from it, not from the character, who may be in another
        // room.
        const Vec3 shown = call<Vec4>(kShownCam).xyz(), usual = call<Vec4>(kGameCam).xyz();
        const bool film = len(shown) > 1 && len(usual) > 1 && len(shown - usual) > 1.5f && len(shown - body) < 1500;
        if (film != scene) note("CAMERA cutscene=%d distance_m=%.1f", film, len(shown - body));
        scene = film;
        head = scene ? shown : body;
        heading = facing.at(call<Vec4>(scene ? kShownRot : kCamRot, 2).z, usual, body, !scene, t);
    }

    // A ray that ignores poles, foliage and people. Returns the distance to the wall, or -1.
    static float solid(Vec3 a, Vec3 b, float slack, Entity skip) {
        const Vec3 d = b - a;
        const float l = len(d);
        if (l < .02f) return -1;
        bool wall;
        const RayHit r = ray(a, d * (1 / l), l, wall, skip);
        return r.hit && wall && r.dist < l - slack ? r.dist : -1;
    }
    static float matter(Vec3 a, Vec3 b, int most, Entity skip) {  // matter between two points, using at most this many rays
        const int from = g_rays;
        return massBetween(
            [&](Vec3 o_, Vec3 d, float l) {
                RayHit r;
                if (g_rays - from >= most) return r;
                bool wall;
                r = ray(o_, d, l, wall, skip);
                r.hit = r.hit && wall;
                return r;
            },
            a, b);
    }

    void obstacles(Job& j, Entity shooter) {  // the direct path to the shooter, in the game at this very moment
        const int before = g_rays, most = std::clamp(int(o->budget) + 100 - (before - raysBefore), 30, 110);
        j.path = findPath([&](Vec3 a, Vec3 b) { return g_rays - before > most ? 0.f : solid(a, b, .05f, shooter); }, head, j.from);
        if (j.path.reach() >= .98f) return;
        const int from = g_rays;
        if (const float m = matter(head, j.from, 60, shooter); m > 0) j.path.mass = m;
        const Muffle f = throughWall(j.path.mass, o->s.walls);
        note("WALLS n=%d dist=%.0f mass=%.0f cutoff_hz=%.0f gain_db=%.1f visible=%.2f detour=%.1f reach=%.2f rays=%d", j.n, j.dist,
             j.path.mass, f.hz, 20 * std::log10(f.gain), j.path.visible, j.path.detour, j.path.reach(), g_rays - from);
    }
    bool nearMe(Job& j, Entity shooter) {  // does the bullet pass close enough to be heard, and where does it stop?
        const Vec3 m = head - j.muzzle;
        const float x = dot(m, j.dir), miss = len(m - j.dir * x), far_ = std::min(400.f, x + 60);
        if (x < 1 || miss > 30) return false;
        const Vec3 from = j.muzzle + j.dir * .3f;
        const float stop = solid(from, from + j.dir * far_, 0, shooter);
        j.reach = .3f + (stop >= 0 ? stop : far_);
        if (j.reach <= 1) return false;
        // Is there a wall between the listener and the origin of the crack? Three rays; if all are blocked, measure the matter.
        const auto at = [&](float off) { return j.muzzle + j.dir * std::clamp(x - .5f * miss + off, .3f, std::max(.3f, j.reach - .2f)); };
        j.probed = true;
        j.open = false;
        for (float off : {0.f, -1.5f, 1.5f}) j.open = j.open || len(at(off) - head) < .3f || solid(head, at(off), .1f, shooter) < 0;
        if (j.open) return true;
        j.mass = matter(head, at(0), 20, shooter);
        // Behind a wall there is no crack. A window lets a muffled one through.
        const bool glass = j.mass > 0 && j.mass < 40;
        count.walled += !glass;
        return glass;
    }
    bool findRound(Job& j) {
        if (flyingN < 0) flyingN = rounds(flying, 256);
        return roundOf(flying, flyingN, j.from, head, j.muzzle, j.dir);
    }
    // Where are they aiming? Half of the time the bullet is not visible yet, so the recent direction is kept. Otherwise the tone of
    // their weapon would change from one shot to the next.
    static uint64_t nameOf(Entity p) { return p.a ^ p.b * 0x9E3779B97F4A7C15ull; }
    void remember(Entity p, Vec3 dir) {
        if (aims.size() > 200) std::erase_if(aims, [&](const auto& a) { return t - a.second.t > 3000; });
        if (aims.size() < 400) aims[nameOf(p)] = {dir, t};
    }
    void aim(Job& j, Entity p) {
        const auto a = aims.find(nameOf(p));
        j.aimed = a != aims.end() && t - a->second.t < 3000;
        if (j.aimed) j.aim = a->second.dir;
    }

    void shot(Entity p) {
        const bool mine = p == me;
        const Vec3 from = mine ? body : coords(p) + Vec3{0, 0, .6f};
        const float dist = len(from - head);
        if (dist > o->range) return;
        lastShot = t;
        const uint32_t hash = mine ? held : weaponOf(p);
        const bool quiet = yes(kSilenced, p);
        const Weapon* sound = mine ? gun : gunFor(hash, *o);
        const bool ours = mine ? sound && live : claim(t, hash, sound && live);
        const auto known = gameGuns().find(hash);
        note("SHOT n=%d mine=%d weapon=%08x (%s) sound=%s suppressed=%d dist=%.1f frame_ms=%.1f ours=%d heading=%.0f bullet_gap_ms=%.0f",
             ++count.shots, mine, hash, known == gameGuns().end() ? "unknown" : known->second.name, sound ? sound->id.c_str() : "game",
             quiet, dist, gap, ours, heading * 180 / kPi, sound ? hitGap(sound->gun, dist) * 1000 : 0.f);
        if (!ours) return;

        Job j;
        j.n = count.shots;
        j.seed = uint32_t(count.shots);
        j.g = std::make_shared<Group>();
        j.g->at = t;
        j.gun = sound;
        j.mine = mine && !scene;
        j.me = {head, heading, o->wide};
        j.from = from;
        j.dist = dist;
        j.ground = o->ground;
        j.s = settingsFor(*o, sound->id, hash, quiet);
        if (t - lastFar < 200) j.s.distant *= .65f;  // in bursts the tails add up, so each one is a little quieter
        lastFar = t;
        j.s.crack *= .7f * (.6f + .4f * smooth(10, 90, dist));  // close shooter: the gun dominates; distant shooter: the crack comes first

        const int budget = int(o->budget);
        bool wait = false;
        if (j.mine) {
            if (yes(kUnderWater, me)) j.s.underwater = 1;
            j.aim = {std::sin(heading), std::cos(heading), 0};
            j.aimed = true;
            around(head, skip, budget, t);
        } else {  // the path to the shooter, and a few walls around them
            if (g_rays - raysBefore < budget) around(head, skip, budget / 2, t);
            obstacles(j, p);
            if (g_rays - raysBefore < budget) {
                std::vector<Seen> v;
                const bool again = fresh(from, 4, t);
                if (!again) g_spots.push_back({from, t});
                scan(from, p, budget / (again ? 15 : 5), v, again ? 100000 : 0);
                hand(v);
            }
            if (!mine && o->s.crack + o->s.whizz > 0 && g_rounds) {
                wait = !findRound(j);
                if (!wait) {
                    count.bullets++;
                    remember(p, j.dir);
                    j.bullet = nearMe(j, p);
                }
            }
        }
        if (!j.mine) aim(j, p);
        j.horizon = g_horizon;
        if (wait) waiting.push_back({j, p, t});
        if (!g_queue.add(std::move(j))) {
            count.dropped++;
            giveBack(t, hash);
        }
    }
    void lateBullets() {  // the bullet was not in the list yet: the crack starts as soon as it is seen
        for (size_t k = 0; k < waiting.size();) {
            Late& w = waiting[k];
            const bool seen = w.t != t && t - w.t <= 70 && findRound(w.j), over = t - w.t > 70;
            if (seen) {
                count.late++;
                remember(w.shooter, w.j.dir);
                if (nearMe(w.j, w.shooter)) {
                    Job c = w.j;
                    c.step = Job::CrackOnly;
                    c.bullet = true;
                    c.me = {head, heading, o->wide};
                    c.g = std::make_shared<Group>();
                    c.g->at = w.t;
                    g_queue.add(std::move(c));
                }
            }
            count.lost += over;
            if (!seen && !over) {
                k++;
                continue;
            }
            if (k + 1 < waiting.size()) waiting[k] = std::move(waiting.back());
            waiting.pop_back();
        }
    }

    void key() {
        DWORD owner = 0;
        if (!vhTestKey) GetWindowThreadProcessId(GetForegroundWindow(), &owner);
        const bool down = vhTestKey ? vhTestKey() : owner == GetCurrentProcessId() && (GetAsyncKeyState(VK_END) & 0x8000);
        if (down && !keyDown && ok) {
            on = !on;
            note("OUR_SOUNDS %d", on);
        }
        keyDown = down;
    }
    void unseenShots() {  // the player's shot sound was refused but we saw no shot: a silent shot, worth logging
        if (const double r = g_lastRefusal; r != refusal) refusal = missAt = r;
        if (!missAt || t - missAt <= 120) return;
        if (std::fabs(lastShot - missAt) > 150) {
            count.unseen++;
            note("UNSEEN_SHOT");
        }
        missAt = 0;
    }
    void report() {  // every 5 seconds, for the log
        size_t walls = 0, blocks = 0;
        if (std::shared_lock l(g_mapLock, std::try_to_lock); l) {
            walls = g_map.patches();
            blocks = g_map.size();
        }
        int used = -1, all = -1;
        handles(used, all);
        std::vector<float> far_;
        int shut = 0;
        for (float d : g_horizon.dist) {
            if (d > 0) far_.push_back(d);
            shut += d < 0;
        }
        std::sort(far_.begin(), far_.end());
        const auto at = [&](size_t k) { return far_.empty() ? 0.f : far_[k]; };
        note("STATUS fps=%.1f worst_frame_ms=%.1f work_ms_per_frame=%.3f list_ms=%.2f rays=%d worst_frame_rays=%d "
             "handles=%d/%d walls=%zu small=%zu blocks=%zu shots=%d unseen=%d dropped=%d refused=%u refused_others=%u "
             "left_to_game=%u voices=%d peak=%.2f crack_peak=%.2f no_echo=%d behind_wall=%d bullets_seen=%d late=%d "
             "lost=%d "
             "peds=%zu armed=%zu surprised=%d horizon=%zu/48 blocked=%d near=%.0f middle=%.0f far=%.0f",
             period.frames * 1000 / (t - period.since), period.worst, period.work / period.frames, crowd.slowest, g_rays, period.rays, used,
             all, walls, g_sieve.tiny, blocks, count.shots, count.unseen, count.dropped, g_refused.load(), g_refusedTheirs.load(),
             g_leftToGame.load(), g_voices.load(), g_peak.exchange(0), g_crackPeak.exchange(0), g_noRoom.load(), count.walled,
             count.bullets, count.late, count.lost, crowd.size(), crowd.armed(), crowd.found, far_.size(), shut, at(0), at(far_.size() / 2),
             at(far_.empty() ? 0 : far_.size() - 1));
        if (g_vise)
            note("VISE refused_natives=%u", g_viseRefused);
        else
            crowd.compare();
        period = {};
        crowd.slowest = 0;
        g_rays = 0;
    }

public:
    explicit Game(bool ok) : ok(ok) {}
    void frame() {
        t = now();
        gap = float(t - last);
        last = t;
        period.frames++;
        period.worst = std::max(period.worst, gap);
        o = g_options;
        key();
        me = call<Entity>(kPlayer);
        if (!me) {
            g_cut = false;
            return;
        }
        const Entity car = call<Entity>(kVehicle, me, 0);
        skip = car ? car : me;
        listener();
        // Weapons without a replacement (rocket launcher, stun gun, vehicle guns...) keep the game's sound. The others are not affected.
        held = weaponOf(me);
        gun = gunFor(held, *o);
        live = on && ok && g_audio && !weapons.empty();
        g_cutMine = live && gun;
        g_cut = live;
        flyingN = -1;
        raysBefore = g_rays;

        const bool firing = yes(kShooting, me);
        if (firing && !iShot) shot(me);
        iShot = firing;
        if (o->npcs > 0) crowd.run(me, [&](Entity p) { shot(p); });
        g_cutTheirs = o->npcs > 0;
        lateBullets();
        farNow(t, heading);
        unseenShots();

        period.rays = std::max(period.rays, g_rays - raysBefore);
        period.work += now() - t;
        if (g_log && t - period.since > 5000) report();
    }
};

static std::atomic<double> g_alive;
// Never destroyed: when the game closes, Windows has already stopped the threads
static auto& g_threads = *new std::vector<std::thread>;
static void watch() {  // every 20 ms, away from the game thread
    for (int k = 0; !g_stop; k++) {
        g_paused = now() - g_alive > 350;  // pause menu: the game stops calling mods, so go silent and resume later
        try {
            freeDone();
            saveChanges(false);
            if (k % 25 == 0) {
                watchOptions();
                const auto o = g_options.load();
                g_volume = o->volume;
                g_bass = o->bass;
                writeLog();
            }
        } catch (const std::exception& e) {
            note("ERROR watch: %s", e.what());
        }
        Sleep(20);
    }
}
static void run() {
    note("READY version=%u base=%p", vhVersion(), (void*)g_base);
    const bool sounds = loadWeapons(g_dir / BGS_NAME / "sounds");
    note("WEAPONS %zu", weapons.size());
    watchOptions();  // after the weapons: per-weapon settings need their names
    if (sounds) openCut();
    openPeds();
    note("PEDS %s", g_pedList ? "list found" : "list not found");
    openRounds();
    note("BULLETS %s", g_rounds ? "ok" : "list not found: no crack");
    openReader();
    note("RAYS %s", g_reads ? "direct reading" : "native: every hit takes a handle");
    note("MUTE %s", g_hook ? "ok" : "failed: game sounds");
    if (g_vise) note("PAGE %s", menu::install() ? "ok" : "not available: settings in the .ini only");
    g_alive = now();
    g_threads.emplace_back(watch);
    if (g_hook) {
        const int cores = int(std::thread::hardware_concurrency());
        for (int k = std::clamp(cores - 3, 2, 5); k > 0; k--) g_threads.emplace_back(worker);
        if (vhTestMix)
            g_audio = true;
        else
            g_threads.emplace_back(audioThread);
    }
    static Game game(g_hook != 0);
    for (int faults = 0;;) {
        g_alive = now();
        vhWait(0);
        if (g_viseLost) return;
        try {
            game.frame();
        } catch (const std::exception& e) {
            if (faults++ < 20) note("ERROR frame: %s", e.what());
        }
    }
}
static void leaving() {  // mods are being reloaded: give the game its sounds back and stop everything before this DLL is unloaded
    static std::atomic<bool> gone;
    if (gone.exchange(true)) return;
    closeCut();
    g_queue.stop();
    for (auto& t : g_threads) t.join();
    g_threads.clear();
    saveChanges(true);
    note("END");
    writeLog();
}

// Who is running us? ViceHook calls scriptRegister and, since 0.13, vise_plugin_init too; VISE only calls the latter. The first one to
// start keeps control, so that sounds never play twice.
enum { kFree, kByViceHook, kByVise };
static std::atomic<int> g_owner;
static bool own(int who) {
    int nobody = kFree;
    return g_owner.compare_exchange_strong(nobody, who);
}
static void (*g_rest)(DWORD);  // ViceHook's scriptWait, even if VISE takes over first
static void startViceHook() {
    if (own(kByViceHook)) {
        vhUnload(g_me, leaving);
        g_base = (uint8_t*)vhBase();
        if (g_base) run();
    }
    for (;;) g_rest(1000);
}
static void startVise(void*) {
    while (!(g_base = (uint8_t*)vhBase()) && !g_viseLost) vhWait(500);
    if (g_base) run();
}

BOOL APIENTRY DllMain(HMODULE me, DWORD why, LPVOID) {
    if (why == DLL_PROCESS_ATTACH) {
        g_me = me;
        wchar_t p[MAX_PATH] = {};
        GetModuleFileNameW(me, p, MAX_PATH);
        g_dir = std::filesystem::path(p).parent_path();
        if (g_dir.filename() == L".vise-hot")
            g_dir = g_dir.parent_path();  // VISE loads a copy from there; the sounds are next to the original
        std::error_code e;
        if (const auto log = g_dir / BGS_NAME L".log"; std::filesystem::exists(log, e)) g_log = _wfsopen(log.c_str(), L"w", _SH_DENYNO);
        now();  // the log's clock starts here
        if (openViceHook()) {
            g_rest = vhWait;
            vhRegister(me, startViceHook);
        } else
            vhUnregister = nullptr;
    }
    if (why == DLL_PROCESS_DETACH) {
        if (vhUnregister) vhUnregister(g_me);
        if (g_log) fclose(g_log);
        g_log = nullptr;
    }
    return TRUE;
}

extern "C" __declspec(dllexport) int vise_plugin_init(const ViseHost* host, ViseInfo* info) {
    // VISE passes an empty structure, size included: filling it is up to the plugin
    if (!host || !info || host->major != 1) return 2;
    *info = {sizeof *info, 1, 6, {"BGS - Better Gun Sounds", 23}, {"1.0", 3}, {"BGS", 3}};
    HMODULE from = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)host->native, &from);
    if (vhRegister && from == g_vh) return kViseOk;  // the real ViceHook, which also supports VISE plugins: scriptRegister is enough
    note("VISE interface=%d.%d size=%u", host->major, host->minor, host->size);
    if (host->minor < 6 || host->size < sizeof(ViseHost)) return kViseTooOld;
    if (!own(kByVise)) return kViseOk;
    if (vhUnregister) vhUnregister(g_me);
    useVise(host);
    ViseHandle h;
    const int r = host->script(host->ctx, startVise, nullptr, &h);
    note("VISE script=%d", r);
    return r;
}
extern "C" __declspec(dllexport) void vise_plugin_shutdown(const ViseHost*) {
    if (g_owner == kByVise) leaving();
}

extern "C" __declspec(dllexport) void mixForTest(float* out, int frames) { mixInto(out, frames); }  // for an off-game test program
