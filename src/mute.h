// Mutes the game's gunshot when ours replaces it.
#pragma once
#include <intrin.h>
#include <unordered_map>
#include "game_bullets.h"

constexpr uint32_t kPlay = 0x4A7680, kFind = 0x4DD3550, kBank = 0x764E3A0 + 8, kCommon = 0x1DD4AE,
                   kShotName = 0xE391E9E5;  // name of the "shot" slot, the same for every weapon
static const uint8_t kPlayBytes[32] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xec, 0xe0, 3,    0,
                                       0,    0x80, 0xb9, 0xa4, 0,    0,    0,    0,    0x0f, 0x84, 0xe1, 0,    0,    0,    0x4c, 0x8d};
static const uint8_t kFindBytes[16] = {0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x20, 0x44, 0x89, 0xc7, 0x48, 0x89, 0xcb, 0xe8, 0x2e, 0xfe};
static int g_hook;
static std::atomic<int> g_inside;
static std::atomic<bool> g_cut, g_cutTheirs, g_cutMine;  // g_cutMine: the weapon in the player's hands has a replacement sound
static std::atomic<uint32_t> g_refused, g_refusedTheirs, g_leftToGame;
static std::atomic<double> g_lastRefusal;  // last time the player's own shot sound was refused, so a shot was fired
using PlayFn = uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t);
static PlayFn g_play;
using FindFn = const uint8_t* (*)(void*, uint32_t, uint32_t);
static FindFn g_find;

static uint32_t slotName(uint64_t id, bool& gun) {  // gun: the sheet belongs to a weapon (it has a "shot" slot)
    gun = false;
    __try {
        void* bank = *(void**)(g_base + kBank);
        const uint8_t* f = g_find && bank ? g_find(bank, (uint32_t)id, 0x31) : nullptr;
        const uint32_t k = id >> 32 & 0xFFFFF;
        uint32_t name = 0;
        if (f && k < *(const uint16_t*)(f + 5)) memcpy(&name, f + 7 + k * 12, 4);
        if (f)
            for (uint32_t i = 0, n = std::min<uint32_t>(*(const uint16_t*)(f + 5), 64); i < n; i++)
                if (*(const uint32_t*)(f + 7 + i * 12) == kShotName) {
                    gun = true;
                    break;
                }
        return name;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
// Other people: each of their shots plays one of the first four slots of the weapon's sheet at random, 5 to 7 ms after the frame of the
// shot, never two at once. The fifth slot, 0xE05074C0, is left alone.
static bool theirs(uint32_t name) { return name == 0x150B2893 || name == 0x4F485502 || name == 0xA1960D7D || name == 0xD19A5391; }

// The game's sound is the rule, ours the exception: a sound is refused only if it matches a shot we really play. With an unknown weapon,
// a missing sound or an unseen shooter, the game plays its own.
struct Fired {
    double t;
    uint32_t hash;
    bool ours, used;
};
struct Early {
    double t;
    uint32_t sheet;
    bool used;
};
static std::mutex g_firedLock;
static Fired g_fired[64];
static uint32_t g_firedN;
static Early g_early[16];
static uint32_t g_earlyN;
// Sound sheet -> weapons that played it, learned only when there is no doubt
static auto& g_sheets = *new std::unordered_map<uint32_t, std::unordered_map<uint32_t, int>>;
static float share(uint32_t sheet, uint32_t hash) {
    const auto i = g_sheets.find(sheet);
    if (i == g_sheets.end()) return .5f;
    int all = 0, mine = 0;
    for (auto& [h, n] : i->second) {
        all += n;
        if (h == hash) mine = n;
    }
    return all < 3 ? .5f : float(mine) / all;
}
static bool replaced(uint32_t sheet,
                     double t) {  // does this game sound match a shot we play? It starts 4 to 45 ms after the frame of the shot
    std::lock_guard l(g_firedLock);
    Fired* best = nullptr;
    float top = -1;
    bool sure = true;
    uint32_t only = 0;
    for (uint32_t k = g_firedN > 64 ? g_firedN - 64 : 0; k < g_firedN; k++) {
        Fired& f = g_fired[k & 63];
        if (f.used || t - f.t > 60) continue;
        if (!best)
            only = f.hash;
        else
            sure &= f.hash == only;
        if (const float s = share(sheet, f.hash); s > top + .001f) top = s, best = &f;
    }
    bool ours = false;
    if (best) {
        best->used = true;
        ours = best->ours;
        if (sure && g_sheets.size() < 500) g_sheets[sheet][best->hash]++;
    } else
        g_early[g_earlyN++ & 15] = {t, sheet, false};
    if (!ours) g_leftToGame++;
    return ours;
}
static bool claim(
    double t, uint32_t hash,
    bool ours) {  // someone fires. False: the game plays this shot (unknown weapon, or its sound already started one frame earlier)
    std::lock_guard l(g_firedLock);
    bool gone = false;
    for (Early& e : g_early)
        if (!e.used && e.t > 0 && t - e.t < 25 && share(e.sheet, hash) >= .3f) {
            e.used = gone = true;
            break;
        }
    if (!gone) g_fired[g_firedN++ & 63] = {t, hash, ours, false};
    return ours && !gone;
}
static void giveBack(double t, uint32_t hash) {
    std::lock_guard l(g_firedLock);
    for (Fired& f : g_fired)
        if (f.t == t && f.hash == hash && f.ours && !f.used) {
            f.ours = false;
            break;
        }
}  // we will not play this shot after all

struct Inside {  // while a game thread is in here, the DLL must stay loaded
    Inside() { g_inside++; }
    ~Inside() { g_inside--; }
};
static thread_local int t_left;  // inside a gunshot left to the game: its layers go through with it
static bool refuse(uint64_t id, bool& leave) {
    const bool mine = g_cutMine;
    if (uint32_t(id) == kCommon && mine) {
        g_refused++;
        return true;
    }
    bool gun;
    const uint32_t name = slotName(id, gun);
    if (name == kShotName) {
        leave = !mine;
        if (leave) return false;
        g_refused++;
        g_lastRefusal = now();
        return true;
    }
    if (!gun || !g_cutTheirs || !theirs(name)) return false;
    leave = !replaced(uint32_t(id), now());
    if (!leave) g_refusedTheirs++;
    return !leave;
}
static uint64_t playSound(uint64_t who, uint64_t id, uint64_t params, uint64_t d) {  // called in place of the game's function
    Inside in;
    bool leave = false;
    if (g_cut.load(std::memory_order_relaxed) && id >> 52 == 9 && !t_left && refuse(id, leave)) return 0;
    t_left += leave;
    const uint64_t r = g_play(who, id, params, d);
    t_left -= leave;
    return r;
}
static void openCut() {
    if (vhTestFind)
        g_find = vhTestFind;
    else if (!memcmp(g_base + kFind, kFindBytes, sizeof kFindBytes))
        g_find = (FindFn)(g_base + kFind);
    if (g_find) g_hook = vhHook(g_me, g_base + kPlay, (void*)playSound, (void**)&g_play, kPlayBytes, sizeof kPlayBytes);
}
static void closeCut() {
    g_cut = false;
    if (g_hook) vhUnhook(g_hook);
    g_hook = 0;
    for (const double t = now(); g_inside > 0 && now() - t < 200;) Sleep(0);
}
