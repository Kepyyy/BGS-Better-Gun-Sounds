// The settings page: Pause Menu > VISE Plugins > BGS - Better Gun Sounds. Everything the .ini can do, except the settings of one exact
// weapon or sound. VISE calls us from several threads: they only leave an action here, and the drawing thread does the work.
#pragma once
#include <xinput.h>
#include "settings.h"

namespace menu {

struct Row {
    const char* key;  // in the .ini
    const char* title;
    const char* help;
    double step;
    const char* unit = "";
};
static constexpr double kOnOff = 0;  // instead of a step

static const Row kMix[] = {
    {"volume", "Volume", "Volume of the whole mod.", .01},
    {"bass", "Bass", "Level of everything below 200 Hz.", 1, " dB"},
    {"stereo_width", "Stereo Width", "Separation between left and right. 0 is mono.", .05},
};
static const Row kGunshots[] = {
    {"shot", "Gunshot Level", "Level of the gunshot itself, without its echoes.", .05},
    {"thump", "Thump", "Low thump added to the gunshot.", .05},
    {"punch", "Punch", "Makes the gunshot denser.", .05},
    {"treble", "Treble", "Makes gunshots brighter or duller.", 1, " dB"},
    {"snap_pistol", "Pistol Snap", "Makes pistols sharper.", .05},
};
static const Row kSuppressed[] = {
    {"suppressed_volume", "Volume", "Volume of suppressed gunshots, echoes included.", .05},
    {"suppressed_thump", "Thump", "Low thump added to suppressed gunshots.", .05},
    {"suppressed_treble", "Treble", "Makes suppressed gunshots brighter or duller.", 1, " dB"},
    {"suppressed_gas", "Gas Hiss", "Hiss of the gas leaving the suppressor.", .05},
    {"suppressed_body", "Body", "Makes small suppressed guns sound fuller.", .05},
};
static const Row kEchoes[] = {
    {"echo", "Echo", "Sharp reflections from walls.", .05},
    {"reverb", "Reverb", "Sound of rooms and streets.", .05},
    {"reverb_length", "Reverb Length", "1 is the length computed from the real walls.", .05},
    {"tail", "Outdoor Tail", "Rolling sound after a gunshot outdoors.", .05},
    {"distant", "Distant Echoes", "Echoes from far terrain and buildings.", .05},
    {"distant_length", "Distant Echo Length", "How long distant echoes can last.", .5, " s"},
    {"ground_echo", "Ground Echo", "Reflections from the ground outdoors.", .01},
};
static const Row kMuffling[] = {
    {"muffle_distance", "By Distance", "Makes far gunshots duller. 1 is realistic.", .05},
    {"muffle_walls", "By Walls", "Makes gunshots behind walls duller. 1 is realistic.", .05},
    {"muffle_echoes", "Echoes", "Makes echoes duller after each wall and meter.", .05},
};
static const Row kBullets[] = {
    {"crack", "Crack", "Crack of fast bullets that pass close to you.", .05},
    {"crack_body", "Crack Body", "Weight of the crack.", .05},
    {"crack_treble", "Crack Treble", "Makes the crack brighter or duller.", 1, " dB"},
    {"bullet_air", "Bullet Whoosh", "Air moved by the bullet.", .05},
};
static const Row kGeneral[] = {
    {"npc_shots", "Other People's Gunshots", "Also replaces the gunshots of other people. Off: they keep the game's sound.", kOnOff},
    {"max_distance", "Maximum Distance", "Farther gunshots keep the game's sound.", 20, " m"},
    {"ear_ringing", "Ear Ringing", "Ringing ears after shooting indoors.", .05},
    {"rays_per_shot", "Rays per Shot", "Precision of the wall detection. Higher is slower.", 20},
};
struct Tab {
    const char* title;
    const char* section;  // in the .ini
    const Row* rows;
    int count;
};
#define ROWS(t) t, int(std::size(t))
static const Tab kTabs[] = {
    {"Mix", "Mix", ROWS(kMix)},
    {"Gunshots", "Gunshots", ROWS(kGunshots)},
    {"Suppressed", "Suppressed gunshots", ROWS(kSuppressed)},
    {"Echoes", "Echoes", ROWS(kEchoes)},
    {"Muffling", "Muffling", ROWS(kMuffling)},
    {"Bullets", "Bullets passing by", ROWS(kBullets)},
    {"General", "General", ROWS(kGeneral)},
    {"Weapon Types", "Per weapon", nullptr, 0},
    {"Weapon Sounds", "Per weapon", nullptr, 0},
};
#undef ROWS
constexpr int kTabCount = int(std::size(kTabs)), kTypesTab = kTabCount - 2, kSoundsTab = kTabCount - 1;

struct Type {
    const char* name;  // in the .ini
    const char* title;
};
static const Type kTypes[] = {{"pistol", "Pistols"}, {"revolver", "Revolvers"},   {"smg", "Submachine Guns"}, {"shotgun", "Shotguns"},
                              {"rifle", "Rifles"},   {"sniper", "Sniper Rifles"}, {"lmg", "Machine Guns"}};

// ---------------------------------------------------------------- actions
enum Action { kUp, kDown, kLeft, kRight, kBefore, kAfter, kAccept, kReset, kBack };
struct Press {
    Action what;
    bool held;  // repeated because the button is held down
};
static ViseHandle g_entry;
static std::atomic<bool> g_open;
static std::atomic<double> g_openedAt, g_acceptedAt;
static std::mutex g_pressLock;
static std::vector<Press> g_presses;

static void press(Action what, bool held = false) {
    std::lock_guard l(g_pressLock);
    if (g_presses.size() < 32) g_presses.push_back({what, held});
}
static int onSelect(void*, ViseHandle entry) {
    if (g_vise->pageActive(g_vise->ctx, entry, 1) != kViseOk) return 0;
    {
        std::lock_guard l(g_pressLock);
        g_presses.clear();
    }
    g_openedAt = g_acceptedAt = now();
    g_open = true;
    return 1;
}
static int onCommand(void*, ViseHandle, const ViseCommand* c) {  // 1: the menu behind the page does not see it
    if (!g_open) return 0;
    const double t = now();
    if (c->kind == 1 && t - g_acceptedAt.exchange(t) >= 200) press(kAccept);  // one press can arrive twice
    return 1;
}
static void onKey(void*, uint32_t key, int down, uint32_t flags) {
    if (!g_open) return;
    if (!down) {
        if (key == VK_ESCAPE || key == VK_BACK) press(kBack);  // on release, or the game would see the end of it
        return;
    }
    const bool held = flags & 8;
    if (key == VK_UP || key == 'W') press(kUp, held);
    if (key == VK_DOWN || key == 'S') press(kDown, held);
    if (key == VK_LEFT || key == 'A') press(kLeft, held);
    if (key == VK_RIGHT || key == 'D') press(kRight, held);
    if (held) return;
    if (key == 'Q' || key == VK_PRIOR) press(kBefore);
    if (key == 'E' || key == VK_NEXT) press(kAfter);
    if (key == 'R' || key == VK_DELETE) press(kReset);
}

// ---------------------------------------------------------------- controller
static WORD buttonsOf(const XINPUT_GAMEPAD& p) {  // the left stick counts as the D-pad
    constexpr SHORT kStick = 16000;
    WORD b = p.wButtons;
    if (p.sThumbLY > kStick) b |= XINPUT_GAMEPAD_DPAD_UP;
    if (p.sThumbLY < -kStick) b |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (p.sThumbLX < -kStick) b |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (p.sThumbLX > kStick) b |= XINPUT_GAMEPAD_DPAD_RIGHT;
    return b;
}
static WORD heldButtons() {
    // VISE's ViceHook.dll sees every controller, PlayStation ones included. Windows itself only sees Xbox ones.
    static const auto padState = (bool (*)(XINPUT_GAMEPAD*))GetProcAddress(GetModuleHandleW(L"ViceHook.dll"), "getPadState");
    XINPUT_GAMEPAD any{};
    if (padState && padState(&any)) return buttonsOf(any);
    static const auto state = [] {
        const HMODULE m = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return m ? (DWORD(WINAPI*)(DWORD, XINPUT_STATE*))GetProcAddress(m, "XInputGetState") : nullptr;
    }();
    static bool there[XUSER_MAX_COUNT];
    static double searched = -1e9;  // asking for a missing controller is slow: once a second
    if (!state) return 0;
    const bool search = now() - searched > 1000;
    if (search) searched = now();
    WORD all = 0;
    for (DWORD k = 0; k < XUSER_MAX_COUNT; k++) {
        if (!there[k] && !search) continue;
        XINPUT_STATE s{};
        there[k] = state(k, &s) == ERROR_SUCCESS;
        if (there[k]) all |= buttonsOf(s.Gamepad);
    }
    return all;
}
static void readController() {
    static WORD before;
    static double session = -1, repeatAt;
    const WORD held = heldButtons();
    const double t = now();
    if (session != g_openedAt) {  // buttons already held when the page opens do not count
        session = g_openedAt;
        before = held;
        return;
    }
    const WORD pressed = held & ~before, released = before & ~held;
    before = held;
    static constexpr struct {
        WORD button;
        Action what;
    } kArrows[] = {{XINPUT_GAMEPAD_DPAD_UP, kUp},
                   {XINPUT_GAMEPAD_DPAD_DOWN, kDown},
                   {XINPUT_GAMEPAD_DPAD_LEFT, kLeft},
                   {XINPUT_GAMEPAD_DPAD_RIGHT, kRight}};
    const bool again = t >= repeatAt;
    for (auto& a : kArrows) {
        if (pressed & a.button) {
            press(a.what);
            repeatAt = t + 400;
        } else if ((held & a.button) && again) {
            press(a.what, true);
            repeatAt = t + 70;
        }
    }
    if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) press(kBefore);
    if (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) press(kAfter);
    if (pressed & XINPUT_GAMEPAD_X) press(kReset);
    if (released & XINPUT_GAMEPAD_B) press(kBack);
}

// ---------------------------------------------------------------- the settings, as rows
struct Line {  // one row, ready to draw
    std::string title, value, help;
    float fill = -1;     // 0 to 1: position in the range; negative: no bar
    bool plain = false;  // not set: the value comes from elsewhere
};
struct Gun {
    uint32_t hash;
    GameGun game;
};
static const std::vector<Gun>& guns() {  // by type, then by name
    static const auto list = [] {
        std::vector<Gun> v;
        for (auto& [hash, g] : gameGuns()) v.push_back({hash, g});
        const auto rank = [](const Gun& g) {
            const std::string s = g.game.sound;
            int k = 0;
            while (k < int(std::size(kTypes)) && s.substr(0, s.rfind('_')) != kTypes[k].name) k++;
            return k;
        };
        std::sort(v.begin(), v.end(), [&](const Gun& a, const Gun& b) {
            return rank(a) != rank(b) ? rank(a) < rank(b) : strcmp(a.game.name, b.game.name) < 0;
        });
        return v;
    }();
    return list;
}
static std::string soundTitle(const std::string& id) {  // rifle_A: Rifle A
    std::string s = id;
    const size_t cut = s.rfind('_');
    if (cut == std::string::npos) return s;
    const std::string type = s.substr(0, cut);
    s[cut] = ' ';
    if (type == "smg" || type == "lmg")
        for (size_t k = 0; k < cut; k++) s[k] = char(std::toupper((unsigned char)s[k]));
    else
        s[0] = char(std::toupper((unsigned char)s[0]));
    return s;
}
static std::string number(double v, const char* unit) {
    char t[32];
    snprintf(t, sizeof t, "%.4g%s", v, unit);
    return t;
}

class Page {
    int tab = 0, row = 0, top = 0, type = 0;
    int streak = 0;  // how long left or right has been held

    // One number of the .ini: general, or of one weapon type
    struct Field {
        const Key* key = nullptr;
        int gun = -1;     // place in Options::per, -1: a general setting
        std::string who;  // weapon type
    };
    static Field field(const std::string& name) {
        for (auto& k : kKeys)
            if (name == k.name) return {&k};
        for (int q = 0; q < kPerGun; q++)
            if (name.starts_with(std::string(kKeys[q].name) + "_")) return {&kKeys[q], q, name.substr(strlen(kKeys[q].name) + 1)};
        return {};
    }
    static bool own(const Options& o, const Field& f) {  // does this weapon type have its own value?
        const auto i = o.per.find(f.who);
        return f.gun >= 0 && i != o.per.end() && !std::isnan(i->second[f.gun]);
    }
    static float get(const Options& o, const Field& f) {
        if (own(o, f)) return o.per.at(f.who)[f.gun];
        return f.key->at(const_cast<Options&>(o));  // only reads
    }
    static std::string written(double v) { return number(v, ""); }
    static void set(const Field& f, const std::string& name, const char* section, float v) {
        change({name, written(v), section, ""}, [&](Options& o) {
            if (f.gun < 0) {
                f.key->at(o) = v;
                return;
            }
            const auto [i, fresh] = o.per.try_emplace(f.who);
            if (fresh) i->second.fill(NAN);
            i->second[f.gun] = v;
        });
    }

    // Weapon Types: the type, then the gunshot settings, then the suppressed ones
    static constexpr int kPlainRows = int(std::size(kGunshots)) - 1;  // not the pistol snap
    static constexpr int kTypeRows = 1 + kPlainRows + int(std::size(kSuppressed));
    const Row& typeRow(int k) const { return k <= kPlainRows ? kGunshots[k - 1] : kSuppressed[k - 1 - kPlainRows]; }
    std::string typeKey(int k) const { return std::string(typeRow(k).key) + "_" + kTypes[type].name; }

    int count() const { return tab == kTypesTab ? kTypeRows : tab == kSoundsTab ? int(guns().size()) : kTabs[tab].count; }

    static Line numberLine(const Options& o, const Row& r, const Field& f) {
        const float v = get(o, f);
        Line l{r.title, r.step == kOnOff ? (v > 0 ? "On" : "Off") : number(v, r.unit), r.help};
        if (r.step != kOnOff) l.fill = (v - f.key->lo) / (f.key->hi - f.key->lo);
        return l;
    }
    Line line(const Options& o, int k) const {
        if (tab == kSoundsTab) {
            const Gun& g = guns()[k];
            const auto i = o.guns.find(g.hash);
            const Weapon* w = gunFor(g.hash, o);
            char help[160];
            snprintf(help, sizeof help, "The recording used for this weapon, or the game's own sound. Weapon code: %08X.", g.hash);
            return {g.game.name, w ? soundTitle(w->id) : "Game's Sound", help, -1, i == o.guns.end()};
        }
        if (tab != kTypesTab) return numberLine(o, kTabs[tab].rows[k], field(kTabs[tab].rows[k].key));
        if (!k)
            return {"Weapon Type", kTypes[type].title,
                    "The settings below only apply to this type of weapon, and replace the general ones."};
        const Field f = field(typeKey(k));
        Line l = numberLine(o, typeRow(k), f);
        if (k > kPlainRows) l.title = "Suppressed " + l.title;
        l.plain = !own(o, f);
        if (l.plain) l.value = "Same as all (" + l.value + ")";
        return l;
    }

    static void step(const Row& r, const Field& f, const std::string& name, const char* section, int way, int speed) {
        const double v = get(*g_options.load(), f);
        double next;
        if (r.step == kOnOff)
            next = way > 0;
        else {  // to the next multiple of the step
            const double at = v / r.step;
            next = (way > 0 ? std::floor(at + .001) + speed : std::ceil(at - .001) - speed) * r.step;
        }
        next = std::clamp(next, double(f.key->lo), double(f.key->hi));
        if (std::fabs(next - v) > 1e-6) set(f, name, section, float(next));
    }
    static void chooseSound(const Gun& g, int way) {  // every recording, then the game's sound
        const Weapon* w = gunFor(g.hash, *g_options.load());
        const int n = int(weapons.size()), at = w ? int(w - weapons.data()) : n, next = (at + way + n + 1) % (n + 1);
        setSound(g, next < n ? weapons[next].id : "game");
    }
    static void setSound(const Gun& g, const std::string& id) {  // the usual sound: nothing to write in the .ini
        char name[24];
        snprintf(name, sizeof name, "weapon_%08X", g.hash);
        const bool usual = id == g.game.sound;
        change({name, usual ? "" : id, "Per weapon", g.game.name}, [&](Options& o) {
            if (usual)
                o.guns.erase(g.hash);
            else
                o.guns[g.hash] = id;
        });
    }
    void sideways(int way, int speed) {
        const char* section = kTabs[tab].section;
        if (tab == kSoundsTab)
            chooseSound(guns()[row], way);
        else if (tab == kTypesTab && !row)
            type = (type + way + int(std::size(kTypes))) % int(std::size(kTypes));
        else if (tab == kTypesTab)
            step(typeRow(row), field(typeKey(row)), typeKey(row), section, way, speed);
        else {
            const Row& r = kTabs[tab].rows[row];
            step(r, field(r.key), r.key, section, way, speed);
        }
    }
    void accept() {
        const bool toggle = tab < kTypesTab && kTabs[tab].rows[row].step == kOnOff;
        if (toggle)
            sideways(get(*g_options.load(), field(kTabs[tab].rows[row].key)) > 0 ? -1 : 1, 1);
        else if (tab == kSoundsTab || (tab == kTypesTab && !row))
            sideways(1, 1);
    }
    void reset() {
        if (tab == kSoundsTab) return setSound(guns()[row], guns()[row].game.sound);
        if (tab == kTypesTab) {  // the same as the other weapons again
            if (!row) return;
            const std::string name = typeKey(row);
            const Field f = field(name);
            if (own(*g_options.load(), f)) change({name, "", "", ""}, [&](Options& o) { o.per[f.who][f.gun] = NAN; });
            return;
        }
        const Row& r = kTabs[tab].rows[row];
        const Field f = field(r.key);
        set(f, r.key, kTabs[tab].section, get(Options(), f));
    }

public:
    double closeAt = 0;  // 0: stays open

    void restart() {
        tab = row = top = 0;
        closeAt = 0;
    }
    void act(Press p) {
        if (closeAt) return;
        const int n = count();
        streak = p.held && (p.what == kLeft || p.what == kRight) ? streak + 1 : 0;
        switch (p.what) {
        case kUp: row = (row + n - 1) % n; break;
        case kDown: row = (row + 1) % n; break;
        case kLeft: sideways(-1, streak > 15 ? 5 : 1); break;
        case kRight: sideways(1, streak > 15 ? 5 : 1); break;
        case kBefore:
        case kAfter:
            tab = (tab + (p.what == kAfter ? 1 : kTabCount - 1)) % kTabCount;
            row = top = 0;
            break;
        case kAccept: accept(); break;
        case kReset: reset(); break;
        case kBack: closeAt = now() + 150; break;  // the game first finishes with this press
        }
    }
    void draw(const ViseDraw& d);
};

// ---------------------------------------------------------------- drawing
struct Color {
    float r, g, b, a = 1;
};
static constexpr Color kWhite{1, 1, 1}, kGray{.68f, .7f, .74f}, kDim{.5f, .52f, .56f}, kBlack{.05f, .06f, .08f}, kRed{1, .45f, .4f};
enum { kRegular, kSemibold, kBold };
enum { kToRight, kCentered, kToLeft };

struct Pen {
    const ViseDraw& d;
    float scale = d.height / 1080;  // everything is measured on a 1080p screen

    void box(float x, float y, float w, float h, Color c, float rounding = 0) const {
        d.rect(d.ctx, x * scale, y * scale, w * scale, h * scale, c.r, c.g, c.b, c.a, rounding * scale);
    }
    void text(float x, float y, const std::string& s, float size, Color c, int weight = kRegular, int align = kToRight) const {
        d.text(d.ctx, x * scale, y * scale, {s.data(), s.size()}, size * scale, weight, c.r, c.g, c.b, c.a, align);
    }
    float width(const std::string& s, float size, int weight) const {
        float w = 0, h = 0;
        d.measure(d.ctx, {s.data(), s.size()}, size * scale, weight, &w, &h);
        return w / scale;
    }
};

void Page::draw(const ViseDraw& d) {
    constexpr int kShown = 10;
    constexpr float kWidth = 1180, kHeight = 800, kRowHeight = 50;
    const Pen pen{d};
    const float x = (d.width / pen.scale - kWidth) / 2, y = (1080 - kHeight) / 2, left = x + 40, right = x + kWidth - 40;
    const auto o = g_options.load();

    pen.box(0, 0, d.width / pen.scale, 1080, {0, 0, 0, .6f});
    pen.box(x, y, kWidth, kHeight, {.07f, .08f, .1f, .97f}, 12);
    pen.text(left, y + 28, "BGS - Better Gun Sounds", 32, kWhite, kBold);

    float widths[kTabCount], all = 0;
    for (int k = 0; k < kTabCount; k++) all += widths[k] = pen.width(kTabs[k].title, 18, kSemibold);
    const float gap = (right - left - all) / (kTabCount - 1);
    float tx = left;
    for (int k = 0; k < kTabCount; k++) {
        pen.text(tx, y + 88, kTabs[k].title, 18, k == tab ? kWhite : kDim, kSemibold);
        if (k == tab) pen.box(tx, y + 116, widths[k], 3, kWhite);
        tx += widths[k] + gap;
    }

    const int n = count();
    top = std::clamp(top, std::max(0, row - kShown + 1), row);
    float ry = y + 136;
    for (int k = top; k < std::min(n, top + kShown); k++, ry += kRowHeight) {
        const bool here = k == row;
        const Line l = line(*o, k);
        const Color c = here ? kBlack : kWhite, quiet = here ? Color{.35f, .37f, .4f} : kDim;
        if (here) pen.box(x + 20, ry, kWidth - 40, kRowHeight - 4, kWhite, 6);
        pen.text(left, ry + 11, l.title, 21, c, kSemibold);
        const bool bar = l.fill >= 0;
        pen.text(bar ? right - 260 : right, ry + 11, l.value, 21, l.plain ? quiet : c, kSemibold, kToLeft);
        if (!bar) continue;
        pen.box(right - 236, ry + 20, 236, 6, here ? Color{.8f, .81f, .83f} : Color{.22f, .24f, .28f}, 3);
        pen.box(right - 236, ry + 20, std::max(6.f, 236 * std::clamp(l.fill, 0.f, 1.f)), 6, l.plain ? quiet : c, 3);
    }
    if (n > kShown) {
        const float track = kShown * kRowHeight - 4;
        pen.box(x + kWidth - 14, y + 136, 4, track, {.22f, .24f, .28f}, 2);
        pen.box(x + kWidth - 14, y + 136 + track * top / n, 4, track * kShown / n, kGray, 2);
    }
    pen.text(left, y + kHeight - 122, line(*o, row).help, 20, kGray);
    if (g_saveFailed)
        pen.text(left, y + kHeight - 90, "The .ini file could not be saved. These changes will be lost when the game closes.", 18, kRed);
    pen.text(left, y + kHeight - 48, "Left / Right: change      Q / E or LB / RB: section      R or X: default      Esc or B: back", 18,
             kGray);
}

static void onDraw(void*, const ViseDraw* d) {  // also closes the page: the game calls no script while it is paused
    static Page page;
    static double session = -1;
    if (!g_open || d->size < sizeof(ViseDraw)) return;
    if (session != g_openedAt) {
        session = g_openedAt;
        page.restart();
    }
    readController();
    std::vector<Press> todo;
    {
        std::lock_guard l(g_pressLock);
        todo.swap(g_presses);
    }
    for (auto& p : todo) page.act(p);
    if (page.closeAt && now() > page.closeAt) {
        g_open = false;
        g_vise->pageActive(g_vise->ctx, g_entry, 0);
        g_vise->backToMenu(g_vise->ctx, g_entry);
        return;
    }
    page.draw(*d);
}

static bool install() {  // false: this VISE has no pause menu for us
    const auto has = [](const char* what) {
        int yes = 0;
        return g_vise->has(g_vise->ctx, {what, strlen(what)}, &yes) == kViseOk && yes;
    };
    if (g_vise->minor < 8 || !has("pause_menu") || !has("overlay_draw") || !has("keyboard")) return false;
    static const char kName[] = "BGS - Better Gun Sounds";
    const ViseEntry entry{sizeof entry, 0, {kName, sizeof kName - 1}, onSelect, onCommand, nullptr};
    ViseHandle drawing, keys;
    return g_vise->onDraw(g_vise->ctx, onDraw, nullptr, &drawing) == kViseOk &&
           g_vise->onKey(g_vise->ctx, onKey, nullptr, &keys) == kViseOk && g_vise->pauseEntry(g_vise->ctx, &entry, &g_entry) == kViseOk;
}

}  // namespace menu
