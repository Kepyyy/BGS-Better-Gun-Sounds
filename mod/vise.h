#pragma once
#include <atomic>
#include "personnages_jeu.h"

struct ViseText {
    const char* data;
    size_t len;
};
struct ViseHandle {
    uint32_t id, generation;
};
struct ViseCells {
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
struct ViseHost {
    uint32_t size;
    uint16_t major, minor;
    void* ctx;
    void (*log)(void*, int, ViseText);
    void* unused1[5];
    int (*native)(void*, uint64_t, ViseCells*);
    void* unused2[3];
    int (*image)(void*, ViseImage*);
    void* unused3[3];
    int (*script)(void*, void (*)(void*), void*, ViseHandle*);
    int (*unscript)(void*, ViseHandle);
    int (*wait)(void*, double);
    void* unused4[8];
    int (*hook)(void*, const ViseHook*, ViseHandle*);
    int (*unhook)(void*, ViseHandle);
};
static_assert(offsetof(ViseHost, native) == 64 && offsetof(ViseHost, script) == 128 && offsetof(ViseHost, hook) == 216 &&
              sizeof(ViseHost) == 232 && sizeof(ViseCells) == 304 && sizeof(ViseHook) == 48 && sizeof(ViseInfo) == 56);
enum { kViseOk = 0, kViseTooOld = 3, kViseBusy = 7 };

static const ViseHost* g_vise;
static ViseHandle g_viseHook;
static std::atomic<bool> g_viseLost;
static uint32_t g_viseRefused;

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
    for (int k = 0; k < 20 && r == kViseBusy && !g_viseLost; k++) {
        if (k) wait(50);
        r = g_vise->hook(g_vise->ctx, &h, &g_viseHook);
    }
    note("VISE accroche=%d", r);
    return r == kViseOk;
}
static BOOL unhook(int) { return g_vise->unhook(g_vise->ctx, g_viseHook) == kViseOk; }
static void unregister(HMODULE) {}
static void unload(HMODULE, void (*)()) {}
}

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
