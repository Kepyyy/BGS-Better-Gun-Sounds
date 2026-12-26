// ViceHook: functions taken from the DLL that is already loaded, and the game's natives.
#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstring>
#include "engine/base.h"
using namespace gs;

struct Entity {
    uint64_t a = 0, b = 0;
    bool operator==(const Entity& o) const { return a == o.a && b == o.b; }
    explicit operator bool() const { return a || b; }
};

struct Vec4 {
    float x, y, z, w;
    Vec3 xyz() const { return {x, y, z}; }
};

static HMODULE g_me, g_vh;
static void (*vhRegister)(HMODULE, void (*)());
static void (*vhUnregister)(HMODULE);
static void (*vhWait)(DWORD);
static void (*vhInit)(uint64_t);
static void (*vhPush)(uint64_t);
static uint64_t* (*vhCall)();
static int (*vhWorld)(int, Entity*, int);
static void* (*vhBase)();
static uint32_t (*vhVersion)();
static int (*vhHook)(HMODULE, void*, void*, void**, const void*, int);
static BOOL (*vhUnhook)(int);
static void (*vhUnload)(HMODULE, void (*)());
static bool (*vhTestKey)();  // vhTest*: only set by an off-game test program
static const uint8_t* (*vhTestFind)(void*, uint32_t, uint32_t);
static bool (*vhTestRay)(void**);
static void* vhTestMix;
template <class F>
static bool get(F& f, const char* n) {
    f = reinterpret_cast<F>(GetProcAddress(g_vh, n));
    return f != nullptr;
}

template <class T>
static void push(const T& v) {
    static_assert(sizeof(T) <= 16);
    uint64_t c[2] = {};
    memcpy(c, &v, sizeof(T));
    vhPush(c[0]);
    if constexpr (sizeof(T) > 8) vhPush(c[1]);
}
template <class R, class... A>
static R call(uint64_t id, A... a) {
    vhInit(id);
    (push(a), ...);
    uint64_t* r = vhCall();
    R o{};
    if (r) memcpy(&o, r, sizeof(R));
    return o;
}

constexpr uint64_t kPlayer = 0x6471F11FF69D8A77, kShooting = 0x32F80E5ECB9E97D7, kWeapon = 0x465FE2ABC5781BB4,
                   kSilenced = 0x272EFAD142263DCA, kSync = 0x5CE1AA79C886F927, kResult = 0xCB8BC0376085ADD5, kCoords = 0x6C660BB25792A0F9,
                   kCamRot = 0xA7D6A859FDAD2D4A, kUnderWater = 0xAC66D0CB3FDB7965, kVehicle = 0xE5D157829F6B52FE;
// The displayed camera and the gameplay camera: they differ during a cutscene.
constexpr uint64_t kShownCam = 0x13D4BE90ACAD1FDA, kShownRot = 0x7A22D9359FD97A42, kGameCam = 0xF467A691A6ACDFDF;

static Vec3 coords(Entity e) { return call<Vec4>(kCoords, e, 0).xyz(); }
static bool yes(uint64_t native, Entity e) { return call<uint32_t>(native, e) & 1; }
static uint32_t weaponOf(Entity e) {
    alignas(16) uint64_t w[2] = {};
    call<uint32_t>(kWeapon, e, (void*)w, 0, 0);
    return uint32_t(w[0]);
}

// The imitation that comes with VISE
static bool isBridge(HMODULE m) { return m && GetProcAddress(m, "vise_compat_vicehook_init"); }
static bool openViceHook() {  // false: missing, or imitated by VISE (see vise.h)
    g_vh = GetModuleHandleW(L"ViceHook.dll");
    if (!g_vh) return false;
    get(vhTestKey, "testEndKey");
    get(vhTestFind, "testFindSheet");
    get(vhTestRay, "testRay");
    vhTestMix = (void*)GetProcAddress(g_vh, "testMix");
    if (isBridge(g_vh)) return false;
    return get(vhRegister, "scriptRegister") & get(vhUnregister, "scriptUnregister") & get(vhWait, "scriptWait") &
           get(vhInit, "nativeInit") & get(vhPush, "nativePush64") & get(vhCall, "nativeCall") & get(vhWorld, "worldGetAll") &
           get(vhBase, "getGameBase") & get(vhVersion, "getGameVersion") & get(vhHook, "hookInstall") & get(vhUnhook, "hookRemove") &
           get(vhUnload, "unloadHandlerRegister");
}
