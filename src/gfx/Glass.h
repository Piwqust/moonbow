#pragma once
#include <windows.h>

#include <memory>

namespace gfx {

// A rounded plate of blurred glass over a window's child windows (mpv's video, its subtitles, the
// black bars) and under the window's own DirectComposition layer, where the controls are drawn.
// Direct2D can't blur the video: it lives in mpv's window. Windows' compositor can: a backdrop
// brush in a transparent child window above mpv's samples what DWM has drawn below it.
// UI thread only.
class Glass {
public:
    // The tint the blurred picture is mixed with: `density` 0 = only the picture, 1 = only the tint.
    struct Look {
        float r = 0, g = 0, b = 0, density = 0, sigma = 0;  // sigma: the blur, in pixels
        float rim = 0;                                      // the white edge's alpha
        bool operator==(const Look&) const = default;
    };

    static std::unique_ptr<Glass> Create(HWND parent);  // null when Windows can't
    ~Glass();

    // `at` and `radius` in pixels of the parent's client area. False: the compositor failed.
    bool Show(const RECT& at, float radius, float opacity, const Look& look);
    void Hide();

private:
    struct Impl;
    explicit Glass(std::unique_ptr<Impl> p);
    std::unique_ptr<Impl> p_;
};

}  // namespace gfx
