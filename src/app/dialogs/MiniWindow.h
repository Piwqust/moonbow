#pragma once
// A little Moonbow window that follows a set of parts (core/Parts.h), for the first run: sections come and go as
// they are switched, and without any of them it is the bare player. A picture, not a window: nothing in it is live.
#include "core/Parts.h"
#include "ui/Controls.h"

#include <array>

namespace app {

// Part of res/images/onboarding.jpg, in its pixels.
struct Still {
    float x, y, w, h;
};
inline constexpr Still kMetersStill{0, 427, 420, 308}, kScopesStill{420, 427, 420, 293};
void PaintStill(ui::Painter& p, const Still& still, const ui::Rect& to, float radius);

class MiniWindow : public ui::Widget {
public:
    // Drawn as a window of 1280 DIP made `scale` times smaller.
    explicit MiniWindow(float scale) : scale_(scale) {}
    void Show(const parts::Set& set, bool animate);
    void Paint(ui::Painter& p) override;
    void Describe(ui::A11y& a) override;

private:
    struct Fade : ui::AnimFloat {
        Fade() : AnimFloat(0, Impact::Paint) {}
    };
    class Canvas;
    void PaintLibrary(Canvas& c, float w, float h) const;
    void PaintPlayer(Canvas& c, float w, float h) const;

    float scale_;
    std::array<Fade, parts::kCount> on_;
    Fade library_;
};

}  // namespace app
