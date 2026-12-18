#pragma once
// Which refresh rate of a screen shows a video evenly (video.matchRefresh; app/Desktop). Pure, tested.

#include <cmath>
#include <vector>

namespace video {

// Windows lists rates as whole numbers: 23, 59 and 119 stand for 24, 60 and 120 / 1.001.
inline double RealRate(int hz) {
    for (int base : {24, 30, 48, 60, 72, 120, 144, 240})
        if (hz == base - 1) return base / 1.001;
    return hz;
}

// How far a frame is from lasting a whole number of refreshes: 0 is even, 24 fps on 60 Hz is 0.17.
inline double RateError(double rate, double fps) {
    const double k = std::round(rate / fps);
    return k < 1 ? 1.0 : std::abs(rate / (fps * k) - 1);
}

// The rate to switch to, 0 to stay: the current one does (a repeated frame every 40 s is not worth a
// black screen), or none is even. The exact family first (23.976 on 119.88, not on 120), then the highest.
inline int PickRate(const std::vector<int>& listed, int current, double fps) {
    constexpr double kNear = 0.0015, kExact = 0.0003;
    if (!(fps >= 10 && fps <= 250) || RateError(RealRate(current), fps) <= kNear) return 0;
    int best = 0;
    bool bestExact = false;
    for (int hz : listed) {
        const double err = RateError(RealRate(hz), fps);
        if (err > kNear) continue;
        const bool exact = err <= kExact;
        if (!best || (exact && !bestExact) || (exact == bestExact && hz > best)) best = hz, bestExact = exact;
    }
    return best;
}

}  // namespace video
