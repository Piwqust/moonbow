#pragma once
// Moving the picture by hand: zoom that keeps the point under the pointer, dragging a picture larger
// than its area, and looking around in a 360° video. Pure math (tests/core_tests.cpp); app/player/LiveState
// sends the results to mpv.

#include <algorithm>
#include <cmath>

namespace video {

struct PictureAt {
    double zoom = 0;            // log2 of the scale, mpv's video-zoom
    double panX = 0, panY = 0;  // in sizes of the shown picture, mpv's video-pan-x / y
};

struct PictureBox {
    double w = 0, h = 0;          // the picture as shown now, pixels
    double areaW = 0, areaH = 0;  // the room it has
    bool Larger() const { return w > areaW + 1 || h > areaH + 1; }
};

// How far the picture may go before its edge would come inside the area; 0 when it fits.
inline double PanLimit(double shown, double area) {
    return shown > area ? (1 - area / shown) / 2 : 0;
}

inline double ClampZoom(double zoom) {
    return std::clamp(zoom, -2.0, 3.0);
}

// How much of `left` (a zoom still to do) the next `ms` take: most of it soon, the rest softly, and it does end.
inline double GlideStep(double left, double ms) {
    const double after = left * std::exp(-ms / 50);
    return std::abs(after) < 0.002 ? left : left - after;
}

// `x`, `y`: the pointer, pixels from the middle of the area. The spot under it stays put.
inline PictureAt ZoomPicture(PictureAt p, double delta, double x, double y, const PictureBox& b) {
    double to = ClampZoom(p.zoom + delta);
    if (std::abs(to) < 1e-6) to = 0;
    const double k = std::exp2(to - p.zoom);
    auto axis = [k](double pan, double at, double shown, double area) {
        if (shown <= 0) return 0.0;
        const double limit = PanLimit(shown * k, area);
        return std::clamp(pan - at / shown * (1 - 1 / k), -limit, limit);
    };
    return {to, axis(p.panX, x, b.w, b.areaW), axis(p.panY, y, b.h, b.areaH)};
}

inline PictureAt DragPicture(PictureAt p, double dx, double dy, const PictureBox& b) {
    auto axis = [](double pan, double by, double shown, double area) {
        const double limit = PanLimit(shown, area);
        return shown > 0 ? std::clamp(pan + by / shown, -limit, limit) : 0.0;
    };
    return {p.zoom, axis(p.panX, dx, b.w, b.areaW), axis(p.panY, dy, b.h, b.areaH)};
}

// Where one looks in a 360° video: radians, `fov` from the top to the bottom of the picture
// (res/shaders/moonbow-360.glsl).
struct Look {
    double yaw = 0, pitch = 0, fov = 1.3;
};

// The picture follows the hand: what was under the pointer moves with it.
inline Look DragLook(Look l, double dx, double dy, double areaH) {
    constexpr double kPi = 3.14159265358979;
    if (areaH <= 0) return l;
    l.yaw = std::remainder(l.yaw - dx / areaH * l.fov, 2 * kPi);
    l.pitch = std::clamp(l.pitch + dy / areaH * l.fov, -kPi / 2, kPi / 2);
    return l;
}

inline Look ZoomLook(Look l, double delta) {
    l.fov = std::clamp(l.fov * std::exp2(-delta), 0.35, 2.1);
    return l;
}

}  // namespace video
