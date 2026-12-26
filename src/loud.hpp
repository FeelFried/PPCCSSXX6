// Makes 16-bit sound louder. What would go over the top is turned down smoothly instead of being cut off.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
class Loud {
public:
    void run(int16_t* x, size_t n, int ch, uint32_t rate, float gain) {  // n: moments
        if (n == 0 || ch < 1) return;
        if (was_ < 0) was_ = gain;
        if (gain == 1 && was_ == 1 && hold_ > 0.999f) {
            hold_ = 1;
            return;
        }
        constexpr float TOP = 31000;
        const size_t step = std::max<size_t>(rate / 1000, 8), parts = (n + step - 1) / step;  // a millisecond at a time
        need_.assign(parts + 1, 1);
        const float to = gain;
        for (size_t p = 0; p < parts; ++p) {
            int peak = 0;
            for (size_t i = p * step * ch, e = std::min(n, (p + 1) * step) * ch; i < e; ++i)
                peak = std::max(peak, std::abs(int(x[i])));
            const float loud = peak * std::max(was_, to);
            if (loud > TOP) need_[p] = TOP / loud;
        }
        need_[parts] = need_[parts - 1];
        for (size_t p = parts; p-- > 0;)
            need_[p] = std::min(need_[p], need_[p + 1] + 0.12f);  // turned down a little before the loud place
        const float back = 1 - std::exp(-1.0f / (0.25f * 1000));  // and up again in a quarter of a second
        for (size_t p = 0; p < parts; ++p) {
            const float end = std::min({need_[p], need_[p + 1], hold_ + (1 - hold_) * back}), begin = std::min(hold_, need_[p]);
            const size_t a = p * step, e = std::min(n, a + step);
            for (size_t i = a; i < e; ++i) {
                const float g =
                    (was_ + (to - was_) * float(i) / float(n)) * (begin + (end - begin) * float(i - a) / float(e - a));
                for (int c = 0; c < ch; ++c) x[i * ch + c] = int16_t(std::clamp(std::lround(x[i * ch + c] * g), -32767l, 32767l));
            }
            hold_ = end;
        }
        was_ = to;
    }

private:
    float was_ = -1, hold_ = 1;
    std::vector<float> need_;
};
