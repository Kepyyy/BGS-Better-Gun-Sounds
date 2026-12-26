// Filters and playback of the recordings.
#pragma once
#include "base.h"

namespace gs {

struct LowPass {  // 2-pole low-pass
    float b0 = 1, a1 = 0, y1 = 0, y2 = 0;
    void set(float hz) {
        a1 = hz >= 19000 ? 0 : std::exp(-2 * kPi * hz / kRate);
        b0 = 1 - a1;
    }
    float run(float x) {
        y1 = b0 * x + a1 * y1;
        y2 = b0 * y1 + a1 * y2;
        return y2;
    }
};

struct Bell {  // bell filter (RBJ): raises or lowers a band
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    void set(float hz, float q, float gain) {
        const float A = std::pow(10.f, gain / 40), w = 2 * kPi * hz / kRate, al = std::sin(w) / (2 * q), n = 1 + al / A;
        b0 = (1 + al * A) / n;
        b1 = a1 = -2 * std::cos(w) / n;
        b2 = (1 - al * A) / n;
        a2 = (1 - al / A) / n;
    }
    float run(float x) {
        const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }
};

struct Tilt {  // one volume for the bass, another for the treble; amount: 0 = nothing
    float low, high;
    LowPass split;
    Tilt(float low, float high, float amount, float speed) : low(1 + (low - 1) * amount), high(1 + (high - 1) * amount) {
        split.set(700 * speed);
    }
    float run(float x) {
        if (low == 1 && high == 1) return x;
        const float lo = split.run(x);
        return lo * low + (x - lo) * high;
    }
};

struct Fade {  // exponential fade computed step by step: much cheaper than an exponential per sample
    double v = 1, k;
    Fade(float seconds, float step) : k(std::exp(-double(step) / seconds)) {}
    float next() {
        const float o = float(v);
        v *= k;
        return o;
    }
};

struct Sample {
    std::vector<float> data;
    int channels = 1;  // 1 or 2
    float rate = kRate;
    float gain = 1;
    int frames() const { return int(channels == 2 ? data.size() / 2 : data.size()); }
    float at(double pos, int ch) const {  // cubic interpolation
        const int i = int(std::floor(pos)), n = frames(), c = std::min(ch, channels - 1);
        const float f = float(pos - i);
        float a, b, d, e;
        if (i >= 1 && i + 2 < n) {
            const float* p = &data[size_t(i - 1) * channels + c];
            a = p[0], b = p[channels], d = p[2 * channels], e = p[3 * channels];
        } else {
            const auto s = [&](int k) { return k < 0 || k >= n ? 0.f : data[size_t(k) * channels + c]; };
            a = s(i - 1), b = s(i), d = s(i + 1), e = s(i + 2);
        }
        return b + .5f * f * (d - a + f * (2 * a - 5 * b + 4 * d - e + f * (3 * (b - d) + e - a)));
    }
};

struct Shelf {  // shelf filter: raises or lowers everything below about 200 Hz
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1[2] = {}, x2[2] = {}, y1[2] = {}, y2[2] = {};
    void set(float gain) {
        const float A = std::pow(10.f, gain / 40), w = 2 * kPi * 200 / kRate, c = std::cos(w), q = std::sin(w) * std::sqrt(2.f * A),
                    a0 = (A + 1) + (A - 1) * c + q;
        b0 = A * ((A + 1) - (A - 1) * c + q) / a0;
        b1 = 2 * A * ((A - 1) - (A + 1) * c) / a0;
        b2 = A * ((A + 1) - (A - 1) * c - q) / a0;
        a1 = -2 * ((A - 1) + (A + 1) * c) / a0;
        a2 = ((A + 1) + (A - 1) * c - q) / a0;
    }
    float run(float x, int c) {
        const float y = b0 * x + b1 * x1[c] + b2 * x2[c] - a1 * y1[c] - a2 * y2[c] + 1e-20f;
        x2[c] = x1[c];
        x1[c] = x;
        y2[c] = y1[c];
        y1[c] = y;
        return y;
    }
};

}  // namespace gs
