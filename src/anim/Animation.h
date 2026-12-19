#pragma once
// Vector animations as frames: Lottie (.json, .lottie), Telegram's stickers (.tgs) and animated SVG. rlottie, which
// Telegram itself uses, draws Lottie here; SVG, and Lottie with text, expressions or effects, go through Windows'
// WebView2 (WebFrames.h). anim/AnimStream.h hands the frames to mpv as a video.

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace anim {

struct Info {
    int w = 0, h = 0;
    double fps = 60;
    int frames = 1;
};

class Source {
public:
    virtual ~Source() = default;
    const Info& Get() const { return info_; }
    // Draws frame `n` into w * h pixels of premultiplied BGRA. May wait; `cancel` ends the wait (with false).
    virtual bool Frame(int n, uint32_t* px, const std::atomic<bool>& cancel) = 0;

protected:
    void ShowStill() { info_.fps = 1, info_.frames = 5; }  // a picture that doesn't move stays for 5 seconds
    Info info_;
};

// The short side frames are drawn at. They are vectors, and the player scales them on from here.
constexpr int kFullSide = 1080;

// Opens a file by what is in it, not by its name. Blocks: not for the UI thread. Null when it is no animation, or one
// that needs the browser when `browser` is off (a Lottie opens then too, without its text and effects).
std::unique_ptr<Source> Open(const std::wstring& path, int side = kFullSide, bool browser = true);

// w x h scaled so that the short side is `side` and the long one at most 16:9 of it.
void FitSide(double w, double h, int side, Info* info);

// Reads the file when only that can tell (.json): for a list of a folder's animations.
bool IsAnimationFile(const std::wstring& path);

}  // namespace anim
