// BGS - Better Gun Sounds.ini, reloaded whenever it changes, and changed by the settings page (menu.h).
#pragma once
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include "engine/weapons.h"
#include "engine/game_tables.h"
#include "ini_file.h"
#include "vise.h"

constexpr int kPerGun = 10;  // the first entries of the table below
struct Options {
    Settings s;
    float volume = .39f, bass = -5;  // applied to the final mix: the character of the shots does not change
    float npcs = 1, range = 600, budget = 300, ground = .05f, wide = 1;
    float quietVolume = .7f, quietBody = .15f, quietBright = 12;
    std::unordered_map<std::string, std::array<float, kPerGun>>
        per;                                         // weapon type, sound or weapon code -> its settings (NAN: same as the others)
    std::unordered_map<uint32_t, std::string> guns;  // weapon -> chosen sound
    Options() { s.bright = 3; }                      // like the .ini that comes with the mod
};

struct Key {
    const char* name;
    float lo, hi;
    float& (*at)(Options&);
};
#define AT(field) [](Options& o) -> float& { return o.field; }
static constexpr Key kKeys[] = {
    // Settings that can differ per weapon: SETTING_WEAPON = value, where WEAPON is a type (pistol), a sound (pistol_A) or a code
    // (5875B5DC). Same order as enum Gun; longest names first.
    {"suppressed_volume", 0, 3, AT(quietVolume)},
    {"suppressed_thump", 0, 2, AT(quietBody)},
    {"suppressed_treble", -18, 24, AT(quietBright)},
    {"suppressed_gas", 0, 3, AT(s.breath)},
    {"suppressed_body", 0, 2, AT(s.hush)},
    {"shot", 0, 3, AT(s.shot)},
    {"thump", 0, 2, AT(s.body)},
    {"punch", 0, 1, AT(s.punch)},
    {"treble", -18, 12, AT(s.bright)},
    {"snap", 0, 2, AT(s.snap)},  // only affects pistols (Blast::snap)
    // Settings for everything
    {"volume", 0, 3, AT(volume)},
    {"bass", -24, 12, AT(bass)},
    {"stereo_width", 0, 2, AT(wide)},
    {"echo", 0, 3, AT(s.echo)},
    {"reverb", 0, 3, AT(s.reverb)},
    {"reverb_length", .2f, 3, AT(s.length)},
    {"tail", 0, 3, AT(s.tail)},
    {"distant", 0, 5, AT(s.distant)},
    {"distant_length", 1, 15, AT(s.distantTime)},
    {"ground_echo", 0, 1, AT(ground)},
    {"muffle_distance", 0, 3, AT(s.air)},
    {"muffle_walls", 0, 3, AT(s.walls)},
    {"muffle_echoes", 0, 3, AT(s.wear)},
    {"crack", 0, 3, AT(s.crack)},
    {"crack_body", 0, 3, AT(s.heft)},
    {"crack_treble", -12, 12, AT(s.edge)},
    {"bullet_air", 0, 3, AT(s.whizz)},
    {"npc_shots", 0, 1, AT(npcs)},
    {"max_distance", 20, 1000, AT(range)},
    {"ear_ringing", 0, 1, AT(s.ears)},
    {"rays_per_shot", 60, 800, AT(budget)},
};
#undef AT
enum Gun { kQuietVolume, kQuietBody, kQuietBright, kBreath, kHush, kShotLevel, kBody, kPunch, kBright, kSnap };

static std::filesystem::path g_dir;
static std::atomic<std::shared_ptr<const Options>> g_options{std::make_shared<const Options>()};

using ini::lower, ini::trim;
static std::string soundName(const std::string& typed) {  // the id of that sound, whatever its case; "game" and others stay as typed
    for (auto& w : weapons)
        if (lower(w.id) == lower(typed)) return w.id;
    return typed;
}
static bool isGun(const std::string& who) {  // a weapon code, or a type or sound that we have
    if (who.size() == 8 && who.find_first_not_of("0123456789abcdef") == std::string::npos) return true;
    for (auto& w : weapons)
        if (const std::string id = lower(w.id); who == id || who == id.substr(0, id.rfind('_'))) return true;
    return false;
}
static float within(const Key& k, float x, const std::string& typed, std::string& problems) {
    const float v = std::clamp(x, k.lo, k.hi);
    if (v != x) {
        char m[96];
        snprintf(m, sizeof m, " - %s: %g written, limited to %g", typed.substr(0, 40).c_str(), x, v);
        problems += m;
    }
    return v;
}
static bool readKey(Options& o, const std::string& typed, float x, std::string& problems) {
    for (auto& k : kKeys)
        if (typed == k.name) {
            k.at(o) = within(k, x, typed, problems);
            return true;
        }
    for (int q = 0; q < kPerGun; q++) {
        const std::string head = std::string(kKeys[q].name) + "_";
        if (typed.size() <= head.size() || typed.compare(0, head.size(), head)) continue;
        const std::string who = lower(typed.substr(head.size()));
        if (!isGun(who)) return false;
        auto [i, fresh] = o.per.try_emplace(who);
        if (fresh) i->second.fill(NAN);
        i->second[q] = within(kKeys[q], x, typed, problems);
        return true;
    }
    return typed == "show_text";  // old setting, no effect
}
static Options parse(std::istream& f, int& read, std::string& problems) {
    Options o;
    std::string line;
    while (std::getline(f, line)) {
        if (const size_t c = line.find_first_of(";#"); c != std::string::npos) line.resize(c);
        const size_t e = line.find('=');
        if (e == std::string::npos) continue;
        const std::string typed = trim(line.substr(0, e)), v = trim(line.substr(e + 1));
        if (typed.starts_with("weapon_")) {
            o.guns[uint32_t(std::strtoul(typed.c_str() + strlen("weapon_"), nullptr, 16))] = soundName(v);
            read++;
            continue;
        }
        char* end;
        const float x = std::strtof(v.c_str(), &end);
        if (end == v.c_str() || !std::isfinite(x)) continue;
        if (readKey(o, typed, x, problems))
            read++;
        else
            problems += " - " + typed + ": unknown";
    }
    return o;
}
// Changes made in the settings page. They apply at once and are saved a moment later by the watch thread.
static std::mutex g_changesLock;
static std::vector<ini::Change> g_changes;  // not saved yet
static double g_changedAt;
static std::atomic<bool> g_saveFailed;

template <class F>
static void change(ini::Change c, F apply) {  // apply(options) does the same change in memory
    std::lock_guard l(g_changesLock);
    Options o = *g_options.load();
    apply(o);
    g_options = std::make_shared<const Options>(std::move(o));
    std::erase_if(g_changes, [&](const ini::Change& old) { return old.key == c.key; });
    g_changes.push_back(std::move(c));
    g_changedAt = now();
}

// VISE's installer moves the mod and its sounds from mods to plugins but leaves the .ini behind, so it is also read from there.
static std::filesystem::path iniPath() {
    std::error_code e;
    const auto path = g_dir / BGS_NAME L".ini", old = g_dir.parent_path() / "mods" / BGS_NAME L".ini";
    return g_vise && !std::filesystem::exists(path, e) && std::filesystem::exists(old, e) ? old : path;
}
// Reloads the file if it changed. If it is missing or empty, it is being saved: keep the settings and try again.
static void watchOptions() {
    static std::filesystem::file_time_type stamp{};
    std::lock_guard l(g_changesLock);
    if (!g_changes.empty()) return;  // the file is about to change: reading it now would undo them
    std::error_code e;
    const auto path = iniPath();
    const auto s = std::filesystem::last_write_time(path, e);
    if (e || s == stamp) return;
    std::stringstream text;
    if (std::ifstream f(path, std::ios::binary); !f || !(text << f.rdbuf())) return;
    stamp = s;
    int read = 0;
    std::string problems;
    Options o = parse(text, read, problems);
    std::string all;
    for (auto& k : kKeys) {
        char m[64];
        snprintf(m, sizeof m, " %s=%g", k.name, k.at(o));
        all += m;
    }
    note("SETTINGS read=%d%s per_weapon=%zu%s", read, all.c_str(), o.per.size(), problems.c_str());
    g_options = std::make_shared<const Options>(std::move(o));
}

static bool writeFile(const std::filesystem::path& path, const std::string& text) {  // the old file stays if anything goes wrong
    auto draft = path;
    draft += L".tmp";
    {
        std::ofstream f(draft, std::ios::binary);
        if (!f || !(f << text) || !f.flush()) return false;
    }
    if (MoveFileExW(draft.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(draft.c_str());
    return false;
}
static void saveChanges(bool atOnce) {
    std::vector<ini::Change> todo;
    {
        std::lock_guard l(g_changesLock);
        if (g_changes.empty() || (!atOnce && now() - g_changedAt < 400)) return;
        todo.swap(g_changes);
    }
    const auto path = iniPath();
    std::error_code e;
    std::stringstream text;
    bool ok = !std::filesystem::exists(path, e) && !e;  // no file: start a new one
    if (!ok)
        if (std::ifstream f(path, std::ios::binary); f) {
            text << f.rdbuf();
            ok = !f.bad();
        }
    if (ok) {
        std::string s = text.str();
        for (auto& c : todo) s = ini::apply(s, c);
        ok = writeFile(path, s);
    }
    g_saveFailed = !ok;
    note("SAVED changes=%zu ok=%d", todo.size(), ok);
    if (ok) return;
    std::lock_guard l(g_changesLock);  // try again later, unless the same setting has changed since
    for (auto& c : todo)
        if (std::none_of(g_changes.begin(), g_changes.end(), [&](const ini::Change& k) { return k.key == c.key; }))
            g_changes.push_back(std::move(c));
    g_changedAt = now() + 2000;
}

// The settings of one shot: the general ones, then the weapon type, then the sound, then the exact weapon.
static Settings settingsFor(const Options& all, const std::string& sound, uint32_t hash, bool quiet) {
    Options o;
    o.s = all.s;
    o.quietVolume = all.quietVolume;
    o.quietBody = all.quietBody;
    o.quietBright = all.quietBright;
    char code[16];
    snprintf(code, sizeof code, "%08x", hash);
    const std::string id = lower(sound);
    for (const std::string& who : {id.substr(0, id.rfind('_')), id, std::string(code)})
        if (auto i = all.per.find(who); i != all.per.end())
            for (int q = 0; q < kPerGun; q++)
                if (!std::isnan(i->second[q])) kKeys[q].at(o) = i->second[q];
    Settings s = o.s;
    s.volume = 1;
    s.suppressor = quiet;
    if (quiet) {
        s.volume = o.quietVolume;  // the whole shot, echoes included
        s.body = o.quietBody;
        s.bright = o.quietBright;
    }
    return s;
}
static const Weapon* gunFor(uint32_t hash, const Options& o) {  // null: the game keeps its sound
    std::string id;
    if (auto i = o.guns.find(hash); i != o.guns.end())
        id = i->second;
    else if (auto k = gameGuns().find(hash); k != gameGuns().end())
        id = k->second.sound;
    for (auto& w : weapons)
        if (w.id == id) return &w;
    return nullptr;
}
