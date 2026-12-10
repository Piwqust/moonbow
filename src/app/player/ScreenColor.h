#pragma once
// Colour for the screen the player window is on. video/DisplayColor decides; this collects the facts
// (what Windows says about the screen: gfx/DisplayInfo, and the file's own colour data from mpv) and
// applies the answer as mpv options, live. The screen is read again when the player starts, a file
// starts, the window moves to another screen, Windows changes the display (HDR on or off, a profile)
// and when a colour setting changes; nothing is polled.
#include "app/Signal.h"
#include "gfx/DisplayInfo.h"
#include "video/DisplayColor.h"

#include <string>
#include <vector>

struct mpv_event_property;

namespace app {

class ScreenColor {
public:
    static ScreenColor& Get();

    // Once mpv is ready (LiveState).
    void Start();
    // Windows changed the display (MainWindow: WM_DISPLAYCHANGE), or the window came back to the front:
    // the screen is read again, since HDR can be switched while the player is in the background.
    void Refresh();
    // The window moved: only a move to another screen reads anything.
    void WindowMoved();

    struct Row {
        std::wstring label, value;
    };
    // What the colour report shows (app/player/ColorReport), in the interface language.
    struct Report {
        std::vector<Row> file, screen;
        std::vector<Row> picture;  // what the person set in the picture on top (hue, saturation, the grade...)
        std::wstring result;       // the decision in one line
    };
    Report Describe() const;
    // The plan as text, for the test command ("color"): the screen, the file, the route and the options set.
    std::string DebugText() const;

    const displaycolor::Plan& plan() const { return plan_; }
    Signal<> changed;

private:
    ScreenColor() = default;
    struct File {  // what the report says about the file besides its colour parameters
        std::string codec, profile;
        int dolbyProfile = 0;
        bool hdr10Plus = false;
    };

    void Update(bool readScreen);
    void ReadScreen();
    void OnVideoParams(const mpv_event_property& e);
    displaycolor::Choice ReadChoice();
    void Apply();
    std::wstring ProfileFile(const displaycolor::Gamut& gamut, displaycolor::Curve curve) const;

    bool started_ = false;
    HMONITOR monitor_ = nullptr;
    gfx::DisplayFacts facts_;
    displaycolor::Edid edid_;
    displaycolor::Screen screen_;
    displaycolor::Clip clip_;
    File file_;
    displaycolor::Choice choice_;
    displaycolor::Plan plan_;
    bool profileMissing_ = false;  // the file chosen in Settings is not there
    bool profileFailed_ = false;   // the profile built from the screen could not be written
    uint64_t paramsObserver_ = 0;
    uint64_t configToken_ = 0, gradeToken_ = 0;
    unsigned reads_ = 0;  // how many times the screen was read: the test command shows it
};

}  // namespace app
