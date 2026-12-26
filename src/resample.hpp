// Changes the rate of sound: 48000 a second, two channels, floating point -> what the TV's sound has, 16 bits.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
class Resampler {
public:
    void set(double from, double to, int channels) {
        ch_ = channels;
        step_ = from / to;
        same_ = from == to;
        at_ = 0;
        past_.assign(size_t(TAPS) * 2, 0.0f);
        if (same_) return;
        // a low-pass filter (a sinc in a Kaiser window), kept at PHASES places between two moments
        const double cut = std::min(1.0, to / from) * 0.94, pi = 3.14159265358979323846;
        table_.resize(size_t(PHASES + 1) * TAPS);
        for (int p = 0; p <= PHASES; ++p) {
            double sum = 0;
            float* const row = &table_[size_t(p) * TAPS];
            for (int i = 0; i < TAPS; ++i) {
                const double d = i - (TAPS / 2 - 1) - double(p) / PHASES, r = d / (TAPS / 2), x = pi * cut * d;
                const double v =
                    std::fabs(r) >= 1 ? 0 : (std::fabs(x) < 1e-9 ? 1 : std::sin(x) / x) * bessel(9 * std::sqrt(1 - r * r));
                row[i] = float(v);
                sum += v;
            }
            for (int i = 0; i < TAPS; ++i) row[i] = float(row[i] / sum);
        }
    }
    // Adds to `out`; n and what is returned are counted in moments
    size_t run(const float* x, size_t n, std::vector<int16_t>& out) {
        size_t made = 0;
        if (same_) {
            for (size_t i = 0; i < n; ++i) put(x[2 * i], x[2 * i + 1], out);
            return n;
        }
        past_.insert(past_.end(), x, x + 2 * n);
        const size_t have = past_.size() / 2;
        for (; size_t(at_) + TAPS <= have; at_ += step_, ++made) {
            const size_t first = size_t(at_);
            const double f = (at_ - double(first)) * PHASES;
            const int p = int(f);
            const float b = float(f - p), a = 1 - b;
            const float* const k = &table_[size_t(p) * TAPS];
            const float* const s = &past_[first * 2];
            float l = 0, r = 0;
            for (int i = 0; i < TAPS; ++i) {
                const float w = k[i] * a + k[i + TAPS] * b;
                l += s[2 * i] * w;
                r += s[2 * i + 1] * w;
            }
            put(l, r, out);
        }
        const size_t gone = std::min(size_t(at_), have);
        past_.erase(past_.begin(), past_.begin() + ptrdiff_t(gone * 2));
        at_ -= double(gone);
        return made;
    }

private:
    static constexpr int TAPS = 64, PHASES = 256;
    static double bessel(double x) {
        double s = 1, t = 1;
        for (int i = 1; i < 40; ++i) {
            t *= x / (2 * i) * (x / (2 * i));
            s += t;
        }
        return s;
    }
    static int16_t whole(float v) { return int16_t(std::clamp(std::lround(v * 32768.0f), -32768l, 32767l)); }
    void put(float l, float r, std::vector<int16_t>& out) const {
        if (ch_ == 1) {
            out.push_back(whole((l + r) * 0.5f));
            return;
        }
        out.push_back(whole(l));
        out.push_back(whole(r));
        for (int i = 2; i < ch_; ++i) out.push_back(0);
    }
    int ch_ = 2;
    double step_ = 1, at_ = 0;
    bool same_ = true;
    std::vector<float> past_, table_;
};
