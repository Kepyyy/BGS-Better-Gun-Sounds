#pragma once
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <unordered_map>
#include "../moteur/armes.h"
#include "../moteur/tables_jeu.h"
#include "vise.h"

constexpr int kPerGun = 10;
struct Options {
    Settings s;
    float volume = .39f, bass = -5;
    float npcs = 1, range = 600, budget = 300, ground = .05f, wide = 1;
    float quietVolume = .7f, quietBody = .15f, quietBright = 12;
    std::unordered_map<std::string, std::array<float, kPerGun>>
        per;
    std::unordered_map<uint32_t, std::string> guns;
};

struct Key {
    const char *name, *old;
    float lo, hi;
    float& (*at)(Options&);
};
#define AT(field) [](Options& o) -> float& { return o.field; }
static constexpr Key kKeys[] = {
    {"suppressed_volume", "volume_silencieux", 0, 3, AT(quietVolume)},
    {"suppressed_thump", "grave_silencieux", 0, 2, AT(quietBody)},
    {"suppressed_treble", "brillance_silencieux", -18, 24, AT(quietBright)},
    {"suppressed_gas", "souffle_silencieux", 0, 3, AT(s.breath)},
    {"suppressed_body", "corps_silencieux", 0, 2, AT(s.hush)},
    {"shot", "tir", 0, 3, AT(s.shot)},
    {"thump", "grave", 0, 2, AT(s.body)},
    {"punch", "punch", 0, 1, AT(s.punch)},
    {"treble", "brillance", -18, 12, AT(s.bright)},
    {"snap", "claquant", 0, 2, AT(s.snap)},
    {"volume", "volume", 0, 3, AT(volume)},
    {"bass", "basses", -24, 12, AT(bass)},
    {"stereo_width", "largeur", 0, 2, AT(wide)},
    {"echo", "echo", 0, 3, AT(s.echo)},
    {"reverb", "reverb", 0, 3, AT(s.reverb)},
    {"reverb_length", "duree", .2f, 3, AT(s.length)},
    {"tail", "queue", 0, 3, AT(s.tail)},
    {"distant", "lointain", 0, 5, AT(s.distant)},
    {"distant_length", "lointain_duree", 1, 15, AT(s.distantTime)},
    {"ground_echo", "sol_dehors", 0, 1, AT(ground)},
    {"muffle_distance", "etouffement_air", 0, 3, AT(s.air)},
    {"muffle_walls", "etouffement_murs", 0, 3, AT(s.walls)},
    {"muffle_echoes", "etouffement_rebonds", 0, 3, AT(s.wear)},
    {"crack", "craquement", 0, 3, AT(s.crack)},
    {"crack_body", "corps_craquement", 0, 3, AT(s.heft)},
    {"crack_treble", "brillance_craquement", -12, 12, AT(s.edge)},
    {"bullet_air", "air_des_balles", 0, 3, AT(s.whizz)},
    {"npc_shots", "personnages", 0, 1, AT(npcs)},
    {"max_distance", "portee", 20, 1000, AT(range)},
    {"ear_ringing", "oreilles", 0, 1, AT(s.ears)},
    {"rays_per_shot", "rayons_par_tir", 60, 800, AT(budget)},
};
#undef AT
enum Gun { kQuietVolume, kQuietBody, kQuietBright, kBreath, kHush, kShotLevel, kBody, kPunch, kBright, kSnap };

static std::filesystem::path g_dir;
static std::atomic<std::shared_ptr<const Options>> g_options{std::make_shared<const Options>()};

static std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}
static std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
static std::string gunName(const std::string& w) {
    static const char* const t[][2] = {
        {"pistol", "pistolet"}, {"smg", "mitraillette"}, {"shotgun", "pompe"}, {"rifle", "fusil"}, {"lmg", "mitrailleuse"}};
    const std::string low = lower(w);
    for (auto& n : t) {
        const size_t l = strlen(n[0]);
        if (!low.compare(0, l, n[0]) && (low.size() == l || low[l] == '_')) return n[1] + w.substr(l);
    }
    return w;
}
static bool isGun(const std::string& who) {
    if (who.size() == 8 && who.find_first_not_of("0123456789abcdef") == std::string::npos) return true;
    for (auto& w : weapons)
        if (const std::string id = lower(w.id); who == id || who == id.substr(0, id.rfind('_'))) return true;
    return false;
}
static float within(const Key& k, float x, const std::string& typed, std::string& problems) {
    const float v = std::clamp(x, k.lo, k.hi);
    if (v != x) {
        char m[96];
        snprintf(m, sizeof m, " - %s : %g ecrit, limite a %g", typed.substr(0, 40).c_str(), x, v);
        problems += m;
    }
    return v;
}
static bool readKey(Options& o, const std::string& typed, float x, std::string& problems) {
    for (auto& k : kKeys)
        if (typed == k.name || typed == k.old) {
            k.at(o) = within(k, x, typed, problems);
            return true;
        }
    for (int q = 0; q < kPerGun; q++)
        for (const char* name : {kKeys[q].name, kKeys[q].old}) {
            const std::string head = std::string(name) + "_";
            if (typed.size() <= head.size() || typed.compare(0, head.size(), head)) continue;
            const std::string who = lower(gunName(typed.substr(head.size())));
            if (!isGun(who)) return false;
            auto [i, fresh] = o.per.try_emplace(who);
            if (fresh) i->second.fill(NAN);
            i->second[q] = within(kKeys[q], x, typed, problems);
            return true;
        }
    return typed == "rayons_ms" || typed == "show_text" || typed == "texte";
}
static Options parse(std::istream& f, int& read, std::string& problems) {
    Options o;
    std::string line;
    while (std::getline(f, line)) {
        if (const size_t c = line.find_first_of(";#"); c != std::string::npos) line.resize(c);
        const size_t e = line.find('=');
        if (e == std::string::npos) continue;
        const std::string typed = trim(line.substr(0, e)), v = trim(line.substr(e + 1));
        bool gun = false;
        for (const char* head : {"weapon_", "arme_"})
            if (const size_t l = strlen(head); !typed.compare(0, l, head)) {
                o.guns[uint32_t(std::strtoul(typed.c_str() + l, nullptr, 16))] = gunName(v);
                gun = true;
            }
        if (gun) {
            read++;
            continue;
        }
        char* end;
        const float x = std::strtof(v.c_str(), &end);
        if (end == v.c_str() || !std::isfinite(x)) continue;
        if (readKey(o, typed, x, problems))
            read++;
        else
            problems += " - " + typed + " : inconnu";
    }
    return o;
}
static void watchOptions() {
    static std::filesystem::file_time_type stamp{};
    std::error_code e;
    auto path = g_dir / BGS_NAME L".ini";
    if (g_vise && !std::filesystem::exists(path, e)) path = g_dir.parent_path() / "mods" / BGS_NAME L".ini";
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
        snprintf(m, sizeof m, " %s=%g", k.old, k.at(o));
        all += m;
    }
    note("REGLAGES lus=%d%s par_arme=%zu%s", read, all.c_str(), o.per.size(), problems.c_str());
    g_options = std::make_shared<const Options>(std::move(o));
}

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
        s.volume = o.quietVolume;
        s.body = o.quietBody;
        s.bright = o.quietBright;
    }
    return s;
}
static const Weapon* gunFor(uint32_t hash, const Options& o) {
    std::string id;
    if (auto i = o.guns.find(hash); i != o.guns.end())
        id = i->second;
    else if (auto k = gameGuns().find(hash); k != gameGuns().end())
        id = k->second.sound;
    for (auto& w : weapons)
        if (w.id == id) return &w;
    return nullptr;
}
