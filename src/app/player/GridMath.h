#pragma once
// Where several pictures stand side by side (VideoGrid). Only arithmetic, so tests/core_tests.cpp can check it.
#include "ui/Types.h"

namespace app::grid {

struct Shape {
    int cols = 1, rows = 1;
    bool operator==(const Shape&) const = default;
};

// The split of `area` in which `n` pictures of this aspect (width / height) come out the largest; of two
// equal ones the one with fewer empty places.
inline Shape Fit(int n, const ui::Rect& area, float aspect, float gap) {
    Shape best;
    float most = -1;
    for (int cols = 1; cols <= n; ++cols) {
        const int rows = (n + cols - 1) / cols;
        const float w = (area.w - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        const float h = (area.h - gap * static_cast<float>(rows - 1)) / static_cast<float>(rows);
        const float shown = std::min(w, h * aspect);
        if (shown > most + 0.5f || (shown > most - 0.5f && cols * rows < best.cols * best.rows)) most = shown, best = {cols, rows};
    }
    return best;
}

// The place of picture `i` of `n`, of the pictures' own shape: they stand together in the middle of `area`, and so
// does a last row that is not full.
inline ui::Rect Cell(int i, int n, Shape s, const ui::Rect& area, float aspect, float gap) {
    const float cols = static_cast<float>(s.cols), rows = static_cast<float>(s.rows);
    const float w = std::min((area.w - gap * (cols - 1)) / cols, (area.h - gap * (rows - 1)) / rows * aspect), h = w / aspect;
    const int row = i / s.cols;
    const float inRow = static_cast<float>(std::min(s.cols, n - row * s.cols));
    return {area.Cx() - (inRow * (w + gap) - gap) / 2 + static_cast<float>(i % s.cols) * (w + gap),
            area.Cy() - (rows * (h + gap) - gap) / 2 + static_cast<float>(row) * (h + gap), w, h};
}

}  // namespace app::grid
