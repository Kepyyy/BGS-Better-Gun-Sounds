// VISE, the other mod loader. Its ViceHook.dll imitates the real one, but hookInstall and worldGetAll do nothing there, so VISE's own
// interface is used. Here it takes the place of the functions in vicehook.h, and the rest of the mod sees no difference. Interface:
// https://github.com/letilav0/VISE, sdk/include/vise.h (MIT), stable from 0.9.1 to at least 0.9.10.
#pragma once
#include <atomic>
#include "game_peds.h"

struct ViseText {
    const char* data;
    size_t len;
};
struct ViseHandle {
    uint32_t id, generation;
};
struct ViseCells {  // one native call
    uint32_t size, args, returns, flags;
    uint64_t arg[32], ret[4];
};
struct ViseImage {
    uint32_t size, version;
    uint64_t base, bytes;
    ViseText build;
};
struct ViseHook {
    uint32_t size, flags;
    uint64_t rva;
    void* detour;
    void** original;
    const uint8_t* expected;
    uint32_t expectedLen, reserved;
};
struct ViseInfo {
    uint32_t size;
    uint16_t major, minor;
    ViseText name, version, author;
};
struct ViseDraw {  // drawing over the game, up to version 1.8 of the interface
    uint32_t size;
    void* ctx;
    float width, height;  // of the screen
    void (*rect)(void*, float x, float y, float w, float h, float r, float g, float b, float a, float rounding);
    void* unused[4];  // draw_rect_outline, draw_line, draw_text, measure_text
    void (*text)(void*, float x, float y, ViseText, float px, int weight, float r, float g, float b, float a, int align);
    void (*measure)(void*, ViseText, float px, int weight, float* w, float* h);
};
struct ViseCommand {  // a button pressed in the pause menu
    uint32_t size, kind;
    uint64_t event;
    void *router, *data;
};
struct ViseEntry {  // a row of the pause menu
    uint32_t size, flags;
    ViseText label;
    int (*select)(void*, ViseHandle);
    int (*command)(void*, ViseHandle, const ViseCommand*);
    void* user;
};
struct ViseHost {  // up to version 1.6 of the interface, the first that can hook a game function
    uint32_t size;
    uint16_t major, minor;
    void* ctx;
    void (*log)(void*, int, ViseText);
    void* unused1[2];  // register_tick, unregister_tick
    int (*has)(void*, ViseText, int*);
    void* unused5[2];  // register_ui, unregister_ui
    int (*native)(void*, uint64_t, ViseCells*);
    void* unused2[3];  // invoke_interface, resolve_native_name, is_menu_open
    int (*image)(void*, ViseImage*);
    void* unused3[3];  // subscribe_event, unsubscribe_event, emit_event
    int (*script)(void*, void (*)(void*), void*, ViseHandle*);
    int (*unscript)(void*, ViseHandle);
    int (*wait)(void*, double);
    int (*onDraw)(void*, void (*)(void*, const ViseDraw*), void*, ViseHandle*);
    void* unused4;  // unregister_hud
    int (*onKey)(void*, void (*)(void*, uint32_t key, int down, uint32_t flags), void*, ViseHandle*);
    void* unused6;  // unregister_key
    int (*pauseEntry)(void*, const ViseEntry*, ViseHandle*);
    void* unused7;  // unregister_pause_entry
    int (*pageActive)(void*, ViseHandle, int);
    int (*backToMenu)(void*, ViseHandle);
    int (*hook)(void*, const ViseHook*, ViseHandle*);
    int (*unhook)(void*, ViseHandle);
};
static_assert(offsetof(ViseHost, native) == 64 && offsetof(ViseHost, script) == 128 && offsetof(ViseHost, hook) == 216 &&
              sizeof(ViseHost) == 232 && sizeof(ViseCells) == 304 && sizeof(ViseHook) == 48 && sizeof(ViseInfo) == 56 &&
              offsetof(ViseHost, onDraw) == 152 && offsetof(ViseHost, backToMenu) == 208 && sizeof(ViseEntry) == 48 &&
              sizeof(ViseCommand) == 32 && offsetof(ViseDraw, text) == 64);
enum { kViseOk = 0, kViseTooOld = 3, kViseBusy = 7 };

static const ViseHost* g_vise;
static ViseHandle g_viseHook;
static std::atomic<bool> g_viseLost;  // VISE no longer gives us control back: leave our loop, or the game freezes
static uint32_t g_viseRefused;        // refused natives, for the log

namespace vise {
static uint64_t id;
static ViseCells cells;
static void init(uint64_t native) {
    id = native;
    cells.args = 0;
}
static void push(uint64_t c) {
    if (cells.args < 32) cells.arg[cells.args++] = c;
}
static uint64_t* call() {
    cells.size = sizeof cells;
    cells.returns = cells.flags = 0;
    memset(cells.ret, 0, sizeof cells.ret);
    if (g_vise->native(g_vise->ctx, id, &cells) != kViseOk) {
        g_viseRefused++;
        memset(cells.ret, 0, sizeof cells.ret);
    }
    return cells.ret;
}
static void wait(DWORD ms) {
    if (g_vise->wait(g_vise->ctx, ms) != kViseOk) g_viseLost = true;
}
static ViseImage image() {
    ViseImage i{sizeof i};
    if (g_vise->image(g_vise->ctx, &i) != kViseOk) i = {};
    return i;
}
static void* base() { return (void*)image().base; }
static uint32_t version() { return image().version; }
static int hook(HMODULE, void* target, void* detour, void** original, const void* expected, int n) {
    const ViseHook h{sizeof h, 0, uint64_t(target) - uint64_t(base()), detour, original, (const uint8_t*)expected, uint32_t(n), 0};
    int r = kViseBusy;
    for (int k = 0; k < 20 && r == kViseBusy && !g_viseLost; k++) {  // busy: a game thread is right there, try again
        if (k) wait(50);
        r = g_vise->hook(g_vise->ctx, &h, &g_viseHook);
    }
    note("VISE hook=%d", r);
    return r == kViseOk;
}
static BOOL unhook(int) { return g_vise->unhook(g_vise->ctx, g_viseHook) == kViseOk; }
static void unregister(HMODULE) {}
static void unload(HMODULE, void (*)()) {}  // VISE calls vise_plugin_shutdown
}  // namespace vise

static void useVise(const ViseHost* host) {
    g_vise = host;
    vhUnregister = vise::unregister;
    vhWait = vise::wait;
    vhInit = vise::init;
    vhPush = vise::push;
    vhCall = vise::call;
    vhWorld = pedsHere;
    vhBase = vise::base;
    vhVersion = vise::version;
    vhHook = vise::hook;
    vhUnhook = vise::unhook;
    vhUnload = vise::unload;
}
