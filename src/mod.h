// The mod's name and its log. The log is off unless "BGS - Better Gun Sounds.log" already exists next to the mod (an empty file is
// enough). Lines wait in memory: the game thread never touches the disk.
#pragma once
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include "vicehook.h"

#define BGS_NAME L"BGS - Better Gun Sounds"  // name of the .asi, the .ini, the .log and the sound folder

static double now() {  // ms since the mod was loaded
    static const auto zero = [] {
        LARGE_INTEGER f, t;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t);
        return std::pair(1000. / f.QuadPart, t.QuadPart);
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (t.QuadPart - zero.second) * zero.first;
}

static FILE* g_log;
static std::mutex g_logLock;
static std::string g_logText;
static void note(const char* format, ...) {
    if (!g_log) return;
    char line[1600];
    const int head = snprintf(line, sizeof line, "%.1f ", now());
    va_list a;
    va_start(a, format);
    const int body = vsnprintf(line + head, sizeof line - head - 1, format, a);
    va_end(a);
    if (body < 0) return;
    const size_t end = std::min(sizeof line - 2, size_t(head + body));
    line[end] = '\n';
    std::lock_guard l(g_logLock);
    if (g_logText.size() < (4u << 20)) g_logText.append(line, end + 1);
}
static void writeLog() {  // called by the watch thread
    static std::mutex one;
    std::lock_guard w(one);
    std::string text;
    {
        std::lock_guard l(g_logLock);
        text.swap(g_logText);
    }
    if (!g_log || text.empty()) return;
    fwrite(text.data(), 1, text.size(), g_log);
    fflush(g_log);
}
