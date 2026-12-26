// Weapons: recordings, blast and bullet of each type.
#pragma once
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include "render.h"

namespace gs {

struct Weapon {
    std::string id, name;
    std::vector<Sample> takes;
    std::vector<const Sample*> refs;
    Sample tail;
    bool hasTail = false;
    int tailFrom = -1;
    Blast blast;
    Ballistics gun;
};
inline std::vector<Weapon> weapons;
inline const std::vector<const Sample*>& allTails() {
    static const std::vector<const Sample*> v = [] {
        std::vector<const Sample*> t;
        for (auto& w : weapons)
            if (w.hasTail) t.push_back(&w.tail);
        return t;
    }();
    return v;
}  // call only after loadWeapons

inline bool readWav(const std::filesystem::path& p, Sample& s) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::string d((std::istreambuf_iterator<char>(f)), {});
    if (d.size() < 44 || d.compare(0, 4, "RIFF")) return false;
    size_t o = 12;
    int bits = 0;
    while (o + 8 <= d.size()) {
        uint32_t n;
        std::memcpy(&n, &d[o + 4], 4);
        const char* c = &d[o] + 8;
        if (o + 8 + n > d.size()) return false;
        if (!d.compare(o, 4, "fmt ") && n >= 16) {
            uint16_t ch, b;
            uint32_t r;
            std::memcpy(&ch, c + 2, 2);
            std::memcpy(&r, c + 4, 4);
            std::memcpy(&b, c + 14, 2);
            s.channels = ch;
            s.rate = float(r);
            bits = b;
        } else if (!d.compare(o, 4, "data") && bits == 16) {
            s.data.resize(n / 2);
            for (size_t i = 0; i < n / 2; i++) {
                int16_t v;
                std::memcpy(&v, c + i * 2, 2);
                s.data[i] = v / 32768.f;
            }
        }
        o += 8 + n + (n & 1);
    }
    return !s.data.empty() && (s.channels == 1 || s.channels == 2) && s.rate > 0;
}

// The recorded tails all lean to one side (3 to 9 dB at the start), and that side would follow the listener's ears when turning. This
// evens out the two channels over time and keeps their small differences, which give the width.
inline void centre(Sample& s) {
    if (s.channels != 2) return;
    const int n = s.frames(), h = std::max(1, int(s.rate * .01f)), m = n / h + 1;
    std::vector<double> e[2];
    for (int c = 0; c < 2; c++) {
        e[c].assign(m, 0);
        for (int i = 0; i < n; i++) e[c][i / h] += double(s.data[size_t(i) * 2 + c]) * s.data[size_t(i) * 2 + c];
    }
    std::vector<float> g[2];
    for (int c = 0; c < 2; c++) g[c].resize(m + 1);
    for (int k = 0; k <= m; k++) {
        double a[2] = {1e-9, 1e-9};
        for (int j = std::max(0, k - 4); j < std::min(m, k + 5); j++) a[0] += e[0][j], a[1] += e[1][j];
        for (int c = 0; c < 2; c++) g[c][k] = float(std::clamp(std::sqrt((a[0] + a[1]) / 2 / a[c]), .25, 30.));
    }
    for (int i = 0; i < n; i++)
        for (int c = 0; c < 2; c++) {
            const int k = i / h;
            const float f = float(i % h) / h;
            s.data[size_t(i) * 2 + c] *= g[c][k] * (1 - f) + g[c][k + 1] * f;
        }
}

inline bool loadWeapons(const std::filesystem::path& folder) {
    std::map<std::string, float> lvl;
    {
        std::ifstream f(folder / "levels.txt");
        std::string n;
        float g;
        while (f >> n >> g) lvl[n] = g;
    }
    const char* fam[][2] = {{"pistol", "Pistol"}, {"revolver", "Revolver"}, {"smg", "SMG"}, {"shotgun", "Shotgun"},
                            {"rifle", "Rifle"},   {"sniper", "Sniper"},     {"lmg", "LMG"}};
    // Same order as the types above
    const Blast blasts[] = {{.045f, .004f, .8f, .8f, .75f, .042f, 1, 5, -4, 1}, {.06f, .006f, 1, 1.1f, 1.1f, .048f, 1, 4, 0},
                            {.04f, .004f, .75f, .8f, .7f, .045f, 1, 3, -2},     {.09f, .009f, 1, 1.4f, 2, .070f, 1.15f, 0, 0},
                            {.065f, .006f, 1, 1, 1, .058f, 1.1f, 0, 0},         {.09f, .010f, 1.1f, 1.3f, 4.5f, .075f, 1.2f, 0, 0},
                            {.07f, .007f, 1, 1.15f, 1.2f, .060f, 1.1f, 0, 0}};
    // Typical bullets of each weapon type: speed, slowdown, diameter, length, mass, penetration, pellets, spread
    const Ballistics guns[] = {{365, .0025f, .0090f, .015f, .0080f, .6f, 1, .5f},  {440, .0022f, .0091f, .016f, .0102f, .8f, 1, .5f},
                               {400, .0025f, .0090f, .015f, .0080f, .6f, 1, .6f},  {400, .0090f, .0084f, .0084f, .0035f, .35f, 9, 2.2f},
                               {900, .0011f, .0057f, .023f, .0040f, 1.5f, 1, .4f}, {850, .0007f, .0078f, .033f, .0113f, 3, 1, .1f},
                               {840, .0009f, .0078f, .029f, .0095f, 2, 1, .6f}};
    for (auto& f : fam)
        for (char c = 'A'; c <= 'C'; c++) {
            Weapon w;
            w.blast = blasts[&f - fam];
            w.gun = guns[&f - fam];
            w.id = std::string(f[0]) + "_" + c;
            w.name = std::string(f[1]) + " " + c;
            for (int i = 1; i <= 4; i++) {
                Sample s;
                std::string n = w.id + "_shot" + char('0' + i);
                if (readWav(folder / (n + ".wav"), s)) {
                    s.gain = lvl.count(n) ? lvl[n] : 1;
                    w.takes.push_back(s);
                }
            }
            if (w.takes.empty()) continue;
            w.hasTail = readWav(folder / (w.id + "_tail.wav"), w.tail);
            // Same perceived level for every tail (from 0.35 to 1.2 s, after the gunshot itself), then scaled per weapon
            if (w.hasTail) {
                Sample& t = w.tail;
                centre(t);
                const int i0 = int(t.rate * .35f), i1 = std::min(t.frames(), int(t.rate * 1.2f));
                double e = 0;
                for (int i = i0; i < i1; i++)
                    for (int c = 0; c < t.channels; c++)
                        e += double(t.data[size_t(i) * t.channels + c]) * t.data[size_t(i) * t.channels + c];
                t.gain = 0.00095f * w.blast.tail / float(std::sqrt(e / std::max(1, (i1 - i0) * t.channels)) + 1e-6);
            } else
                for (int i = int(weapons.size()) - 1; i >= 0; i--)
                    if (weapons[i].hasTail && !weapons[i].id.compare(0, strlen(f[0]) + 1, std::string(f[0]) + "_")) {
                        w.tailFrom = i;
                        break;
                    }
            weapons.push_back(std::move(w));
        }
    // The tail of sniper A dies out in one second, too short outdoors: it uses the one of sniper B.
    for (auto& w : weapons)
        if (w.id == "sniper_A")
            for (size_t i = 0; i < weapons.size(); i++)
                if (weapons[i].id == "sniper_B" && weapons[i].hasTail) w.tailFrom = int(i);
    for (auto& w : weapons)
        for (auto& t : w.takes) w.refs.push_back(&t);
    return !weapons.empty();
}

}  // namespace gs
