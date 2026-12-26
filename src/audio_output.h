// Audio output: mixes all the current shots and sends them to Windows.
#pragma once
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include "engine/render.h"
#include "settings.h"

struct Group {  // one shot: its parts share the same start
    float hold = 1;
    std::atomic<int64_t> start{-1};
    double at = 0;
};
struct Voice {
    std::shared_ptr<Group> g;
    std::vector<float> pcm;
    int64_t from = 0;   // position of this part within the shot, in samples
    bool loud = false;  // a crack: it has its own output
};
static constexpr double kDelay = 18;  // ms, gives the workers time to compute: the start is always on schedule
static std::atomic<bool> g_stop, g_audio, g_paused;
static std::atomic<float> g_volume{.39f}, g_bass{-5}, g_peak, g_crackPeak;
static std::atomic<int> g_voices;

static std::mutex g_inLock, g_doneLock;
static std::vector<Voice> g_in, g_done;  // g_done: finished parts, freed by the watch thread
template <class... V>
static void play(V&&... v) {  // all at once: the parts of a shot start together
    std::lock_guard l(g_inLock);
    (g_in.push_back(std::move(v)), ...);
}
static void freeDone() {
    std::vector<Voice> v;
    std::lock_guard l(g_doneLock);
    v.swap(g_done);
}

static void master(float* out, int frames) {  // master volume and bass
    static Shelf low;
    static float vol = g_volume, gain = g_bass, set = 1e9f;
    const float v = g_volume;
    gain += (g_bass - gain) * .1f;
    if (std::fabs(gain - set) > .01f) low.set(set = gain);
    for (int f = 0; f < frames; f++) {
        vol += (v - vol) * .001f;
        for (int c = 0; c < 2; c++) {
            float& x = out[f * 2 + c];
            x = low.run(x, c) * vol;
        }
        limit(out[f * 2], out[f * 2 + 1]);
    }
}
// The crack has its own output. Mixed with the gunshots, it hit their limit, which comes before the master volume: at volume 0.4 it
// could never exceed 40 % of the maximum. Here the limit comes after the volume and follows it.
static constexpr float kCrackGain = 3.16f;  // +10 dB: sounds about 12 dB louder at setting 1
static void crackOut(const float* in, float* out, int frames, float open) {
    static Shelf low;
    static float vol = g_volume, gain = 1e9f, tired = 0;
    if (gain != g_bass) low.set(gain = g_bass);
    const float v = g_volume, slow = 1 / (.5f * kRate);
    float peak = 0;
    for (int f = 0; f < frames; f++) {
        vol += (v - vol) * .001f;
        const float top = std::clamp(vol * 2.4f, .001f, .97f), ease = 1 / std::sqrt(1 + std::max(0.f, tired - .015f) / .015f);
        float e = 0;  // ease: a single crack is untouched, a firefight drops by a few dB
        float y[2];
        for (int c = 0; c < 2; c++) y[c] = low.run(in[f * 2 + c], c) * vol * kCrackGain * ease / top;
        limit(y[0], y[1]);
        for (int c = 0; c < 2; c++) {
            const float x = top * y[c] * open;
            e = std::max(e, x * x);
            peak = std::max(peak, std::fabs(x));
            out[f * 2 + c] += x;
        }
        limit(out[f * 2], out[f * 2 + 1]);
        tired += (e - tired) * slow;
    }
    if (peak > g_crackPeak) g_crackPeak = peak;
}

class Mixer {
    std::vector<Voice> playing, done;
    std::vector<float> bus, sharp;
    int64_t clock = 0;
    float open = 1, hold = 1;

    void take() {
        if (std::unique_lock l(g_inLock, std::try_to_lock); l) {
            for (auto& v : g_in) playing.push_back(std::move(v));
            g_in.clear();
        }
        if (done.empty()) return;
        if (std::unique_lock l(g_doneLock, std::try_to_lock); l) {
            for (auto& v : done) g_done.push_back(std::move(v));
            done.clear();
        }
    }
    bool add(Voice& v, int frames, double t) {  // false: this part is finished
        int64_t start = v.g->start;
        if (start < 0) v.g->start = start = clock + std::max<int64_t>(0, int64_t((v.g->at + kDelay - t) * kRate / 1000));
        const int64_t i = clock - (start + v.from), n = int64_t(v.pcm.size() / 2);  // i: current position in this part
        float* to = (v.loud ? sharp : bus).data();
        const int64_t first = std::max<int64_t>(0, -i), last = std::min<int64_t>(frames, n - i);
        for (int64_t k = first * 2; k < last * 2; k++) to[k] += v.pcm[size_t(i * 2 + k)];
        return i + frames < n;
    }

public:
    void run(float* out, int frames) {
        take();
        const float want = g_paused ? 0.f : 1.f;
        if (want == 0 && open == 0) {
            std::fill_n(out, size_t(frames) * 2, 0.f);
            return;
        }
        bus.assign(size_t(frames) * 2, 0.f);
        sharp.assign(size_t(frames) * 2, 0.f);
        const double t = now();
        for (size_t k = 0; k < playing.size();) {
            if (add(playing[k], frames, t)) {
                k++;
                continue;
            }
            done.push_back(std::move(playing[k]));
            if (k + 1 < playing.size()) playing[k] = std::move(playing.back());
            playing.pop_back();
        }
        // Several weapons at once: everything gets a little quieter together instead of clipping. A single shot (peak of 2.4 at most) is
        // untouched.
        float peak = 0;
        for (int f = 0; f < frames; f++) {
            float x = bus[f * 2], y = bus[f * 2 + 1];
            const float top = std::max(std::fabs(x), std::fabs(y)), need = top > 2.4f ? 2.4f / top : 1.f;
            hold = need < hold ? need : hold + (1 - hold) * .0002f;
            open += (want - open) * .002f;
            x *= hold;
            y *= hold;
            peak = std::max({peak, std::fabs(x), std::fabs(y)});
            limit(x, y);
            out[f * 2] = x * open;
            out[f * 2 + 1] = y * open;
        }
        master(out, frames);
        crackOut(sharp.data(), out, frames, open);
        if (want == 0 && open < .001f) open = 0;
        if (peak > g_peak) g_peak = peak;
        clock += frames;
        g_voices = int(playing.size());
    }
};
static void mixInto(float* out, int frames) {  // the mix without Windows, so that it can be tested off-game
    static Mixer m;
    try {
        m.run(out, frames);
    } catch (...) {  // out of memory: silence is better than a crash
        std::fill_n(out, size_t(frames) * 2, 0.f);
    }
}

static bool playDevice(IMMDeviceEnumerator* list) {  // returns true to start again (headset changed...)
    IMMDevice* dev = nullptr;
    IAudioClient* c = nullptr;
    IAudioRenderClient* r = nullptr;
    LPWSTR id = nullptr;
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    UINT32 size = 0;
    bool ok = false;
    WAVEFORMATEX f{WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 48000 * 8, 8, 32, 0};
    if (SUCCEEDED(list->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && SUCCEEDED(dev->GetId(&id)) &&
        SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&c)))
        ok = SUCCEEDED(c->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                     AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                         AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                     200000, 0, &f, nullptr)) &&
             SUCCEEDED(c->SetEventHandle(ev)) && SUCCEEDED(c->GetBufferSize(&size)) &&
             SUCCEEDED(c->GetService(__uuidof(IAudioRenderClient), (void**)&r)) && SUCCEEDED(c->Start());
    if (ok) {
        note("AUDIO opened buffer=%u", size);
        g_audio = true;
    }
    for (double check = now(); ok && !g_stop;) {
        WaitForSingleObject(ev, 100);
        UINT32 pad = 0;
        if (FAILED(c->GetCurrentPadding(&pad))) break;
        const UINT32 room = size - pad;
        BYTE* p;
        if (room) {
            if (FAILED(r->GetBuffer(room, &p))) break;
            mixInto(reinterpret_cast<float*>(p), int(room));
            if (FAILED(r->ReleaseBuffer(room, 0))) break;
        }
        if (now() - check > 2000) {
            check = now();
            IMMDevice* d = nullptr;
            LPWSTR w = nullptr;
            bool same = true;
            if (SUCCEEDED(list->GetDefaultAudioEndpoint(eRender, eConsole, &d))) {
                if (SUCCEEDED(d->GetId(&w))) {
                    same = !wcscmp(w, id);
                    CoTaskMemFree(w);
                }
                d->Release();
            }
            if (!same) break;
        }
    }
    g_audio = false;
    if (ok) note("AUDIO closed");
    if (c && ok) c->Stop();
    if (r) r->Release();
    if (c) c->Release();
    if (dev) dev->Release();
    if (id) CoTaskMemFree(id);
    CloseHandle(ev);
    return !g_stop;
}
static void audioThread() {
    _mm_setcsr(_mm_getcsr() | 0x8040);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    DWORD task = 0;
    HANDLE pro = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
    IMMDeviceEnumerator* list = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&list))) {
        while (playDevice(list)) {
            for (int k = 0; k < 10 && !g_stop; k++) Sleep(50);
        }
        list->Release();
    }
    if (pro) AvRevertMmThreadCharacteristics(pro);
    CoUninitialize();
}
