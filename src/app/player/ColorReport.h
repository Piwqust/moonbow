#pragma once
// The colour report over the video (video.colorReport, Ctrl+Shift+H): what the file's colours are, what
// the screen is and what the player does about it, in plain words. Painted by PlayerView at the top
// right, across from the statistics panel; clicks go through to the video.
#include "app/Signal.h"
#include "ui/Controls.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace app {

class ColorReportOverlay {
public:
    explicit ColorReportOverlay(std::function<void()> repaint);
    void SetShown(bool shown);
    bool Shown() const { return shown_; }
    // `avoid`: a box already on the video (the statistics): this one narrows to fit beside it, or goes
    // below it when there is no room.
    void Paint(ui::Painter& p, const ui::Rect& video, const ui::Rect& avoid);

private:
    struct Line {
        std::wstring label, value;
        float height = 0;
    };
    void Rebuild(float width);

    std::function<void()> repaint_;
    bool shown_ = false, dirty_ = true;
    std::vector<Line> file_, screen_, picture_;
    std::wstring result_;
    float builtWidth_ = 0, labelW_ = 0, valueW_ = 0, height_ = 0, resultH_ = 0;
    ScopedConnection changedConn_, languageConn_;
};

}  // namespace app
