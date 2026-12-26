// The gunshot itself, without any surroundings: recording, blast, thump, suppressor, treble.
#pragma once
#include "engine.h"

namespace gs {

struct Source {
    std::vector<float> dry;
    std::vector<int> starts;  // start of each shot, in samples
    int busy = 0;             // after this, there is nothing left to place
    int body = 0;             // the part worth sending through the room response
};

namespace detail {

inline float level(float dB) { return dB == 0 ? 1.f : db(dB); }

// The blast: a gust that gets duller and duller, a rumble, and the pressure wave (Friedlander).
template <class Rnd>
void addBlast(std::vector<float>& dry, int at, const Blast& b, float amp, float speed, Rnd rnd) {
    const float step = speed / kRate;
    LowPass mid, deep, cut;
    cut.set(130 * speed);
    Fade gust(b.decay * .85f, step), rumble(b.decay, step), pulse(b.pulse, step);
    float bright = 0;
    for (int i = at; i < int(dry.size()); i++) {
        const float x = (i - at) * step;
        if (x > b.decay * 9) break;
        if ((i - at) % 32 == 0) {
            const float hz = 260 + 2600 * std::exp(-x / (b.decay * .45f));
            bright = std::sqrt(6000 / hz);
            mid.set(hz * speed);
            deep.set((70 + 160 * std::exp(-x / b.decay)) * speed);
        }
        const float w = rnd() * 2 - 1, on = x < .002f ? smooth(0, .002f, x) : 1.f;
        float m = mid.run(w) * bright;
        m -= cut.run(m);
        const float d = deep.run(w) * 7.f, push = (1 - x / b.pulse) * pulse.next() * (x < .0004f ? smooth(0, .0004f, x) : 1.f);
        dry[i] += amp * (on * (1.7f * m * gust.next() + .55f * b.low * d * rumble.next()) + .5f * b.low * push);
    }
}

// The thump: a note that falls from 118 to 48 Hz in a third of a second.
inline void addThump(std::vector<float>& dry, int at, float amount, float speed) {
    const float step = speed / kRate;
    Fade fall(1 / 28.f, step), fade(1 / 16.f, step);
    double phase = 0;
    for (int i = at; i < int(dry.size()); i++) {
        const float x = (i - at) * step;
        if (x > .35f) break;
        phase += 2 * kPi * (48 + 70 * fall.next()) * step;
        dry[i] += amount * 1.2f * float(std::sin(phase)) * fade.next() * (x < .003f ? smooth(0, .003f, x) : 1.f);
    }
}

// The gas escaping from the suppressor. Only turbulence, never a note.
template <class Rnd>
void addGas(std::vector<float>& dry, int at, const Blast& b, float force, float speed, Rnd rnd) {
    const float step = speed / kRate;
    LowPass top, low, wobble, edge;
    low.set(700 * speed);
    wobble.set(70 * speed);
    edge.set(2500 * speed);
    const float lasts = b.gas * (.92f + .16f * rnd()), level = force * (.9f + .2f * rnd()) * 1.15f;
    Fade jet(lasts * .45f, step), rest(lasts * 1.25f, step);
    for (int i = at; i < int(dry.size()); i++) {
        const float x = (i - at) * step;
        if (x > lasts * 8) break;
        if ((i - at) % 32 == 0) top.set((2600 + 8500 * std::exp(-x / (lasts * 1.1f))) * speed);
        float v = top.run(rnd() * 2 - 1);
        v -= low.run(v);
        const float gust = 1 + 5 * wobble.run(rnd() * 2 - 1);  // turbulence is never regular
        v -= .55f * (v - edge.run(v));                         // the treble setting, applied right after, already raises it
        dry[i] += level * v * std::max(.2f, gust) * (x < .0035f ? smooth(0, .0035f, x) : 1.f) * (.8f * jet.next() + .5f * rest.next());
    }
}

// The snap of a small gun: a high whip of a few milliseconds, then a short trail that loses its treble within a few hundredths of a
// second. If it were longer or brighter, it would sound like white noise. The length comes from the surroundings. Added after the
// saturation, which would crush it.
template <class Rnd>
void addSnap(std::vector<float>& dry, int at, float amp, float speed, Rnd rnd) {
    const float step = speed / kRate;
    LowPass under, top, low, air;
    under.set(1500 * speed);
    top.set(9000 * speed);
    low.set(350 * speed);
    Fade whip(.0045f, step), early(.02f, step), trail(.09f, step);
    for (int i = at; i < int(dry.size()); i++) {
        const float x = (i - at) * step;
        if (x > .5f) break;
        if ((i - at) % 32 == 0) air.set((900 + 6500 * std::exp(-x / .024f)) * speed);
        float hit = top.run(rnd() * 2 - 1), hiss = air.run(rnd() * 2 - 1);
        hit -= under.run(hit);
        hiss -= low.run(hiss);
        const float on = x < .0002f ? x / .0002f : 1.f, late = smooth(.002f, .012f, x) * (1 - smooth(.35f, .5f, x));
        dry[i] += amp * (2.8f * hit * on * whip.next() + hiss * late * (.45f * early.next() + .75f * trail.next()));
    }
}

}  // namespace detail

// Share of the pistol snap in this shot; a suppressor leaves none.
inline float snapOf(const Settings& s, const Shot& shot) { return s.snap * shot.blast.snap * (1 - clamp01(s.suppressor)); }

// most: requested length, in samples
inline Source fire(const Settings& s, const Shot& shot, int most) {
    Source o;
    const float speed = std::clamp(s.speed, .2f, 1.f), gap = 60.f / std::max(60.f, shot.rpm) / speed;
    const float quiet = clamp01(s.suppressor), blast = 1 - quiet;  // the suppressor removes the blast and nothing else
    o.body = int((gap * (std::max(1, shot.count) - 1) + .5f / speed) * kRate) + (shot.blast.decay > .08f ? int(.6f / speed * kRate) : 0);
    o.body = std::min(most, o.body);
    const int n = std::min(most, o.body + 2400);  // beyond this, the source is silent
    std::vector<float>& dry = o.dry;
    dry.assign(n, 0.f);
    uint32_t rng = shot.seed * 2654435761u + 1;
    auto rnd = [&] {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return float(rng & 0xffffff) / 0xffffff;
    };

    for (int k = 0; k < shot.count; k++) {
        const int at = int(k * gap * kRate);
        o.starts.push_back(at);
        const Sample& take = *(*shot.takes)[(k + shot.seed) % shot.takes->size()];
        const float pitch = (1 + (rnd() - .5f) * .03f) * speed, level = s.shot * db((rnd() - .5f) * 1.5f) * take.gain;
        const double step = double(pitch) * take.rate / kRate;
        for (int i = at; i < n; i++) {
            const double p = (i - at) * step;
            if (p >= take.frames()) break;
            const float ms = float(p / take.rate * 1000);  // the end of the recording fades too fast, so it is raised
            dry[i] += level * take.at(p, 0) * (1 + blast * 3.5f * smooth(6, 45, ms) * (1 - smooth(65, 90, ms)));
        }
        const float amp = blast * s.shot * shot.blast.level * (.9f + .2f * rnd());
        if (amp > 0) detail::addBlast(dry, at, shot.blast, amp, speed, rnd);
        if (s.body > 0) detail::addThump(dry, at, s.body, speed);
    }
    if (s.punch > 0) {
        const float k = 1 + 5 * s.punch, g = 1 / std::tanh(k) * (1 + .25f * s.punch);
        for (float& x : dry)
            if (x != 0) x = std::tanh(x * k) * g;
    }
    if (const float snap = snapOf(s, shot); snap > 0) {  // less mass below 700 Hz, more snap
        LowPass split;
        split.set(700 * speed);
        const float mass = db(-2.5f * snap), rest = db(-3 * snap), amp = snap * std::min(1.5f, s.shot);
        for (float& x : dry) x = (x - split.run(x) * (1 - mass)) * rest;
        for (int at : o.starts) detail::addSnap(dry, at, amp, speed, rnd);
    }
    if (quiet > 0) {  // body for the small guns, then the gas
        if (const float h = quiet * s.hush; h > 0 && (shot.blast.warm != 0 || shot.blast.dull != 0)) {
            Bell warm, dull;
            warm.set(280 * speed, .8f, shot.blast.warm * h);
            dull.set(2300 * speed, .9f, shot.blast.dull * h);
            for (float& x : dry) x = dull.run(warm.run(x));
        }
        if (const float force = quiet * s.breath * s.shot * shot.blast.gasLevel; force > 0)
            for (int at : o.starts) detail::addGas(dry, at, shot.blast, force, speed, rnd);
    }
    // Treble: up to 12 dB, everything above 2500 Hz; beyond that, only the air above 5500 Hz, otherwise it sounds like plastic
    const float shine = detail::level(std::min(s.bright, 12.f)), more = detail::level(std::max(0.f, s.bright - 12));
    LowPass split, air;
    split.set(2500);
    air.set(5500);
    for (float& x : dry) {
        float lo = split.run(x);
        x = lo + (x - lo) * shine;
        if (more > 1) {
            lo = air.run(x);
            x = lo + (x - lo) * more;
        }
    }
    o.busy = n;
    while (o.busy > 0 && std::fabs(dry[o.busy - 1]) < 1e-7f) o.busy--;
    o.busy = std::min(n, o.busy + 480);
    return o;
}

}  // namespace gs
