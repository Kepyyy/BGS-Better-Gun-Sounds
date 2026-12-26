// The people nearby, read from the game's memory the way ViceHook's worldGetAll does it (MIT). Only those that already have a script
// handle are returned. None is ever created, because the game only has a fixed number of them (see game_rays.h).
#pragma once
#include "game_bullets.h"

constexpr uint32_t kPedCount = 0x4E4BC50, kPeds = 0xABB6918, kEntityId = 0x2A6520;
// A game function that reads the list: its bytes contain the address kPeds.
static const uint8_t kPedCountBytes[] = {0x48, 0x83, 0xec, 0x28, 0xe8, 0x27, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x0d,
                                         0xb8, 0xac, 0xd6, 0x05, 0x2b, 0x41, 0x10, 0x89, 0xc1, 0xc1, 0xf9, 0x1f};
static const uint8_t kEntityIdBytes[] = {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xec, 0x38, 0xc5, 0xf8, 0x57, 0xc0,
                                         0x48, 0x89, 0xd6, 0x48, 0x89, 0xcf, 0xc5, 0xf8, 0x29, 0x44, 0x24, 0x20, 0x41,
                                         0x83, 0xf8, 0x02, 0x74, 0x20, 0x41, 0x83, 0xf8, 0x01, 0x75, 0x1e};
struct Pool {
    const uint8_t* store;
    uint32_t stride, capacity, used, reserved;
    uint64_t pages, free;
    const uint32_t* slots;
    uint32_t mask;
};
static bool g_pedList;  // the list is where we expect it
static void openPeds() {
    g_pedList = !memcmp(g_base + kPedCount, kPedCountBytes, sizeof kPedCountBytes) &&
                !memcmp(g_base + kEntityId, kEntityIdBytes, sizeof kEntityIdBytes);
}
static bool pedId(const uint8_t* ped, Entity& out) {
    alignas(16) uint64_t id[2] = {};
    __try {
        if (ped[0x30] != 3) return false;                                           // 3: a person
        ((void (*)(const void*, uint64_t*, int))(g_base + kEntityId))(ped, id, 0);  // 0: look up, never create
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    for (uint64_t c : id)
        if (!uint32_t(c + 1) || c >> 32 == 0xFFFFFFFF || !c) return false;
    out = {id[0], id[1]};
    return true;
}
static bool poolNow(Pool& p) {
    __try {
        const void* at = *(void* const*)(g_base + kPeds);
        if (!at) return false;
        memcpy(&p, at, sizeof p);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return p.store && p.slots && p.mask && p.stride >= 0x40 && p.stride <= 0x4000 && p.capacity && p.capacity <= 65536 &&
           p.used <= p.capacity;
}
static uint32_t slotAt(const Pool& p, uint32_t i) {
    __try {
        return p.slots[i];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
static int pedsHere(int, Entity* out, int cap) {
    Pool p;
    if (!g_pedList || !poolNow(p)) return -1;
    int n = 0;
    for (uint32_t i = 0; i < p.capacity && n < cap; i++)
        if ((slotAt(p, i) & p.mask) == p.mask && pedId(p.store + size_t(i) * p.stride, out[n])) n++;
    return n;
}
