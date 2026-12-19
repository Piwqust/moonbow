#pragma once
// Where the control bar's card stands (interface.barStyle = card) and how drags move it. Only
// arithmetic, so tests/core_tests.cpp can check it.
#include "ui/Types.h"

#include <cstdio>
#include <string>

namespace app::card {

inline constexpr float kMargin = 16;  // the nearest it comes to the edges of the picture
inline constexpr float kSnap = 12;    // this near the middle or an edge it sticks there

struct Place {
    // How far along its free way it stands: 0 left / top, 0.5 the middle, 1 right / bottom. So it
    // keeps its corner or the middle in a window of any size, and can't end up outside one.
    float fx = 0.5f, fy = 1;
    float w = 0;  // its width in DIPs; 0: the shape's own
    bool operator==(const Place&) const = default;

    std::string Serialize() const {
        char s[64];
        snprintf(s, sizeof s, "%.4f,%.4f,%.0f", fx, fy, w);
        return s;
    }
    static Place Parse(const std::string& s) {
        Place p;
        float x = 0, y = 0, w = 0;
        if (sscanf_s(s.c_str(), "%f,%f,%f", &x, &y, &w) != 3 || !(x >= 0 && x <= 1 && y >= 0 && y <= 1 && w >= 0 && w < 10000))
            return p;
        return {x, y, w};
    }
};

// The room its top left corner can move in.
inline ui::Rect FreeWay(const ui::Rect& area, float w, float h) {
    return {area.x + std::min(kMargin, std::max(0.0f, (area.w - w) / 2)), area.y + std::min(kMargin, std::max(0.0f, (area.h - h) / 2)),
            std::max(0.0f, area.w - w - 2 * kMargin), std::max(0.0f, area.h - h - 2 * kMargin)};
}

inline ui::Rect RectFor(const Place& p, const ui::Rect& area, float w, float h) {
    const ui::Rect way = FreeWay(area, w, h);
    return {std::round(way.x + way.w * p.fx), std::round(way.y + way.h * p.fy), w, h};
}

// The place of a card whose top left corner is at (x, y), brought inside `area`; with `snap` it
// sticks to the middle (across) and to the edges.
inline Place At(const Place& was, const ui::Rect& area, float x, float y, float w, float h, bool snap) {
    const ui::Rect way = FreeWay(area, w, h);
    auto along = [snap](float v, float from, float length, bool middle, float keep) {
        if (length <= 0) return keep;
        const float d = std::clamp(v - from, 0.0f, length);
        if (snap) {
            if (middle && std::fabs(d - length / 2) <= kSnap) return 0.5f;
            if (d <= kSnap) return 0.0f;
            if (length - d <= kSnap) return 1.0f;
        }
        return d / length;
    };
    return {along(x, way.x, way.w, true, was.fx), along(y, way.y, way.h, false, was.fy), was.w};
}

// Its left (edge -1) or right (edge 1) side pulled by `dx` from where the drag began (`from`). In the
// middle both sides move, so it stays there; elsewhere the other side stays put.
inline Place Pulled(const Place& was, const ui::Rect& area, const ui::Rect& from, float dx, int edge, float minW) {
    const bool middle = was.fx == 0.5f;
    const float most = middle     ? area.w - 2 * kMargin
                       : edge > 0 ? area.Right() - kMargin - from.x
                                  : from.Right() - kMargin - area.x;
    const float w = std::round(std::clamp(from.w + dx * edge * (middle ? 2 : 1), std::min(minW, most), std::max(minW, most)));
    Place p = At(was, area, edge > 0 ? from.x : from.Right() - w, from.y, w, from.h, false);
    if (middle) p.fx = 0.5f;
    p.w = w;
    return p;
}

}  // namespace app::card
