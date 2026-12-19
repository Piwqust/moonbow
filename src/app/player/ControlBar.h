#pragma once
#include "app/Signal.h"
#include "app/player/CardPlace.h"
#include "core/Config.h"
#include "gfx/Glass.h"
#include "ui/Controls.h"

#include <memory>
#include <string>
#include <vector>

namespace audio {
class TrackWave;
}

namespace app {

// Items that can sit in the player control bar ("Customize Player" dialog).
enum class ControlId : uint8_t {
    Previous, PlayPause, Next, Time, Duration, Volume, Audio, Subtitles, Settings, Playlist,
    Spacer, Divider, Speed, Forward10, Backward10, Forward15, Backward15, Stop, Repeat, Shuffle,
    Record, Snapshot, PictureInPicture, Hdr, Zoom, RightSidebar, Quit, Preferences, GoHome,
    Thumbnail, FileName, ArtistName, FolderName, PlaylistName, Properties, Replay, Chapters,
    Favorite, Bookmark, Bookmarks, Playlists, Video,
    Count,
};

struct ControlInfo {
    ControlId id;
    const char* key;       // stable id stored in settings
    const wchar_t* label;  // English, for the customize dialog
    const char* icon;
    bool removable;        // play/pause and the seek bar always stay
};

const std::vector<ControlInfo>& AllControls();
// False for a button of a part of Moonbow that is switched off (core/Parts.h): it keeps its place, unseen.
bool ControlAvailable(ControlId id);
const ControlInfo& ControlInfoFor(ControlId id);
// False for what the card (interface.barStyle = card) has no room for: the spacers and the file's names.
bool ControlOnCard(ControlId id);

// Which items sit left and right of the seek bar.
struct ControlLayout {
    std::vector<ControlId> left, right;
    static ControlLayout Default();
    std::string Serialize() const;  // "prev,play,next,time|duration,volume,..."
    static ControlLayout Parse(const std::string& s);
};

// The layout in use; the customize dialog edits it through SetControlLayout.
const ControlLayout& CurrentControlLayout();
void SetControlLayout(const ControlLayout& layout);
Signal<>& ControlLayoutChanged();

// Player popovers anchored above the control bar (implemented in Panels.cpp).
// Tracks is the audio panel, Settings (and Speed) the playback one; Video only shows for video.
enum class PanelKind : uint8_t { Tracks, Subtitles, Settings, Queue, Chapters, Bookmarks, Speed, Video };
void TogglePlayerPanel(PanelKind kind, const ui::Rect& anchor);
void ClosePlayerPanels();
bool PlayerPanelOpen(PanelKind kind);
// Where the open popover goes; empty: none is open.
ui::Rect PlayerPanelRect();
// The open popover comes back on the same tab, built again (a language switch, App.cpp).
void ReopenPlayerPanels();

// The control bar's right-click menu. On the button `on`: remove it; on the seek bar: the song's
// wave (music); then add a button that is not there, the bar's style, Customize player.
std::vector<ui::MenuItem> ControlBarItems(ControlId on = ControlId::Count, bool seekBar = false);
// A menu row for a Toggle setting (its Settings label, ticked when on; a click flips it), and one
// with a submenu of a Pick setting's choices as radio items (the current one on the right).
ui::MenuItem SettingToggleItem(const char* key);
ui::MenuItem SettingChoiceItem(const char* key, const char* icon = "");

// Creates the widget for one control item.
std::unique_ptr<ui::Widget> CreateControl(ControlId id);

// Seek bar: track, buffered range, chapter ticks, hover time tooltip, drag to seek.
class SeekBar : public ui::Widget {
public:
    SeekBar();
    ~SeekBar() override;
    bool compact = false;  // thin variant (mini player)
    bool slim = false;     // minimal control bar: a thin track that thickens under the pointer
    bool overVideo = false;  // drawn on the picture (PiP): white, not the theme's tones
    ui::Rect tipOver;        // what the time tip and the preview keep clear of; empty: the track
    void Paint(ui::Painter& p) override;
    bool OnMouseDown(const ui::MouseEvent& e) override;
    bool OnDoubleClick(const ui::MouseEvent& e) override { return OnMouseDown(e); }
    bool OnMouseMove(const ui::MouseEvent& e) override;
    bool OnMouseUp(const ui::MouseEvent& e) override;
    bool OnWheel(const ui::WheelEvent& e) override;
    bool OnKeyDown(const ui::KeyEvent& e) override;
    void OnMouseLeave() override;
    void PaintOver(ui::Painter& p) override;
    void Describe(ui::A11y& a) override;

private:
    double TimeAt(float x) const;
    ui::Rect Track() const;
    bool dragging_ = false;
    bool exact_ = true;
    uint64_t dragSerial_ = 0;
    double dragTime_ = 0, dragFrom_ = 0;
    float hoverX_ = -1;
    ui::AnimFloat sweep_{0, ui::AnimFloat::Impact::Paint};  // the loading line's run along the track
    ui::AnimFloat lineShown_{0, ui::AnimFloat::Impact::Paint};
    std::unique_ptr<audio::TrackWave> wave_;  // the song's loudness for the music bar
    std::wstring wavePath_;
    ui::AnimFloat waveIn_{0, ui::AnimFloat::Impact::Paint};  // bars grow when the song's wave arrives
    ScopedConnection conn_, liveConn_;
};

// The bar itself: left items, seek bar, right items. Settings > Interface > "Control bar style":
// floating (rounded, inset over the video when it overlays), full width, or minimal (play, time,
// slim seek bar; 40 DIP), or a card: a small panel over the picture, as in QuickTime, that can be
// dragged anywhere and pulled wider, on blurred glass (interface.cardShape, .cardSurface).
class ControlBar : public ui::Widget {
public:
    ControlBar();
    ~ControlBar() override;
    void Rebuild();
    void OnLayout() override;
    void Paint(ui::Painter& p) override;
    void PaintOver(ui::Painter& p) override;
    void Describe(ui::A11y& a) override;
    float opacity = 1;      // fades in fullscreen, the whole bar with its controls
    bool floating = false;  // set by the player view: drawn as a rounded panel over the video
    // For a bar `w` DIP wide: under 900 the seek bar takes a full-width row of its own above
    // the buttons (MPC-HC, YouTube), as the row left it ~124 DIP in a 720 DIP window (DESK-3).
    float BarHeight(float w = ui::kInf) const {
        if (card_) return shape_ == Shape::Rows ? 80.0f : shape_ == Shape::Row ? 44.0f : 32.0f;
        return minimal_ ? 40.0f : w < 900 ? 90.0f : 56.0f;
    }
    bool Minimal() const { return minimal_; }
    bool Classic() const { return classic_; }

    // --- the card ---
    bool Card() const { return card_; }
    bool overPicture = false;  // set by the player view: mpv's picture is under it, not our own painting
    // Where it stands in `area`, which it can be dragged about in.
    ui::Rect CardRect(const ui::Rect& area);
    // The strip it wants at the bottom of the music view: 0 when it stands higher up.
    float CardStrip();
    // The glass the window puts under it over the picture; false: none now.
    bool CardGlass(gfx::Glass::Look* look, float* radius) const;
    void GlassFailed();    // Windows can't: a solid card from now on
    void ReadSurface();    // also when Windows' transparency effects or contrast theme change
    const card::Place& CardPlace() const { return place_; }
    void MoveCard(const card::Place& p);  // glides there
    void OnMouseLeave() override;
    bool OnMouseDown(const ui::MouseEvent& e) override;
    bool OnMouseMove(const ui::MouseEvent& e) override;
    bool OnMouseUp(const ui::MouseEvent& e) override;
    bool OnDoubleClick(const ui::MouseEvent& e) override;

private:
    enum class Shape : uint8_t { Rows, Row, Line };
    enum class Surface : uint8_t { Glass, Clear, Solid };
    enum class Side : uint8_t { Left, Middle, Right };
    struct CardItem {
        ui::Widget* w;
        ControlId id;  // Count: the fullscreen button
        Side side;
    };
    void ReadStyle();
    ui::Widget* AddItem(ControlId cid);
    void BuildRows();
    void LayoutRows();
    float CardWidth() const;
    float MinCardWidth() const { return shape_ == Shape::Rows ? 340.0f : shape_ == Shape::Row ? 420.0f : 220.0f; }
    float CardRadius() const { return shape_ == Shape::Rows ? 18.0f : BarHeight() / 2; }
    int EdgeAt(float x) const;  // -1 / 1: the side a drag from here pulls, 0: it moves the card
    void PaintCard(ui::Painter& p);
    void SavePlace() const;
    SeekBar* AddSeekBar();
    ScopedConnection layoutConn_, langConn_;
    Config::Token configToken_ = 0;
    bool minimal_ = false, classic_ = false;

    bool card_ = false;
    Shape shape_ = Shape::Rows;
    Surface surface_ = Surface::Glass;
    float density_ = 0.6f;  // how much of the tint there is over the picture
    bool glassOk_ = true;
    std::vector<CardItem> items_;  // two rows: the buttons above the timeline
    card::Place place_, away_;     // away_: where it was before a double click put it back
    ui::Rect area_, backFrom_;
    ui::AnimFloat back_{1};        // 0..1 on the way from backFrom_ to its place
    float strip_ = 0;
    struct {
        bool down = false, moved = false;
        int edge = 0;
        float x = 0, y = 0;
        ui::Rect from;
        card::Place was;
    } drag_;
};

}  // namespace app
