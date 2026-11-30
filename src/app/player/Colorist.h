#pragma once
// The colorist's tools in the player (Settings > Colorist; all of it needs colorist.enabled):
//   - a view over the picture: false colour, zebras, clipping, luma or one channel alone. A GPU
//     shader at the end of mpv's chain (settings::SetColoristView), so it costs no CPU and follows
//     the picture settings; a label in the corner of the video says which view is on and how to
//     read it;
//   - frame guides over the video: safe areas, thirds, the centre, frame lines of another aspect;
//   - the colour picker: values of the pixel under the pointer, marked on the scopes too; a click
//     copies them;
//   - the Colorist submenu of the player's right-click menu, and the video's colour facts (matrix,
//     range, transfer) the scopes and the views need.
//   - the grade's before / after: the picture as it was left of a line you drag on the video, graded on
//     the right (the grade itself: app/player/GradeView);
//   - the grade's white balance: a click on something grey or white in the picture sets the gain wheel.
// The view, the guides, the picker and before / after last until the app closes: a new start shows
// the plain picture (with the grade, which is a setting).

#include "app/Signal.h"
#include "ui/Controls.h"
#include "video/Scopes.h"

#include <cstdint>
#include <string>
#include <vector>

namespace app {

enum class ColoristView { None, FalseColor, Zebra, Clip, Luma, Red, Green, Blue };

// The playing video's colour, from mpv's video-params.
struct VideoColor {
    int w = 0, h = 0;
    std::string matrix;     // "bt.709", "bt.601", "bt.2020-ncl" ...
    std::string levels;     // "limited", "full"
    std::string primaries;  // "bt.709", "bt.2020" ...
    std::string transfer;   // "bt.1886", "srgb", "pq", "hlg" ...
    std::string pixfmt;     // "yuv420p10" ...
    bool Hdr() const { return transfer == "pq" || transfer == "hlg"; }
};

class Colorist {
public:
    static Colorist& Get();
    // App, once mpv runs: the tools start watching the video if they are on.
    void PlayerReady();

    bool Enabled() const;  // colorist.enabled
    // A video is on screen: the tools have a picture to work on.
    bool HasPicture() const;

    ColoristView View() const { return view_; }
    // The same view again turns it off.
    void ToggleView(ColoristView v);
    void SetView(ColoristView v);
    bool Guides() const { return guides_; }
    void SetGuides(bool on);
    bool Picker() const { return picker_; }
    void SetPicker(bool on);
    // White balance for the grade: while on, the picker's next click on the picture sets the gain
    // wheel so that spot comes out grey (grade::BalanceGain), and the mode ends.
    bool BalancePick() const { return balance_; }
    void SetBalancePick(bool on);
    // Before / after: the line at a share of the picture's width; off: graded everywhere.
    bool Compare() const { return compare_; }
    void SetCompare(bool on);
    // The video area's mouse over the compare line: true when it is there (a press starts a drag).
    bool CompareHit(const ui::Rect& video, float x, float y, float scale) const;
    void CompareDragTo(const ui::Rect& video, float x, float scale);
    Signal<> changed;  // the view, the guides or the picker was turned on or off; the video's colour changed
    Signal<> sampled;  // the picker's sample moved or changed (repaint only)

    const VideoColor& Video() const { return video_; }
    scopes::Matrix ScopeMatrix() const;  // colorist.matrix, "auto" resolved from the video
    std::wstring MatrixName() const;     // "BT.709"
    std::wstring SourceText() const;     // "1920 × 1080 · BT.709 · limited · SDR"

    // The picker's sample, when the pointer is on the picture: where in the frame (0..1) and the
    // colour there.
    struct Sample {
        bool valid = false;
        double fx = 0, fy = 0;
        int px = 0, py = 0;  // frame pixel
        scopes::Rgb rgb;
    };
    const Sample& Picked() const { return sample_; }

    // PlayerView: guides, the view's label and the picker's readout over the video (window DIPs).
    void PaintOver(ui::Painter& p, const ui::Rect& video, float scale, bool chromeShown);
    // The video area's mouse while the picker is on: true when the picker took the event.
    bool PickerMove(const ui::Rect& video, float x, float y, float scale);
    void PickerLeave();
    bool PickerClick();

    // The Colorist submenu for the player's right-click menu (enabled only).
    ui::MenuItem Menu();
    // The video's picture inside `video` (window DIPs): mpv's margins (osd-dimensions) taken off.
    ui::Rect PictureRect(const ui::Rect& video, float scale) const;

    // Values in Settings > Colorist > Scale ("50.0 %", "126", "502"); `v` 0..1.
    static std::wstring Level(double v, int units, bool withUnit = true);
    static std::wstring ViewName(ColoristView v);

private:
    Colorist();
    void Start();           // observes mpv once the tools are on
    void SyncVideoColor();  // keeps g_coloristOut / g_coloristAuto in step with the playing video
    void ApplyView();       // the view's and the grade's shaders and their options, to mpv
    void RefreshSample();
    void Balance();  // the white balance click
    void OnEnabled();

    ColoristView view_ = ColoristView::None;
    bool guides_ = false, picker_ = false, compare_ = false;
    bool balance_ = false, pickerBefore_ = false;  // pickerBefore_: the picker was on when the balance pick began
    float split_ = 0.5f;
    bool started_ = false;
    VideoColor video_;
    // osd-dimensions: the video window's size and the picture's margins in it, in pixels.
    int osdW_ = 0, osdH_ = 0, ml_ = 0, mt_ = 0, mr_ = 0, mb_ = 0;
    Sample sample_;
    bool pointerIn_ = false;
    float pointerX_ = 0, pointerY_ = 0;  // window DIPs
    ui::Rect lastVideo_;
    float lastScale_ = 1;
    std::vector<uint64_t> observers_;
    ScopedConnection playerConn_, feedConn_;
};

}  // namespace app
