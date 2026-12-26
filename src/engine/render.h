// Renders a shot as it reaches both ears by all its paths.
#pragma once
#include "bullet_sound.h"
#include "terrain.h"
#include "gunshot.h"

namespace gs {

// The mod computes a shot in two steps: the start (direct sound, reflections, first bounces), then the rest while the start is already
// playing.
struct Part {
    bool first = true;
    int from = 0, to = 1 << 30;  // piece of the room response, in samples
    bool raw = false;            // no limiter and no useless silence: the final mix takes care of that
    int skip = 0;  // removed from the start. In the game the bullet hits at the moment of the shot, so time zero is the hit, not the firing
    float farFrom = 0,
          farTo = 1e9f;  // which distant echoes, in seconds after the shot: each batch uses the current head direction
};

// Time between the arrival of the bullet and the arrival of the gunshot, in seconds. Zero if the bullet is slower than sound: the shot
// is then heard at the moment of the hit.
inline float hitGap(const Ballistics& g, float dist) {
    if (g.v * std::exp(-g.k * dist) <= kSound) return 0;
    return std::max(0.f, dist / kSound - std::expm1(g.k * dist) / (g.k * g.v));
}

struct Result {
    std::vector<float> pcm;
    float direct = 0, echo = 0, reverb = 0, tail = 0, shock = 0;  // energy per layer
};

// Everything the engine knows about the surroundings for one shot.
struct Acoustics {
    Horizon horizon;
    Bounces mine, his;  // his: bounces around the shooter, heard through a wall
    std::vector<Mirror> mirrors;
    float open = 0;  // 1 in open country, 0 indoors
    float sky = 1;   // open sky above the listener
    BulletField balls;
};

// Openness of a place: share of open sky around the shooter.
inline float openness(const Bounces& b) { return b.open(); }

inline float limit(float x) {
    const float a = std::fabs(x);
    return a < .7f ? x : std::copysign(.7f + .3f * std::tanh((a - .7f) / .3f), x);
}
inline void limit(float& l, float& r) {  // both ears drop together, so the direction stays
    const float a = std::max(std::fabs(l), std::fabs(r));
    if (a < .7f) return;
    const float g = limit(a) / a;
    l *= g;
    r *= g;
}

class Render {
    const Settings& s;
    const Listener& me;
    const Acoustics& ac;
    const Shot& shot;
    const Part& part;
    const Source* src = nullptr;

    // What distance and walls do to the sound, computed once
    const float speed = std::clamp(s.speed, .2f, 1.f);
    const Vec3 to = shot.pos - me.pos;
    const float dist = len(to), metres = std::max(1.f, dist);
    const float seen = clamp01(shot.path.visible), reach = shot.path.reach(), occl = 1 - reach;  // occl: what goes through a wall
    // Gunshots carry far: softer falloff than around the listener
    const float soft = std::pow(metres, .42f), carry = std::pow(metres, .14f);
    const float att = std::pow(1 / metres, .75f) * soft;
    const Muffle block = throughWall(shot.path.mass, s.walls);
    const float airHz = throughAir(dist, s.air);
    const float share = .9f * occl;  // a wall in between: the distance still gets over it a little
    const float farHz = both(airHz, 20000 * std::pow(block.hz / 20000, share));
    const float roundHz = both(airHz, 20000 * std::pow(block.hz / 20000, .5f * occl));  // bounces go around the obstacle: muffled by half
    const float thru =
        std::pow(1 / metres, .4f) * block.gain * (1 + smooth(40, 300, shot.path.mass)) * occl;  // through a wall: dull, but present
    // The distance fades as the shooter gets farther
    const float away = std::pow(1 / std::max(1.f, dist / 4), .5f) * (1 - .5f * occl) * carry;
    const float farGain = s.distant * smooth(.25f, .85f, ac.open) * ac.sky;
    // A suppressor sends the sound more evenly
    const Muzzle muzzle{shot.aim, shot.aimed ? s.muzzle * (1 - .5f * s.suppressor) : 0.f};
    const Hear his = hear(to, me, smooth(.3f, 3, dist));  // where the shooter is
    const float snap = snapOf(s, shot);                   // pistols: the surroundings respond longer, and brighter up close
    const float hold = s.length * (1 + .25f * snap), wear = s.wear * (1 - .15f * std::min(1.f, snap) * (1 - smooth(8, 25, dist)));
    const int lag = std::max(0, int(dist / kSound / speed * kRate) - part.skip);  // arrival of the direct sound
    int n = 0;
    std::vector<float> L, R;
    Result out;

    int length() const {
        const float last = 60.f / std::max(60.f, shot.rpm) / speed * float(std::max(1, shot.count) - 1);  // start of the last shot
        const float room = std::max({ac.mine.rt60 * hold, ac.his.rt60 * hold, s.tail > 0 && ac.open > .01f ? 1.9f : 0.f});
        const float ball = bulletSeconds(ac.balls, s, me.pos);
        float secs = last + dist / kSound + (.8f + std::min(3.2f, room)) / speed;
        if (farGain > 1e-3f) secs = std::max(secs, last + dist / kSound + (kFarEnd + .5f) / speed);
        if (ball > 0) secs = std::max(secs, last + ball / speed);
        return std::max(0, int(std::min(12.f, secs) * kRate) - part.skip);
    }
    void mix(int i, float l, float r, float& energy) {
        L[i] += l;
        R[i] += r;
        energy += l * l + r * r;
    }

    // The direct path: distance, air, edge of an obstacle, wall in between
    void direct() {
        LowPass air, wall, edge;
        edge.set(900);
        air.set(airHz * speed);
        wall.set(block.hz * speed);
        const float low = aroundEdge(shot.path.detour, 250) * (reach - seen), high = aroundEdge(shot.path.detour, 2500) * (reach - seen);
        Spat place;
        place.set(his, speed);
        // The player's own shot: the recording as is
        Tilt front(muzzle.low(to * -1), muzzle.high(to * -1), smooth(.5f, 3, dist), speed);
        for (int i = 0; i < src->busy && i + lag < n; i++) {
            const float x = air.run(front.run(src->dry[i])) * att, lo = edge.run(x);
            const float y = x * seen + lo * low + (x - lo) * high + wall.run(x) / att * thru;
            out.direct += place.add(y, i + lag, L, R);
        }
    }

    // In a building, a distant shot brushes past walls full of doors, frames and furniture, so every reflection arrives blurred,
    // especially in the treble. Without this, several perfect copies less than a millisecond apart sound like a pipe.
    struct Blur {
        static constexpr int kTaps = 14;
        int at[kTaps];
        float g[kTaps], keep;
        Blur(float amount, int order, uint32_t seed) {
            uint32_t rng = seed * 2654435761u + 97;
            float sum = 0;
            const float last = .003f + .0015f * order;
            for (int k = 0; k < kTaps; k++) {
                rng ^= rng << 13;
                rng ^= rng >> 17;
                rng ^= rng << 5;
                const float t = (k + float(rng >> 8 & 0xffff) / 65536) / kTaps;
                at[k] = int(t * last * kRate);
                g[k] = std::exp(-2.5f * t) * (rng & 1 ? 1.f : -1.f);
                sum += g[k] * g[k];
            }
            const float spread = .85f * amount;  // share of the treble energy that scatters
            for (float& x : g) x *= std::sqrt(spread / sum);
            keep = std::sqrt(1 - spread);
        }
    };

    // The sharp reflection of each wall, from the exact position of the shooter's image
    void echoes() {
        const float own = std::max(s.flutter, smooth(2, 8, dist));  // from wall to wall, for the player's own shots
        const float rough = s.blend * smooth(2, 12, dist) * (1 - ac.open);
        std::vector<float> high, mixed;
        uint32_t count = 0;
        for (auto& p : ac.mirrors) {
            const int delay = std::max(lag, int(p.path / kSound / speed * kRate) - part.skip);
            // Softened falloff: a real gunshot is far louder than headphones can reproduce.
            const float g = s.echo * p.gain * std::pow(1 / std::max(1.f, p.path), .75f) * soft * (p.order > 1 ? own : 1.f) *
                            (p.floor ? s.floor * (1 - ac.open) : 1.f);
            if (delay >= n || g < 1e-4f) continue;
            Spat place;
            place.set(hear(p.from, me), speed);
            LowPass lp;
            lp.set(both(both(p.cutoff / (1 + p.path / 120), airHz), wear > 0 ? worn(p.path, float(p.order), wear) : 20000));
            const Vec3 leaves = p.way[p.way.size() - 2] - shot.pos;  // where the sound leaves the barrel
            Tilt tilt(p.low * muzzle.low(leaves), p.high * muzzle.high(leaves), 1, speed);
            const int busy = std::min(src->busy, n - delay);
            count++;
            if (rough < .01f) {
                for (int i = 0; i < busy; i++) out.echo += place.add(lp.run(tilt.run(src->dry[i])) * g, i + delay, L, R);
                continue;
            }
            const Blur blur(rough, p.order, count);
            LowPass split;
            split.set(700 * speed);
            high.resize(size_t(busy));
            mixed.resize(size_t(busy));
            for (int i = 0; i < busy; i++) {
                const float x = lp.run(tilt.run(src->dry[i])) * g, lo = split.run(x);
                high[i] = x - lo;
                mixed[i] = lo + high[i] * blur.keep;
            }
            for (int k = 0; k < Blur::kTaps; k++) {  // one copy at a time: eight samples per instruction
                const int late = int(blur.at[k] / speed);
                const __m256 gain = _mm256_set1_ps(blur.g[k]);
                int i = 0;
                for (; i + 8 <= busy - late; i += 8)
                    _mm256_storeu_ps(&mixed[i + late], _mm256_fmadd_ps(_mm256_loadu_ps(&high[i]), gain, _mm256_loadu_ps(&mixed[i + late])));
                for (; i < busy - late; i++) mixed[i + late] += high[i] * blur.g[k];
            }
            for (int i = 0; i < busy; i++) out.echo += place.add(mixed[i], i + delay, L, R);
        }
    }

    // Applies the response of a place to the gunshot. behind: the shooter's place, heard through a wall.
    void room(const Bounces& b, float amount, float far_, bool behind) {
        Echoing e;
        e.amount = amount;
        e.length = hold;
        e.speed = speed;
        e.seed = 5;
        e.metres = dist;
        e.farDelay = dist / kSound;
        e.most = part.to;
        e.blend = s.blend > 0;
        e.wear = wear;
        if (!behind) {
            e.dist = dist;
            e.far_ = far_;
            e.airHz = roundHz;
            e.farHz = farHz;
            e.most += part.skip;
        }
        Response r = response(b, e);
        // The sound of the shooter's place still has to travel here; that of the listener's place already includes the whole trip.
        for (std::vector<float>* v : {&r.ir.l, &r.ir.r}) {
            if (behind)
                v->insert(v->begin(), lag, 0.f);
            else
                v->erase(v->begin(), v->begin() + std::min<size_t>(v->size(), part.skip));
            if (int(v->size()) > part.to) v->resize(part.to);
            std::fill_n(v->begin(), std::min<size_t>(v->size(), part.from), 0.f);
        }
        if (part.from >= int(r.ir.size())) return;
        convolve(src->dry, src->body, r.ir);
        const int end = std::min(n, int(r.ir.size()));
        float sum = 0;
        if (behind) {
            LowPass wl, wr;
            wl.set(both(block.hz * 1.4f, airHz) * speed);
            wr = wl;
            Spat door;
            door.set(his, speed);
            for (int i = 0; i < end; i++) {  // what comes through is mostly on the shooter's side
                const float l = wl.run(r.ir.l[i]), q = wr.run(r.ir.r[i]);
                sum += door.add((l + q) * .64f, i, L, R);
                mix(i, l * .4f, q * .4f, sum);
            }
        } else
            for (int i = 0; i < end; i++) mix(i, r.ir.l[i], r.ir.r[i], sum);
        const float f = r.far2 / std::max(1e-12f, r.far2 + r.near2);
        out.tail += sum * f;
        out.reverb += sum * (1 - f);
    }

    // The recorded tail: full in open country, quieter as the place closes in
    void recordedTail() {
        const float g = s.tail * ac.open * away * shot.tail->gain * 5.f * (1 + .4f * snap);
        if (g <= 1e-4f) return;
        struct Veil {
            LowPass air, wall;
            float share, gain;
            float run(float x) {
                x = air.run(x);
                return share > 0 ? x * (1 - share) + wall.run(x) * share * gain : x;
            }
        };
        const float point = .75f * smooth(3, 15, dist),
                    around = 1 - .7f * point;  // someone else's tail mostly comes from them; the player's own surrounds the player
        const double step = double(speed) * shot.tail->rate / kRate;
        Spat place;
        place.set(his, speed);
        for (int at : src->starts) {
            Veil l;
            l.air.set(airHz * speed);
            l.wall.set(block.hz * speed);
            l.share = share;
            l.gain = block.gain;
            Veil r = l;
            const int from = at + lag, end = int(std::min<int64_t>(n, from + int64_t(std::ceil(shot.tail->frames() / step))));
            for (int i = from; i < end; i++) {
                const double p = (i - from) * step;
                const float x = l.run(shot.tail->at(p, 0) * g), y = r.run(shot.tail->at(p, 1) * g);
                if (point > 0) out.tail += place.add((x + y) * .64f * point, i, L, R);
                mix(i, x * around, y * around, out.tail);
            }
        }
    }

    // The distance: terrain echoes
    void distance() {
        std::vector<FarEcho> echoes = farEchoes(ac.horizon, me.pos, shot.pos, s.distantTime, shot.seed);
        std::erase_if(echoes, [&](const FarEcho& e) { return e.t < part.farFrom || e.t >= part.farTo; });
        for (FarEcho& e : echoes) e.gain *= muzzle.gain(e.dir, 1);
        FarSound f;
        f.own = shot.tail;
        f.all = shot.tails;
        f.gain = farGain * 7.5f * std::pow(std::max(.2f, shot.blast.tail), -.45f) * std::pow(1 / std::max(1.f, dist / 8), .35f) *
                 (1 - .5f * occl);
        f.quiet = clamp01(s.suppressor);
        f.speed = speed;
        f.dark = farHz;
        const float gap = 60.f / std::max(60.f, shot.rpm) / speed;
        for (int k = 0; k < shot.count; k++) out.tail += float(addFar(echoes, f, me, lag + int(k * gap * kRate), L, R));
    }

    // The ear: under water, then ringing
    void ear() {
        if (s.underwater > 0)
            for (auto* side : {&L, &R}) {
                LowPass w;
                w.set(420);
                const float a = clamp01(s.underwater);
                for (float& x : *side) x += (w.run(x) * 1.3f - x) * a;
            }
        if (s.ears > 0 && src) {
            LowPass a, b;
            a.set(700);
            b.set(700);
            const float loud = std::max(.15f, 1 - occl) * att, fall = std::exp(-1 / (kRate * .9f));
            float e = 0;
            size_t k = 0;
            for (int i = 0; i < n; i++) {
                while (k < src->starts.size() && i >= src->starts[k] + lag) {
                    e = std::min(1.f, e + s.ears * loud);
                    k++;
                }
                e *= fall;
                const float m = .85f * e;  // the ringing starts only with the first part of the shot, not again with every part
                const float ring = part.first ? float(std::sin(2 * kPi * 6200.0 * i / kRate)) * .03f * e : 0.f;
                L[i] += (a.run(L[i]) - L[i]) * m + ring;
                R[i] += (b.run(R[i]) - R[i]) * m + ring;
            }
        }
    }

public:
    Render(const Settings& s, const Listener& me, const Acoustics& ac, const Shot& shot, const Part& part)
        : s(s), me(me), ac(ac), shot(shot), part(part), n(length()) {}

    int samples() const { return n; }

    Result run(const Source* ready) {
        Source own;
        const bool wet = s.reverb > 0 || s.tail > 0;
        src = ready;
        if (!src && (part.first || wet || s.ears > 0)) {
            own = fire(s, shot, n);
            src = &own;
        }
        L.assign(n, 0.f);
        R.assign(n, 0.f);
        if (part.first) direct();
        if (part.first && s.echo > 0) echoes();
        if (wet) {
            // In open terrain, the recorded tail takes over from the simulated part.
            room(ac.mine, s.reverb * std::sqrt(carry) * (1 + .35f * snap), s.tail * away * (1 - .7f * ac.open) * ac.sky, false);
            if (occl > .02f && ac.his.level > 0) room(ac.his, s.reverb * thru, 0, true);
        }
        if (part.first && shot.tail) recordedTail();
        if (farGain > 1e-3f && (!part.raw || !part.first)) distance();
        if (part.first && !ac.balls.flights.empty()) {
            const BulletEnergy e = addBullets(s, me, ac.balls, src->starts, speed, shot.seed, L, R);
            out.shock = e.shock;
        }
        ear();

        int end = n;
        if (part.raw)
            while (end > 0 && std::fabs(L[end - 1]) + std::fabs(R[end - 1]) < 2e-6f) end--;
        out.pcm.resize(size_t(end) * 2);
        const float level = s.volume * .6f;
        for (int i = 0; i < end; i++) {
            float l = L[i] * level, r = R[i] * level;
            if (!part.raw) {
                const float fade = std::min(1.f, (n - i) / (.05f * kRate));
                limit(l, r);
                l *= fade;
                r *= fade;
            }
            out.pcm[size_t(i) * 2] = l;
            out.pcm[size_t(i) * 2 + 1] = r;
        }
        return std::move(out);
    }
};

// ready: the gunshot already computed by fire(), to avoid doing it again for every part.
inline Result render(const Settings& s, const Listener& me, const Acoustics& ac, const Shot& shot, const Part& part = {},
                     const Source* ready = nullptr) {
    return Render(s, me, ac, shot, part).run(ready);
}

}  // namespace gs
