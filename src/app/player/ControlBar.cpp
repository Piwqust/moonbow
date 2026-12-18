#include "app/player/ControlBar.h"
#include "audio/TrackWave.h"
#include "app/player/Colorist.h"
#include "app/player/LiveState.h"
#include "app/player/NowPlaying.h"
#include "app/player/PanelKit.h"
#include "app/player/PanelTabs.h"
#include "app/player/SeekPreview.h"

#include "Util.h"
#include "app/Actions.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "core/SettingsSchema.h"
#include "gfx/Text.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

namespace app {

using namespace ui;

namespace {

constexpr float kBarH = 56;

// At the end of a file mpv's last time-pos is a frame short of the duration ("0:07 / 0:08"):
// the time and the seek bar show the end itself.
double ShownPosition(const PlayerState& s) {
    if (s.seekTarget >= 0) return s.seekTarget;
    return s.eof && s.duration > 0 ? s.duration : s.position;
}

const std::vector<ControlInfo> kControls = {
    {ControlId::Previous, "prev", L"Previous", "previous", true},
    {ControlId::PlayPause, "play", L"Play/Pause", "play", false},
    {ControlId::Next, "next", L"Next", "next", true},
    {ControlId::Time, "time", L"Current Time", "recent", true},
    {ControlId::Duration, "duration", L"Duration", "recent", true},
    {ControlId::Volume, "volume", L"Volume", "volume_value-high", true},
    {ControlId::Audio, "audio", L"Audio Tracks", "audio-tracks", true},
    {ControlId::Subtitles, "subtitles", L"Subtitles", "subtitles", true},
    {ControlId::Settings, "settings", L"Playback Settings", "playback-settings", true},
    {ControlId::Playlist, "playlist", L"Queue", "list", true},
    {ControlId::Spacer, "spacer", L"Spacer", "", true},
    {ControlId::Divider, "divider", L"Divider", "divider", true},
    {ControlId::Speed, "speed", L"Playback Speed", "speed", true},
    {ControlId::Forward10, "fwd10", L"Forward 10s", "forward-10-sec", true},
    {ControlId::Backward10, "back10", L"Backward 10s", "backward-10-sec", true},
    {ControlId::Forward15, "fwd15", L"Forward 15s", "forward-15-sec", true},
    {ControlId::Backward15, "back15", L"Backward 15s", "backward-15-sec", true},
    {ControlId::Stop, "stop", L"Stop", "stop", true},
    {ControlId::Repeat, "repeat", L"Repeat", "repeat_right", true},
    {ControlId::Shuffle, "shuffle", L"Shuffle", "shuffle_right", true},
    {ControlId::Record, "record", L"Record", "record", true},
    {ControlId::Snapshot, "snapshot", L"Snapshot", "snapshot", true},
    {ControlId::PictureInPicture, "pip", L"Picture in Picture", "pip", true},
    {ControlId::Hdr, "hdr", L"HDR", "hdr", true},
    {ControlId::Zoom, "zoom", L"Zoom", "zoom", true},
    {ControlId::RightSidebar, "sidebar", L"Right Sidebar", "sidebar_right", true},
    {ControlId::Quit, "quit", L"Quit Moonbow", "quit", true},
    {ControlId::Preferences, "prefs", L"Moonbow Settings", "settings", true},
    {ControlId::GoHome, "home", L"Go Home", "home", true},
    {ControlId::Thumbnail, "thumbnail", L"Thumbnail", "tv", true},
    {ControlId::FileName, "filename", L"File Name", "file", true},
    {ControlId::ArtistName, "artist", L"Artist Name", "artist", true},
    {ControlId::FolderName, "folder", L"Folder Name", "folder", true},
    {ControlId::PlaylistName, "playlistname", L"Playlist Name", "lists", true},
    {ControlId::Properties, "properties", L"Properties", "info", true},
    {ControlId::Replay, "replay", L"Replay", "replay", true},
    {ControlId::Chapters, "chapters", L"Chapters", "chapters", true},
    {ControlId::Favorite, "favorite", L"Favorite", "favorite", true},
    {ControlId::Bookmark, "bookmark", L"Bookmark", "bookmark", true},
    {ControlId::Bookmarks, "bookmarks", L"Bookmarks", "bookmarks", true},
    {ControlId::Playlists, "playlists", L"Playlists", "playlist", true},
    {ControlId::Video, "video", L"Video settings", "video", true},
};

ControlLayout g_layout = ControlLayout::Default();

Signal<>& LayoutSignal() {
    static Signal<> s;
    return s;
}

// Whether `w` and everything around it is shown.
bool Shown(const Widget* w) {
    for (; w; w = w->Parent())
        if (!w->visible) return false;
    return true;
}

// Whether a player change `m` that `mask` covers repaints `w`. Time alone moves only what is shown:
// the hidden bar's clock (and the hidden library's mini player) repainted the whole interface over
// clean fullscreen video several times a second.
bool Repaints(const Widget* w, unsigned m, unsigned mask) {
    return (m & mask & ~static_cast<unsigned>(kChangeTime)) != 0 || ((m & mask) != 0 && Shown(w));
}

// Re-renders when the player state changes in a way `mask` covers.
class PlayerBound {
protected:
    void Bind(Widget* self, unsigned mask) {
        conn_ = Connect(TheApp().playerChanged, [self, mask](unsigned m) {
            if (Repaints(self, m, mask)) self->Invalidate();
        });
    }
    ScopedConnection conn_;
};

const PlayerState& PS() {
    return TheApp().player().State();
}

// `from` stepped toward `to` until it stands 3:1 from `other` (WCAG 1.4.11): the least change
// that keeps two parts of a control apart with every accent; `to` when even that falls short.
Color Apart(Color from, Color to, Color other) {
    auto rgba = [](Color c) { return skin::Rgba{c.r, c.g, c.b, c.a}; };
    for (float k = 0; k < 1; k += 0.05f)
        if (const Color c = Color::Mix(from, to, k); skin::Contrast(rgba(c), rgba(other)) >= 3.0) return c;
    return to;
}

// A level drawn over its empty track (the volume wedge, the music bar's waveform): the track
// faint, the level 3:1 against it in both themes.
struct LevelTones {
    Color empty, level;
};
LevelTones LevelColors() {
    const Color level = Apart(P().accentMid, P().accent, P().lineStrong);
    return {Apart(P().lineStrong, P().bgBase, level), level};
}

// Icon button that runs an action and names its key in the tooltip.
class ActionButton : public IconButton {
public:
    ActionButton(const char* icon, const wchar_t* tip, Action a) : IconButton(icon), tip_(tip), action_(a) {
        onClick = [a] { Run(a); };
        tooltip = WithKey(Tr(tip_), action_);
    }
    void Paint(Painter& p) override {
        tooltip = WithKey(Tr(tip_), action_);
        IconButton::Paint(p);
    }

private:
    const wchar_t* tip_;
    Action action_;
};

// --- items ----------------------------------------------------------------------------------

class PlayButton : public Widget, PlayerBound {
public:
    PlayButton() {
        interactive = true;
        focusable = true;
        width = Length::Px(54);
        height = Length::Px(28);
        onClick = [] { Run(Action::PlayPause); };
        Bind(this, kChangeState | kChangeFile);
    }
    void Paint(Painter& p) override {
        // An opening file already has its button: it doesn't light up when the file loads.
        const bool loaded = PS().fileLoaded || TheApp().OpeningSince() >= 0;
        Color bg = loaded ? P().accent : P().bgCard;
        if (loaded && IsPressed()) bg = Color::Mix(bg, P().bgBase, 0.22f);
        else if (loaded && IsHot()) bg = Color::Mix(bg, P().bgBase, 0.1f);
        p.Fill(rect, bg, 4);
        PaintFocusRing(p, rect, 4);
        const bool playing = loaded && !PS().paused;
        p.Icon(playing ? "pause" : "play", rect.Center(22, 22), loaded ? P().onAccent : P().textTertiary);
        tooltip = WithKey(playing ? Tr(L"Pause") : Tr(L"Play"), Action::PlayPause);
    }
};

class TimeLabel : public Widget, PlayerBound {
public:
    explicit TimeLabel(bool duration) : duration_(duration) {
        Bind(this, kChangeTime | kChangeFile | kChangeVideoSize);
        tcSub_ = TheApp().config().Subscribe("colorist.", [this](const std::string& key) {
            if (key == "colorist.enabled" || key == "colorist.timecode") {
                InvalidateLayout();
                Invalidate();
            }
        });
        if (duration_) {
            interactive = true;
            focusable = true;  // Enter or Space switches it, as a click does
            tooltip = Tr(L"Show remaining time");
            remaining_ = TheApp().UiValue("player.remainingTime") == "1";
            onClick = [this] {
                remaining_ = !remaining_;
                TheApp().SetUiValue("player.remainingTime", remaining_ ? "1" : "0");
                Invalidate();
            };
        }
    }
    ~TimeLabel() override {
        if (tcSub_) TheApp().config().Unsubscribe(tcSub_);
    }

    Size MeasureContent(float, float) override {
        const bool tc = Colorist::Get().Enabled() && TheApp().config().GetBool("colorist.timecode");
        return {gfx::Text::Get().Measure(tc ? L"-00:00:00:00" : L"-00:00:00", TextStyle::Mono).width + 8, 24};
    }
    void Paint(Painter& p) override {
        const PlayerState& s = PS();
        const bool timecode = Colorist::Get().Enabled() && TheApp().config().GetBool("colorist.timecode") && s.hasVideo;
        std::wstring text = timecode ? L"--:--:--:--" : L"--:--:--";
        if (!s.fileLoaded && TheApp().OpeningSince() >= 0) text = duration_ ? L"" : (timecode ? L"00:00:00:00" : L"0:00");  // calm while it opens
        if (s.fileLoaded) {
            const double pos = ShownPosition(s);
            const bool hours = s.duration >= 3600 || pos >= 3600;
            if (!duration_)
                text = timecode ? FormatTimecode(pos, s.videoFps) : FormatTime(pos, hours);
            else if (s.duration > 0) {
                if (timecode) {
                    text = remaining_ ? L"-" + FormatTimecode(std::max(0.0, s.duration - pos), s.videoFps)
                                      : FormatTimecode(s.duration, s.videoFps);
                } else {
                    // Rounded up: "-10:00" at the start of a 10:00 file, "-0:00" only at the end.
                    text = remaining_ ? L"-" + FormatTime(std::ceil(std::max(0.0, s.duration - pos) - 1e-3), hours)
                                      : FormatTime(s.duration, hours);
                }
            }
        }
        p.Text(text, rect, TextStyle::Mono, IsHot() ? P().textPrimary : P().textSecondary, HAlign::Center);
        PaintFocusRing(p, rect, 4);
    }

private:
    bool duration_;
    bool remaining_ = false;
    Config::Token tcSub_ = 0;
};

// The volume as a vertical slider above the speaker, for a bar that has no room for the wedge
// (the minimal bar, windows under 900 DIP): the level shows and can be set, not only stepped by
// the wheel (VLC, PotPlayer, IINA). Opened by hovering or clicking the speaker; it closes when
// the pointer has left both, on Esc or on a click elsewhere.
class VolumePopup : public Widget, PlayerBound {
public:
    explicit VolumePopup(Rect anchor) : anchor_(anchor) {
        interactive = true;
        width = Length::Px(kW);
        height = Length::Px(kH);
        Bind(this, kChangeVolume);
    }
    ~VolumePopup() override {
        if (Host* h = GetHost(); h && timer_) h->CancelTimer(timer_);
    }
    static constexpr float kW = 44, kH = 176;
    void Paint(Painter& p) override {
        const PlayerState& s = PS();
        p.Shadow(rect, kRadiusPopup, 12, 4, 0.35f);
        p.Fill(rect, P().bgMenu, kRadiusPopup);
        p.Stroke(rect, P().line, kRadiusPopup);
        p.Text(std::to_wstring(static_cast<int>(std::lround(s.volume))) + L"%", {rect.x, rect.y + 6, rect.w, 22},
               TextStyle::Small, P().textPrimary, HAlign::Center);
        const Rect t = Track();
        const LevelTones c = LevelColors();
        p.Fill(t, c.empty, 2);
        const float k = static_cast<float>(std::clamp(s.volume / 100.0, 0.0, 1.0));
        if (k > 0) p.Fill({t.x, t.Bottom() - t.h * k, t.w, t.h * k}, s.mute ? P().textDisabled : c.level, 2);
        p.FillCircle({t.Cx(), t.Bottom() - t.h * k}, dragging_ || hotTrack_ ? 7.0f : 6.0f, P().accent);
        const Rect m = MuteRect();
        if (hotMute_) p.Fill(m, P().hover, 4);
        p.Icon(VolumeIcon(s.volume, s.mute), m.Center(22, 22), hotMute_ ? P().textPrimary : P().textSecondary);
    }
    bool OnMouseMove(const MouseEvent& e) override {
        const bool m = MuteRect().Contains(e.x, e.y), t = !m && e.y < MuteRect().y;
        if (m != hotMute_ || t != hotTrack_) {
            hotMute_ = m;
            hotTrack_ = t;
            Invalidate();
        }
        if (dragging_) SetFromY(e.y);
        return true;
    }
    void OnMouseLeave() override {
        hotMute_ = hotTrack_ = false;
        Invalidate();
        CloseWhenLeft();
    }
    bool OnMouseDown(const MouseEvent& e) override {
        if (MuteRect().Contains(e.x, e.y)) {
            Run(Action::Mute);
            return true;
        }
        dragging_ = true;
        SetFromY(e.y);
        return true;
    }
    bool OnMouseUp(const MouseEvent&) override {
        dragging_ = false;
        Invalidate();
        return true;
    }
    bool OnWheel(const WheelEvent& e) override {
        WheelVolume(e.delta, false);
        return true;
    }
    // After the pointer left the speaker or the popup: closes unless it is back on one of them.
    void CloseWhenLeft() {
        Host* h = GetHost();
        if (!h || timer_) return;
        timer_ = h->StartTimer(350, [this, h] {
            timer_ = 0;
            const Point m = h->MousePos();
            if (dragging_ || (h->MouseInside() && (rect.Contains(m.x, m.y) || anchor_.Inset(-4).Contains(m.x, m.y))))
                return;
            h->ClosePopup(this);
        });
    }

private:
    Rect Track() const { return {rect.Cx() - 2, rect.y + 36, 4, rect.h - 36 - 50}; }
    Rect MuteRect() const { return {rect.Cx() - 16, rect.Bottom() - 40, 32, 32}; }
    void SetFromY(float y) {
        const Rect t = Track();
        const double v = std::clamp((t.Bottom() - y) / std::max(1.0f, t.h), 0.0f, 1.0f) * 100.0;
        if (PS().mute) TheApp().player().SetMute(false);
        TheApp().player().SetVolume(std::round(v));
        Invalidate();
    }
    Rect anchor_;
    bool hotMute_ = false, hotTrack_ = false, dragging_ = false;
    UINT_PTR timer_ = 0;
};

// Speaker button + wedge slider, as in the design.
class VolumeControl : public Widget, PlayerBound {
public:
    VolumeControl() {
        interactive = true;
        focusable = true;
        width = Length::Px(126);
        height = Length::Px(32);
        Bind(this, kChangeVolume);
    }
    ~VolumeControl() override {
        if (Host* h = GetHost()) {
            if (hoverTimer_) h->CancelTimer(hoverTimer_);
            if (popup_ && h->IsPopupOpen(popup_)) h->ClosePopup(popup_);
        }
    }
    Rect Wedge() const { return collapsed_ ? Rect{} : Rect{rect.x + 36, rect.Cy() - 9, 86, 18}; }
    // Narrow windows keep only the speaker (wheel still changes the volume), so the
    // seek bar keeps its room.
    void SetCollapsed(bool c) {
        if (c == collapsed_) return;
        collapsed_ = c;
        width = Length::Px(c ? 32.0f : 126.0f);
        // Collapsed, the speaker opens the slider popup (it shows the level); right click mutes.
        tooltip.clear();
    }
    void Paint(Painter& p) override {
        const PlayerState& s = PS();
        const Rect speaker{rect.x, rect.y, 32, rect.h};
        if (hotSpeaker_) p.Fill(speaker, P().hover, 4);
        const char* icon = VolumeIcon(s.volume, s.mute);
        p.Icon(icon, speaker.Center(24, 24), hotSpeaker_ ? P().textPrimary : P().textSecondary);
        if (collapsed_) return;

        const Rect w = Wedge();
        // Geometries are in window DIPs (the DPI is the target's transform): rebuilt only when
        // the bar moves or the level changes, not on every frame the bar repaints.
        const float t = static_cast<float>(std::clamp(s.volume / 100.0, 0.0, 1.0));
        if (!SameRect(w, wedgeRect_)) {
            wedgeRect_ = w;
            track_ = MakeWedge(w, 1.0f);
            level_.Reset();
        }
        if (!level_ || t != levelT_) {
            levelT_ = t;
            level_ = t > 0 ? MakeWedge(w, t) : nullptr;
        }
        // The empty part is faint and the level stands 3:1 from it, so 0 % reads empty and 60 %
        // reads 60 %; muted, the level is grey like the crossed speaker (VIS-2).
        const LevelTones c = LevelColors();
        if (track_) p.FillGeometry(track_.Get(), c.empty);
        if (level_) p.FillGeometry(level_.Get(), s.mute ? P().textDisabled : c.level);
        PaintFocusRing(p, w, 2);
    }
    // The level while the pointer is on the wedge: the seek tip's bubble (26 DIP, shadow) at the
    // seek tip's height, so the two read as one kind of thing.
    void PaintOver(Painter& p) override {
        if (collapsed_ || !(hotWedge_ || dragging_)) return;
        const Rect w = Wedge();
        const std::wstring label = std::to_wstring(static_cast<int>(std::lround(PS().volume))) + L"%";
        const float tw = gfx::Text::Get().Measure(label, TextStyle::Small).width + 20;
        const float barTop = Parent() ? Parent()->rect.y : rect.Cy() - 28;  // above the bar, also with two rows
        const Rect tip{std::round(w.Cx() - tw / 2), barTop - 19, tw, 26};
        p.Shadow(tip, 4, 8, 3, 0.3f);
        p.Fill(tip, P().bgMenu, 4);
        p.Text(label, tip, TextStyle::Small, P().textPrimary, HAlign::Center);
    }
    bool OnMouseMove(const MouseEvent& e) override {
        const bool sp = e.x < rect.x + 34, wd = Wedge().Inset(-4).Contains(e.x, e.y);
        if (sp != hotSpeaker_ || wd != hotWedge_) {
            hotSpeaker_ = sp;
            hotWedge_ = wd;
            Invalidate();
        }
        // Collapsed: resting on the speaker for a moment opens the slider.
        if (collapsed_ && hoverArmed_ && !PopupOpen() && !hoverTimer_)
            if (Host* h = GetHost())
                hoverTimer_ = h->StartTimer(300, [this] {
                    hoverTimer_ = 0;
                    if (IsHot()) OpenPopup();
                });
        if (dragging_) SetFromX(e.x);
        return true;
    }
    void OnMouseLeave() override {
        hotSpeaker_ = hotWedge_ = false;
        Invalidate();
        if (Host* h = GetHost(); h && hoverTimer_) {
            h->CancelTimer(hoverTimer_);
            hoverTimer_ = 0;
        }
        hoverArmed_ = true;
        if (PopupOpen()) popup_->CloseWhenLeft();
    }
    bool OnMouseDown(const MouseEvent& e) override {
        if (e.button == MouseButton::Right) {  // not onContextMenu: the Menu key must not mute
            Run(Action::Mute);
            return true;
        }
        if (collapsed_) {
            // A click while it is open closes it (the click outside the popup does that).
            if (!PopupOpen()) OpenPopup();
            return true;
        }
        if (e.x < rect.x + 34) {
            Run(Action::Mute);
            return true;
        }
        dragging_ = true;
        SetFromX(e.x);
        return true;
    }
    bool OnMouseUp(const MouseEvent&) override {
        dragging_ = false;
        Invalidate();
        return true;
    }
    bool OnWheel(const WheelEvent& e) override {
        // The same rule as the wheel over the video; the toast only when the slider is hidden.
        WheelVolume(e.delta, collapsed_);
        Invalidate();
        return true;
    }
    void Describe(A11y& a) override {
        a.role = Role::Slider;
        a.name = Tr(L"Volume");
        a.max = 100;
        a.now = PS().volume;
        a.value = std::to_wstring(std::lround(a.now)) + L"%";
        a.step = 5;
        a.setRange = [this](double v) {
            if (PS().mute) TheApp().player().SetMute(false);
            TheApp().player().SetVolume(std::round(v));
            Invalidate();
        };
    }
    bool OnKeyDown(const KeyEvent& e) override {
        if (e.key == VK_LEFT || e.key == VK_DOWN) Run(Action::VolumeDown);
        else if (e.key == VK_RIGHT || e.key == VK_UP) Run(Action::VolumeUp);
        // Collapsed, the level shows only in the slider: Enter or Space opens it from the keyboard
        // (the arrows keep stepping the volume, and the popup shows the new level).
        else if (collapsed_ && ShowFocusRing() && (e.key == VK_RETURN || e.key == VK_SPACE)) {
            if (PopupOpen()) GetHost()->ClosePopup(popup_);
            else OpenPopup();
        } else return false;
        return true;
    }
    // The popup is placed once, above the speaker. When the bar moves (fullscreen, a resize, another
    // bar style) or the wedge comes back, it closes instead of floating away from its speaker.
    void OnLayout() override {
        Widget::OnLayout();
        if (PopupOpen() && (!collapsed_ || !SameRect(rect, popupFor_))) GetHost()->ClosePopup(popup_);
    }

private:
    bool PopupOpen() const { return popup_ && GetHost() && GetHost()->IsPopupOpen(popup_); }
    void OpenPopup() {
        Host* h = GetHost();
        if (!h || PopupOpen()) return;
        const Rect speaker{rect.x, rect.y, 32, rect.h};
        PopupOptions o;
        // Above the bar, like the popovers, centered on the speaker.
        const float barTop = Parent() ? Parent()->rect.y : rect.y;
        o.anchor = {speaker.Cx() - VolumePopup::kW / 2, barTop, VolumePopup::kW, 0};
        o.place = Place::Above;
        o.offset = 8;
        o.focusContent = false;  // the arrow keys keep changing the volume through the player
        popup_ = static_cast<VolumePopup*>(h->ShowPopup(std::make_unique<VolumePopup>(speaker), o));
        popupFor_ = rect;
        hoverArmed_ = false;  // closed while the pointer stays here (a click): no reopening by itself
    }
    bool collapsed_ = false;
    bool hoverArmed_ = true;
    VolumePopup* popup_ = nullptr;
    UINT_PTR hoverTimer_ = 0;
    void SetFromX(float x) {
        const Rect w = Wedge();
        if (w.w <= 0) return;
        const double v = std::clamp((x - w.x) / w.w, 0.0f, 1.0f) * 100.0;
        if (PS().mute) TheApp().player().SetMute(false);
        TheApp().player().SetVolume(std::round(v));
        Invalidate();
    }
    static bool SameRect(const Rect& a, const Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
    // The wedge filled up to t (0..1): its top edge rises from 28 % of the height to the full one.
    static gfx::ComPtr<ID2D1PathGeometry> MakeWedge(const Rect& w, float t) {
        gfx::ComPtr<ID2D1PathGeometry> g;
        gfx::ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(gfx::Gpu::Get().D2DFactory()->CreatePathGeometry(&g)) || FAILED(g->Open(&sink))) return nullptr;
        const float x2 = w.x + w.w * t;
        const float h2 = w.h * (0.28f + 0.72f * t);
        sink->BeginFigure({w.x, w.Bottom()}, D2D1_FIGURE_BEGIN_FILLED);
        const D2D1_POINT_2F pts[] = {{x2, w.Bottom()}, {x2, w.Bottom() - h2}, {w.x, w.Bottom() - w.h * 0.28f}};
        sink->AddLines(pts, 3);
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sink->Close())) return nullptr;
        return g;
    }
    bool hotSpeaker_ = false, hotWedge_ = false, dragging_ = false;
    gfx::ComPtr<ID2D1PathGeometry> track_, level_;
    Rect wedgeRect_{}, popupFor_{};
    float levelT_ = -1;
};

// Icon button whose active state follows the player (repeat, shuffle, record...).
class StateButton : public IconButton, PlayerBound {
public:
    StateButton(const char* icon, const wchar_t* tip, std::function<void()> click, std::function<bool()> active,
                std::function<const char*()> iconFn = nullptr)
        : IconButton(icon, Tr(tip)), active_(std::move(active)), iconFn_(std::move(iconFn)) {
        onClick = std::move(click);
        Bind(this, kChangeState | kChangeFile | kChangeTracks);
        queueConn_ = Connect(TheApp().queue().changed, [this] { Invalidate(); });
    }
    void Paint(Painter& p) override {
        if (active_) active = active_();
        if (iconFn_) icon = iconFn_();
        IconButton::Paint(p);
    }
    // HDR only shows a state; its click opens the panel.
    bool toggles = true;
    void Describe(A11y& a) override {
        if (active_ && toggles) a.toggle = active_() ? 1 : 0;
    }

private:
    std::function<bool()> active_;
    std::function<const char*()> iconFn_;
    ScopedConnection queueConn_;
};

// Dimmed while Next has nothing to play (no next item, no next episode found).
class NextButton : public ActionButton, PlayerBound {
public:
    NextButton() : ActionButton("next", L"Next", Action::Next) {
        // kChangeTime: the folder search for the next episode ends a moment after the file loads.
        Bind(this, kChangeState | kChangeFile | kChangeTime);
        queueConn_ = Connect(TheApp().queue().changed, [this] { Invalidate(); });
    }
    void Paint(Painter& p) override {
        enabled = Enabled(Action::Next);
        ActionButton::Paint(p);
    }

private:
    ScopedConnection queueConn_;
};

// `key`: the action whose key the tooltip names (V cycles what the Subtitles button opens).
class PanelButton : public IconButton {
public:
    PanelButton(const char* icon, const wchar_t* tip, PanelKind kind, Action key = Action::None)
        : IconButton(icon, Tr(tip)), kind_(kind), tip_(tip), key_(key) {
        onClick = [this] { TogglePlayerPanel(kind_, rect); };
    }
    void Paint(Painter& p) override {
        active = PlayerPanelOpen(kind_);
        if (key_ != Action::None) tooltip = WithKey(Tr(tip_), key_);
        IconButton::Paint(p);
    }
    void Describe(A11y& a) override { a.toggle = PlayerPanelOpen(kind_) ? 1 : 0; }

private:
    PanelKind kind_;
    const wchar_t* tip_;
    Action key_;
};

// The video panel's button: only while the file has a picture (songs have nothing to adjust).
class VideoButton : public PanelButton {
public:
    VideoButton() : PanelButton("video", L"Video settings", PanelKind::Video) {
        Follow();
        conn_ = Connect(TheApp().playerChanged, [this](unsigned m) {
            if (m & (kChangeFile | kChangeTracks)) Follow();
        });
    }

private:
    void Follow() {
        const PlayerState& s = PS();
        const bool show = !s.fileLoaded || s.hasVideo;
        if (visible == show) return;
        visible = show;
        if (Parent()) Parent()->InvalidateLayout();
    }
    ScopedConnection conn_;
};

// The subtitles button: hidden for a song without subtitle tracks (its lyrics have their own button).
class SubtitlesButton : public PanelButton {
public:
    SubtitlesButton() : PanelButton("subtitles", L"Subtitles", PanelKind::Subtitles, Action::CycleSubtitles) {
        Follow();
        conn_ = Connect(TheApp().playerChanged, [this](unsigned m) {
            if (m & (kChangeFile | kChangeTracks)) Follow();
        });
    }

private:
    void Follow() {
        const PlayerState& s = PS();
        bool show = !s.fileLoaded || s.hasVideo;
        for (const Track& t : s.tracks) show = show || t.type == L"sub";
        if (visible == show) return;
        visible = show;
        if (Parent()) Parent()->InvalidateLayout();
    }
    ScopedConnection conn_;
};

// Last on the right of every bar style, where YouTube, VLC and MPC-HC have it.
class FullscreenButton : public IconButton {
public:
    FullscreenButton() : IconButton("fullscreen") { onClick = [] { Run(Action::Fullscreen); }; }
    void Paint(Painter& p) override {
        const MainWindow* w = TheApp().main();
        const bool full = w && w->IsFullscreen();
        icon = full ? "fullscreen_active" : "fullscreen";
        tooltip = full ? WithKey(Tr(L"Exit fullscreen"), Action::ExitFullscreen) : WithKey(Tr(L"Fullscreen"), Action::Fullscreen);
        IconButton::Paint(p);
    }
};

// The speed popover button; the wheel steps the speed and a right click goes back to 1×.
// Away from 1× it shows the speed ("1,5×") instead of the icon, so it is never a surprise.
class SpeedButton : public PanelButton, PlayerBound {
public:
    SpeedButton() : PanelButton("speed", L"Playback speed", PanelKind::Speed) {
        Bind(this, kChangeState);
    }
    bool OnMouseDown(const MouseEvent& e) override {
        if (e.button != MouseButton::Right) return false;
        Run(Action::SpeedReset);  // not onContextMenu: the Menu key must not reset the speed
        return true;
    }
    bool OnWheel(const WheelEvent& e) override {
        if (!PS().fileLoaded || e.delta == 0) return false;
        Run(e.delta > 0 ? Action::SpeedUp : Action::SpeedDown);
        return true;
    }
    void Paint(Painter& p) override {
        wchar_t buf[96];
        swprintf_s(buf, L"%s %g× · %s", Tr(L"Speed"), PS().speed, Tr(L"scroll to change, right-click for 1×"));
        tooltip = buf;
        const double speed = PS().speed;
        if (!PS().fileLoaded || std::abs(speed - 1.0) < 1e-3) {
            icon = "speed";
            PanelButton::Paint(p);
            return;
        }
        icon.clear();
        PanelButton::Paint(p);  // hover, press and focus states without the icon
        swprintf_s(buf, L"%g×", std::round(speed * 100) / 100);
        const std::wstring text = panel::LocalDecimal(buf);
        const bool on = PlayerPanelOpen(PanelKind::Speed);
        p.Text(text, rect, text.size() > 4 ? TextStyle::Small : TextStyle::SmallMedium,
               on ? P().accent : IsHot() ? P().textPrimary : ToneColor(tone), HAlign::Center, VAlign::Center);
    }
};

class InfoLabel : public Widget, PlayerBound {
public:
    explicit InfoLabel(ControlId id) : id_(id) {
        Bind(this, kChangeFile | kChangeMeta);
        maxW = 240;
    }
    std::wstring Text() const {
        const QueueItem* item = TheApp().queue().CurrentItem();
        switch (id_) {
            case ControlId::FileName: return item ? FileNameOf(item->path) : L"";
            case ControlId::ArtistName: return CurrentTags().artist;
            case ControlId::FolderName: {
                if (!item) return L"";
                const size_t slash = item->path.find_last_of(L"\\/");
                return slash == std::wstring::npos ? L"" : FileNameOf(item->path.substr(0, slash));
            }
            case ControlId::PlaylistName: return TheApp().queue().Name();
            default: return L"";
        }
    }
    Size MeasureContent(float availW, float) override {
        return {std::min(availW, gfx::Text::Get().Measure(Text(), TextStyle::Body).width + 8), 24};
    }
    void Paint(Painter& p) override { p.Text(Text(), rect, TextStyle::Body, P().textSecondary, HAlign::Center); }

private:
    ControlId id_;
};

}  // namespace

// --- registry -----------------------------------------------------------------------

const std::vector<ControlInfo>& AllControls() {
    return kControls;
}

bool ControlAvailable(ControlId id) {
    switch (id) {
        case ControlId::GoHome:
        case ControlId::RightSidebar: return HasLibrary();
        case ControlId::Favorite:
        case ControlId::Playlists: return Has(parts::Playlists);
        default: return true;
    }
}

const ControlInfo& ControlInfoFor(ControlId id) {
    return kControls[static_cast<size_t>(id)];
}

ControlLayout ControlLayout::Default() {
    ControlLayout l;
    l.left = {ControlId::Previous, ControlId::PlayPause, ControlId::Next, ControlId::Time};
    l.right = {ControlId::Duration, ControlId::Volume, ControlId::Audio, ControlId::Subtitles, ControlId::Video,
               ControlId::Settings, ControlId::Playlist};
    return l;
}

std::string ControlLayout::Serialize() const {
    std::string out;
    for (size_t i = 0; i < left.size(); ++i) out += (i ? "," : "") + std::string(ControlInfoFor(left[i]).key);
    out += "|";
    for (size_t i = 0; i < right.size(); ++i) out += (i ? "," : "") + std::string(ControlInfoFor(right[i]).key);
    return out;
}

ControlLayout ControlLayout::Parse(const std::string& s) {
    const size_t bar = s.find('|');
    if (bar == std::string::npos) return Default();
    auto parse = [](const std::string& part) {
        std::vector<ControlId> ids;
        std::stringstream ss(part);
        std::string key;
        while (std::getline(ss, key, ','))
            for (const ControlInfo& c : kControls)
                if (key == c.key) ids.push_back(c.id);
        return ids;
    };
    ControlLayout l{parse(s.substr(0, bar)), parse(s.substr(bar + 1))};
    // Play/pause can't be removed.
    bool hasPlay = false;
    for (ControlId id : l.left) hasPlay |= id == ControlId::PlayPause;
    for (ControlId id : l.right) hasPlay |= id == ControlId::PlayPause;
    if (!hasPlay) l.left.insert(l.left.begin(), ControlId::PlayPause);
    return l;
}

const ControlLayout& CurrentControlLayout() {
    return g_layout;
}

void SetControlLayout(const ControlLayout& layout) {
    g_layout = layout;
    LayoutSignal().Emit();
}

Signal<>& ControlLayoutChanged() {
    return LayoutSignal();
}

// --- right-click menu ------------------------------------------------------------------

namespace {

settings::Lang SchemaLangNow() {
    return CurrentLanguage() == Language::Russian ? settings::Lang::Ru : settings::Lang::En;
}

// Where a button goes back in: among the default layout's items in their order, the others (the
// extra buttons) at the start of the right group, next to the seek bar.
void InsertControl(ControlLayout& l, ControlId id) {
    const ControlLayout def = ControlLayout::Default();
    auto put = [id](std::vector<ControlId>& now, const std::vector<ControlId>& order) {
        const auto me = std::find(order.begin(), order.end(), id);
        for (auto it = now.begin(); it != now.end(); ++it) {
            const auto other = std::find(order.begin(), order.end(), *it);
            if (other != order.end() && other > me) {
                now.insert(it, id);
                return;
            }
        }
        now.push_back(id);
    };
    if (std::find(def.left.begin(), def.left.end(), id) != def.left.end()) put(l.left, def.left);
    else if (std::find(def.right.begin(), def.right.end(), id) != def.right.end()) put(l.right, def.right);
    else l.right.insert(l.right.begin(), id);
}

}  // namespace

MenuItem SettingToggleItem(const char* key) {
    const settings::Item* item = settings::FindItem(key);
    MenuItem m;
    m.label = item ? item->Label(SchemaLangNow()) : std::wstring(key, key + strlen(key));
    m.checked = TheApp().config().GetBool(key);
    const std::string k = key;
    m.action = [k] { TheApp().config().SetBool(k, !TheApp().config().GetBool(k)); };
    return m;
}

MenuItem SettingChoiceItem(const char* key, const char* icon) {
    const settings::Item* item = settings::FindItem(key);
    MenuItem m;
    m.icon = icon;
    if (!item) return m;
    const settings::Lang lang = SchemaLangNow();
    m.label = item->Label(lang);
    const std::string cur = TheApp().config().GetString(key);
    for (const settings::Choice& c : item->choices) {
        MenuItem r{c.Label(lang)};
        r.radio = true;
        r.checked = cur == c.value;
        if (r.checked) m.shortcut = c.Label(lang);  // the value on the right, as the panel rows show it
        r.action = [k = std::string(key), v = c.value] { TheApp().config().SetString(k, v); };
        m.submenu.push_back(std::move(r));
    }
    return m;
}

std::vector<MenuItem> ControlBarItems(ControlId on, bool seekBar) {
    std::vector<MenuItem> items;
    const bool minimal = TheApp().config().GetString("interface.barStyle") == "minimal";
    const ControlLayout& now = CurrentControlLayout();
    auto has = [&now](ControlId id) {
        return std::find(now.left.begin(), now.left.end(), id) != now.left.end() ||
               std::find(now.right.begin(), now.right.end(), id) != now.right.end();
    };
    auto set = [](ControlId id, bool shown) {
        ControlLayout l = CurrentControlLayout();
        const auto drop = [id](std::vector<ControlId>& v) { v.erase(std::remove(v.begin(), v.end(), id), v.end()); };
        drop(l.left);
        drop(l.right);
        if (shown) InsertControl(l, id);
        SetControlLayout(l);
    };
    // The part under the pointer first: the seek bar's wave for music, or the button to remove.
    if (seekBar) {
        const PlayerState& s = TheApp().player().State();
        if (s.fileLoaded && !s.hasVideo) items.push_back(SettingToggleItem("interface.musicWave"));
    } else if (on != ControlId::Count && !minimal && ControlInfoFor(on).removable && has(on)) {
        MenuItem remove{Fmt(Tr(L"Remove “{0}” from the bar"), {Tr(ControlInfoFor(on).label)})};
        remove.action = [set, on] {
            const ControlLayout before = CurrentControlLayout();
            set(on, false);
            ShowToast(TheApp().main(), Fmt(Tr(L"Removed from the bar: {0}"), {Tr(ControlInfoFor(on).label)}), "view", 8000,
                      Tr(L"Bring back"), [before] { SetControlLayout(before); });
        };
        items.push_back(std::move(remove));
    }
    if (!minimal) {
        // The buttons people add most that are not on the bar now; the rest in Customize player.
        static const ControlId kOffered[] = {
            ControlId::Previous, ControlId::Next,     ControlId::Stop,      ControlId::Backward10,
            ControlId::Forward10, ControlId::Speed,   ControlId::Repeat,    ControlId::Shuffle,
            ControlId::Time,     ControlId::Duration, ControlId::Volume,    ControlId::Snapshot,
            ControlId::Audio,    ControlId::Subtitles, ControlId::Video,    ControlId::Settings,
            ControlId::Playlist, ControlId::PictureInPicture,
        };
        MenuItem add{Tr(L"Add a button"), L"", "add"};
        for (ControlId id : kOffered) {
            if (has(id)) continue;
            MenuItem m{Tr(ControlInfoFor(id).label), L"", ControlInfoFor(id).icon};
            m.action = [set, id] { set(id, true); };
            add.submenu.push_back(std::move(m));
        }
        if (!add.submenu.empty()) items.push_back(std::move(add));
    }
    if (!items.empty()) items.push_back(MenuItem::Separator());
    items.push_back(SettingChoiceItem("interface.barStyle", "view"));
    if (!minimal && now.Serialize() != ControlLayout::Default().Serialize()) {
        MenuItem reset{Tr(L"Restore default buttons"), L"", "refresh"};
        reset.action = [] { SetControlLayout(ControlLayout::Default()); };
        items.push_back(std::move(reset));
    }
    MenuItem more{Tr(L"Customize player"), L"", "edit"};  // as in the Moonbow menu
    more.action = [] { Run(Action::CustomizePlayer); };
    items.push_back(std::move(more));
    return items;
}

std::unique_ptr<Widget> CreateControl(ControlId id) {
    App& app = TheApp();
    auto button = [](const char* icon, const wchar_t* tip, Action a) { return std::make_unique<ActionButton>(icon, tip, a); };
    auto skip = [](const char* icon, const wchar_t* tip, double seconds) {
        auto b = std::make_unique<IconButton>(icon, Tr(tip));
        b->onClick = [seconds] { SeekBy(seconds); };  // with the position message, like the keys
        return b;
    };
    switch (id) {
        case ControlId::Previous: return button("previous", L"Previous", Action::Previous);
        case ControlId::PlayPause: return std::make_unique<PlayButton>();
        case ControlId::Next: return std::make_unique<NextButton>();
        case ControlId::Time: return std::make_unique<TimeLabel>(false);
        case ControlId::Duration: return std::make_unique<TimeLabel>(true);
        case ControlId::Volume: return std::make_unique<VolumeControl>();
        case ControlId::Audio:
            return std::make_unique<PanelButton>("audio-tracks", L"Audio tracks", PanelKind::Tracks, Action::CycleAudio);
        case ControlId::Subtitles: return std::make_unique<SubtitlesButton>();
        case ControlId::Settings:
            return std::make_unique<PanelButton>("playback-settings", L"Playback settings", PanelKind::Settings);
        case ControlId::Playlist:
            return std::make_unique<PanelButton>("list", L"Queue", PanelKind::Queue, Action::TogglePlaylist);
        case ControlId::Video: return std::make_unique<VideoButton>();
        case ControlId::Spacer: {
            auto w = std::make_unique<Widget>();
            w->width = Length::Px(24);
            return w;
        }
        case ControlId::Divider: {
            auto d = std::make_unique<Divider>(true);
            d->height = Length::Px(20);
            d->pad = {6, 0, 6, 0};
            return d;
        }
        case ControlId::Speed: return std::make_unique<SpeedButton>();
        // The icons say the step: not the configurable arrow-key skip.
        case ControlId::Forward10: return skip("forward-10-sec", L"Forward 10s", 10);
        case ControlId::Backward10: return skip("backward-10-sec", L"Backward 10s", -10);
        case ControlId::Forward15: return skip("forward-15-sec", L"Forward 15s", 15);
        case ControlId::Backward15: return skip("backward-15-sec", L"Backward 15s", -15);
        case ControlId::Stop: return button("stop", L"Stop", Action::Stop);
        case ControlId::Repeat: return panel::MakeRepeatButton();  // the queue's: it shows One apart from All
        case ControlId::Shuffle:
            return std::make_unique<StateButton>(
                "shuffle_right", L"Shuffle", [] { Run(Action::ToggleShuffle); }, [&app] { return app.queue().Shuffle(); });
        case ControlId::Record: return button("record", L"Record", Action::Record);
        case ControlId::Snapshot: return button("snapshot", L"Snapshot", Action::Snapshot);
        case ControlId::PictureInPicture: return button("pip", L"Picture in Picture", Action::PictureInPicture);
        case ControlId::Hdr: {
            auto b = std::make_unique<StateButton>(
                "hdr", L"HDR", [] { TogglePlayerPanel(PanelKind::Video, {}); }, [] { return PS().hdr; });
            b->toggles = false;
            return b;
        }
        case ControlId::Zoom: return button("zoom", L"Zoom", Action::ZoomIn);
        case ControlId::RightSidebar: return button("sidebar_right", L"Sidebar", Action::ToggleSidebar);
        case ControlId::Quit: return button("quit", L"Quit", Action::Quit);
        case ControlId::Preferences: return button("settings", L"Settings", Action::Settings);
        case ControlId::GoHome: return button("home", L"Go home", Action::GoHome);
        case ControlId::Thumbnail: return button("tv", L"Thumbnail", Action::ShowInfo);
        case ControlId::FileName:
        case ControlId::ArtistName:
        case ControlId::FolderName:
        case ControlId::PlaylistName: return std::make_unique<InfoLabel>(id);
        case ControlId::Properties: return button("info", L"Properties", Action::ShowInfo);
        case ControlId::Replay: return button("replay", L"Replay", Action::Replay);
        case ControlId::Chapters: return std::make_unique<PanelButton>("chapters", L"Chapters", PanelKind::Chapters);
        case ControlId::Favorite: return button("favorite", L"Favorite", Action::ToggleFavorite);
        case ControlId::Bookmark: return button("bookmark", L"Add bookmark", Action::AddBookmark);
        case ControlId::Bookmarks: return std::make_unique<PanelButton>("bookmarks", L"Bookmarks", PanelKind::Bookmarks);
        case ControlId::Playlists: {
            auto b = std::make_unique<IconButton>("playlist", Tr(L"Playlists"));
            b->onClick = [] {
                TheApp().ShowPlayer(false);
                TheApp().Navigate(Route{Section::Playlists, {}});
            };
            return b;
        }
        case ControlId::Count: break;
    }
    return std::make_unique<Widget>();
}

// --- SeekBar -----------------------------------------------------------------------

SeekBar::SeekBar() {
    interactive = true;
    focusable = true;
    cursor = IDC_HAND;  // a click lands right there (MPC-HC)
    width = Length::Grow();
    height = Length::Px(32);
    conn_ = Connect(TheApp().playerChanged, [this](unsigned m) {
        if (Repaints(this, m, kChangeTime | kChangeFile | kChangeChapterList)) Invalidate();
    });
    liveConn_ = Connect(LiveState::Get().changed, [this] { Invalidate(); });
}

SeekBar::~SeekBar() {
    // The bar can be rebuilt under the pointer: playback must not stay held.
    if (dragging_) TheApp().SeekTimeline(dragTime_, exact_, false);
}

Rect SeekBar::Track() const {
    const float h = compact ? 6.0f : slim ? (hoverX_ >= 0 || dragging_ ? 8.0f : 4.0f) : 26.0f;
    return {rect.x + pad.l, rect.Cy() - h / 2, rect.w - pad.H(), h};
}

double SeekBar::TimeAt(float x) const {
    const Rect t = Track();
    const double d = TheApp().player().State().duration;
    return std::clamp((x - t.x) / std::max(1.0f, t.w), 0.0f, 1.0f) * d;
}

bool SeekBar::OnMouseDown(const MouseEvent& e) {
    if (e.button != MouseButton::Left) return false;
    const PlayerState& s = TheApp().player().State();
    if (!TheApp().player().FileSettled() || s.duration <= 0 || !s.seekable) return true;
    dragging_ = true;
    dragSerial_ = s.loadSerial;
    dragFrom_ = ShownPosition(s);
    dragTime_ = TimeAt(e.x);
    // Shift temporarily inverts the video seek mode. Songs have no video keyframes.
    exact_ = !s.hasVideo || (TheApp().config().GetBool("playback.seekPrecise") != e.mods.shift);
    TheApp().SeekTimeline(dragTime_, exact_, true);
    Invalidate();
    return true;
}

bool SeekBar::OnMouseMove(const MouseEvent& e) {
    hoverX_ = e.x;
    if (dragging_ && (dragSerial_ != PS().loadSerial || !TheApp().player().FileSettled())) dragging_ = false;
    if (dragging_) {
        const double t = TimeAt(e.x);
        if (dragTime_ == t) return true;
        dragTime_ = t;
        TheApp().SeekTimeline(t, exact_, true);
    }
    Invalidate();
    return true;
}

bool SeekBar::OnMouseUp(const MouseEvent& e) {
    // A dropped drag (Esc, a lost capture) goes back to where it began, like the sliders.
    // WM_MOUSEMOVE may have been coalesced. The release coordinate is authoritative.
    if (dragging_ && dragSerial_ == PS().loadSerial)
        TheApp().SeekTimeline(e.cancelled ? dragFrom_ : TimeAt(e.x), e.cancelled || exact_, false);
    dragging_ = false;
    Invalidate();
    return true;
}

bool SeekBar::OnWheel(const WheelEvent& e) {
    if (!TheApp().player().State().fileLoaded) return false;
    SeekBy(5.0 * e.delta);  // with the position message, like the arrow keys
    return true;
}

// A slider's keys. The arrows and the page keys take the player's own steps (10 s, 1 min), so
// the bar seeks as the shortcuts do; Space still plays and pauses.
bool SeekBar::OnKeyDown(const KeyEvent& e) {
    const PlayerState& s = TheApp().player().State();
    if (e.mods.ctrl || e.mods.alt || e.mods.shift) return false;
    switch (e.key) {
        case VK_LEFT: Run(Action::SeekBackward); return true;
        case VK_RIGHT: Run(Action::SeekForward); return true;
        case VK_PRIOR: Run(Action::SeekForwardLong); return true;
        case VK_NEXT: Run(Action::SeekBackwardLong); return true;
        case VK_SPACE: Run(Action::PlayPause); return true;
        case VK_HOME:
        case VK_END:
            if (s.fileLoaded && s.duration > 0 && s.seekable) TheApp().player().SeekAbsolute(e.key == VK_HOME ? 0 : s.duration, true);
            return true;
        default: return false;
    }
}

void SeekBar::Describe(A11y& a) {
    const PlayerState& s = TheApp().player().State();
    a.role = Role::Slider;
    a.name = Tr(L"Seek bar");
    a.max = s.fileLoaded ? s.duration : 0;
    a.now = std::clamp(s.position, 0.0, a.max);
    const bool hours = a.max >= 3600;
    if (s.fileLoaded) a.value = Fmt(Tr(L"{0} of {1}"), {FormatTime(a.now, hours), FormatTime(a.max, hours)});
    a.step = 5;  // seconds, like the wheel
    if (s.fileLoaded) a.setRange = [](double v) { TheApp().player().SeekAbsolute(v, true); };
}

void SeekBar::OnMouseLeave() {
    hoverX_ = -1;
    Invalidate();
}

void SeekBar::Paint(Painter& p) {
    const PlayerState& s = TheApp().player().State();
    const Rect t = Track();
    // The played part stands 3:1 from the track (WCAG 1.4.11) in both themes and with every
    // accent, and the track is the lighter of the two in the light theme too (VIS-9). The tall bar
    // is a bgDeep groove, outlined in light where it would vanish in the bar; its played part is
    // the least step toward the accent that reads. Thin tracks are a line with the accent on it.
    // Over the picture (PiP) both are white: the theme's tones are made for its own surfaces.
    const bool light = Theme::Get().Mode() == ThemeMode::Light;
    const bool thin = slim || compact;
    const Color white = Color::Hex(0xFFFFFF);
    const Color track = overVideo ? white.Fade(0.3f) : thin ? Apart(P().lineStrong, P().bgBase, P().accent) : P().bgDeep;
    const Color played = overVideo ? white.Fade(0.92f)
                         : thin    ? P().accent
                                   : Apart(Color::Mix(track, P().accent, 0.32f), P().accent, track);
    const Color head = overVideo ? white : P().accent;
    p.Fill(t, track, 3.0f);
    if (!thin && light) p.Stroke(t, Apart(P().lineStrong, P().textSecondary, P().bgChrome), 3.0f);
    PaintFocusRing(p, t, 3.0f);
    // A file that is slow to open: a segment runs along the track (YouTube, Netflix). It comes in
    // kLoadingLineMs after the open, so a quick open never shows it, and fades out with it.
    const double since = TheApp().OpeningSince();
    const bool loading = since >= 0 && ui::AnimFloat::Now() - since >= App::kLoadingLineMs;
    if (loading != (lineShown_.Target() > 0)) lineShown_.To(loading ? 1.0f : 0.0f, loading ? 200.0f : 150.0f);
    if (const float a = lineShown_.Get(); a > 0) {
        const Color line = (overVideo ? white : P().accent).Fade(0.6f * a);
        if (ui::AnimFloat::ReducedMotion()) {
            p.Fill(t, line.Fade(0.5f), 3.0f);  // no motion: the track lit steadily
        } else {
            if (loading && !sweep_.Active()) {
                sweep_.Set(0);
                sweep_.To(1, 1100, ui::Ease::InOut);
            }
            const float seg = std::max(24.0f, t.w * 0.22f);
            p.PushClip(t);
            p.Fill({t.x - seg + (t.w + seg) * sweep_.Get(), t.y, seg, t.h}, line, 3.0f);
            p.PopClip();
        }
    } else if (sweep_.Active()) {
        // An invisible sweep otherwise keeps every window rendering until the full 1.1 s elapses.
        sweep_.Set(0);
    }
    if (loading) return;
    if (!s.fileLoaded || s.duration <= 0) return;
    const double pos = dragging_ ? dragTime_ : ShownPosition(s);
    const float k = static_cast<float>(std::clamp(pos / s.duration, 0.0, 1.0));
    if (!compact && !s.hasVideo && TheApp().config().GetBool("interface.musicWave")) {
        // Music: the song's own loudness as thin mirrored bars (SoundCloud), played part lit.
        // Until the scan is done (or for a stream) the bars lie flat, then grow into the wave.
        const float playX = t.x + t.w * k;
        if (!wave_) wave_ = std::make_unique<audio::TrackWave>(TheApp().player().Api());
        const std::vector<float>* wave =
            GetHost() ? wave_->Find(s.path, s.duration, GetHost()->Hwnd(), ui::Host::kRepaintMessage) : nullptr;
        if (wavePath_ != s.path) {
            wavePath_ = s.path;
            waveIn_.Set(0);
        }
        if (wave && waveIn_.Target() < 1) waveIn_.To(1, ui::AnimFloat::ReducedMotion() ? 0.0f : 260.0f, ui::Ease::Out);
        const float grow = wave ? waveIn_.Get() : 0.0f;
        const LevelTones bars = LevelColors();  // like the volume wedge: faint ahead, 3:1 played
        constexpr float pitch = 3, barW = 2;
        const float x0 = t.x + 6, span = t.w - 12, tallest = t.h - 6;
        const int n = std::max(1, static_cast<int>(span / pitch));
        for (int i = 0; i < n; ++i) {
            float v = 0;
            if (wave) {
                // The loudest of the wave's columns under this bar, so a short peak isn't lost.
                const size_t a = wave->size() * i / n, b = std::max(a + 1, wave->size() * (i + 1) / n);
                for (size_t j = a; j < b && j < wave->size(); ++j) v = std::max(v, (*wave)[j]);
            }
            const float bh = std::round(2 + (tallest - 2) * v * grow);
            const float bx = std::round(x0 + i * pitch);
            p.Fill({bx, std::round(t.Cy() - bh / 2), barW, bh}, bx < playX ? bars.level : bars.empty, 1);
        }
        const float x = std::clamp(playX, t.x + 2, t.Right() - 2);
        p.Fill({x - 2, t.Cy() - 10, 4, 20}, P().accent, 2);
        return;
    }
    // Buffered range ahead of the playhead (network streams).
    if (s.cacheTime > pos) {
        const float kc = static_cast<float>(std::clamp(s.cacheTime / s.duration, 0.0, 1.0));
        p.Fill({t.x + t.w * k, t.Bottom() - 3, t.w * (kc - k), 3}, P().line, 1);
    }
    p.Fill({t.x, t.y, t.w * k, t.h}, played, 3);
    // A-B loop range.
    const LiveValues& lv = LiveState::Get().V();
    if (!std::isnan(lv.abA)) {
        const float ax = t.x + t.w * static_cast<float>(std::clamp(lv.abA / s.duration, 0.0, 1.0));
        const float bx = std::isnan(lv.abB) ? ax : t.x + t.w * static_cast<float>(std::clamp(lv.abB / s.duration, 0.0, 1.0));
        if (bx > ax) p.Fill({ax, t.Bottom() - 3, bx - ax, 3}, P().accent, 1);
        p.Fill({std::round(ax) - 1, t.y, 2, t.h}, P().accent);
        if (bx > ax) p.Fill({std::round(bx) - 1, t.y, 2, t.h}, P().accent);
    }
    float lastMark = -1;
    for (const Chapter& c : s.chapters) {
        if (c.time <= 0 || c.time >= s.duration) continue;  // a mark past the end would sit beyond the bar
        const float cx = std::round(t.x + t.w * static_cast<float>(c.time / s.duration));
        if (cx == lastMark && !overVideo) continue;  // coincident opaque ticks
        lastMark = cx;
        if (slim)
            // A 4-8 DIP track has no room for a tick inside it: a 2 DIP gap in the track (uosc).
            p.Fill({cx - 1, t.y, 2, t.h}, P().bgChrome);
        else if (compact)
            p.Fill({cx, t.y, 1, t.h}, overVideo ? Color::Hex(0x000000, 0.6f) : P().bgPanel);  // a gap, like slim
        else
            // A dark notch in the played part, a grey tick ahead of it: lineStrong on the dark
            // track was about 1.3:1 and the chapters could not be told apart.
            p.Fill({cx, t.y + 6, 1, t.h - 12}, cx < t.x + t.w * k ? P().bgChrome : P().textTertiary);
    }
    const float x = std::clamp(t.x + t.w * k, t.x + 2, t.Right() - 2);
    if (slim)
        p.FillCircle({x, t.Cy()}, hoverX_ >= 0 || dragging_ ? 7.0f : 5.0f, head);
    else if (compact)
        p.Fill({x - 2, t.y - 2, 4, t.h + 4}, head, 2);
    else
        p.Fill({x - 2, t.Cy() - 10, 4, 20}, head, 2);
}

void SeekBar::PaintOver(Painter& p) {
    const PlayerState& s = TheApp().player().State();
    if (compact) return;
    if ((hoverX_ < 0 && !dragging_) || !s.fileLoaded || s.duration <= 0) return;
    const double t = dragging_ ? dragTime_ : TimeAt(hoverX_);
    std::wstring label = FormatTime(t, s.duration >= 3600);
    for (auto it = s.chapters.rbegin(); it != s.chapters.rend(); ++it)
        if (it->time <= t && !it->title.empty()) {
            label = it->title + L"  ·  " + label;
            break;
        }
    const float w = gfx::Text::Get().Measure(label, TextStyle::Small).width + 20;
    const Rect tr = Track();
    const float at = dragging_ ? tr.x + tr.w * static_cast<float>(t / s.duration) : hoverX_;
    const Size client = GetHost() ? GetHost()->ClientSize() : Size{rect.Right(), rect.Bottom()};
    const Rect bounds{0, 0, client.w, client.h};
    if (!dragging_) {
        // Where a click would land, under the tip (uosc, YouTube): easier to aim on a wide bar.
        const float hx = std::round(std::clamp(hoverX_, tr.x, tr.Right()));
        const float grow = slim ? 4.0f : 0.0f;
        p.Fill({hx - 1, tr.y - grow, 2, tr.h + 2 * grow}, P().textPrimary.Fade(0.7f), 1);
        // Not while dragging: the video itself shows the place, and the small one lagged behind it.
        PaintSeekPreview(p, tr, at, t, bounds);
    }
    const Rect tip{ClampedLeft(at, w, tr, bounds), tr.y - 34, w, 26};
    p.Shadow(tip, 4, 8, 3, 0.3f);
    p.Fill(tip, P().bgMenu, 4);
    p.Text(label, tip, TextStyle::Small, P().textPrimary, HAlign::Center);
}

// --- ControlBar ----------------------------------------------------------------------

ControlBar::ControlBar() {
    width = Length::Grow();
    height = Length::Px(kBarH);
    dir = Dir::Row;
    align = Align::Center;
    pad = {20, 0, 20, 0};
    gap = 6;
    interactive = true;  // swallow clicks between items (don't pause the video)
    // A right click between the buttons: add one, the bar's style, Customize player. The buttons
    // and the seek bar have their own (Rebuild).
    onContextMenu = [this](const MouseEvent& e) {
        if (Host* h = GetHost()) ShowContextMenu(h, {e.x, e.y}, ControlBarItems());
    };
    layoutConn_ = Connect(ControlLayoutChanged(), [this] { Rebuild(); });
    // Some items take their tooltip when built.
    langConn_ = Connect(TheApp().languageChanged, [this] { Rebuild(); });
    configToken_ = TheApp().config().Subscribe("interface.barStyle", [this](const std::string&) {
        Rebuild();
        if (Parent()) Parent()->InvalidateLayout();  // the bar height and the video area change
    });
    Rebuild();
}

ControlBar::~ControlBar() {
    TheApp().config().Unsubscribe(configToken_);
}

void ControlBar::Describe(A11y& a) {
    a.name = Tr(L"Control bar");
}

void ControlBar::ReadStyle() {
    const std::string style = TheApp().config().GetString("interface.barStyle");
    minimal_ = style == "minimal";
    classic_ = style == "classic";
    height = Length::Px(BarHeight());
    pad = minimal_ ? Insets{14, 0, 14, 0} : Insets{20, 0, 20, 0};
}

// A right click on a bar item: remove it, then the bar's menu. Not on the volume and speed
// buttons: their right click mutes and resets the speed.
void ControlBar::AddItem(ControlId cid) {
    if (!ControlAvailable(cid)) return;
    std::unique_ptr<Widget> w = CreateControl(cid);
    if (cid != ControlId::Volume && cid != ControlId::Speed && !w->onContextMenu) {
        Widget* raw = w.get();
        w->onContextMenu = [raw, cid](const MouseEvent& e) {
            if (Host* h = raw->GetHost()) ShowContextMenu(h, {e.x, e.y}, ControlBarItems(cid));
        };
    }
    AddChild(std::move(w));
}

SeekBar* ControlBar::AddSeekBar() {
    auto* seek = Add<SeekBar>();
    // Its own menu: a right click used to seek like a left one.
    seek->onContextMenu = [seek](const MouseEvent& e) {
        if (Host* h = seek->GetHost()) ShowContextMenu(h, {e.x, e.y}, ControlBarItems(ControlId::Count, true));
    };
    return seek;
}

void ControlBar::Rebuild() {
    ClearChildren();
    ReadStyle();
    if (minimal_) {
        // Play, the time and a slim seek bar; volume and the queue stay one click away.
        AddItem(ControlId::PlayPause);
        AddItem(ControlId::Time);
        auto* seek = AddSeekBar();
        seek->slim = true;
        seek->pad = {10, 0, 10, 0};
        for (ControlId cid : {ControlId::Duration, ControlId::Volume, ControlId::Playlist}) AddItem(cid);
        Add<FullscreenButton>();
        InvalidateLayout();
        return;
    }
    const ControlLayout& l = CurrentControlLayout();
    for (ControlId cid : l.left) AddItem(cid);
    auto* seek = AddSeekBar();
    seek->pad = {10, 0, 10, 0};
    for (ControlId cid : l.right) AddItem(cid);
    // Not in the customizable layout: it stays last, like the seek bar stays in the middle.
    Add<FullscreenButton>();
    InvalidateLayout();
}

void ControlBar::OnLayout() {
    // Taller than one row: the player gave it BarHeight() for a narrow window.
    const bool twoRows = !minimal_ && rect.h > 56.5f;
    // With the seek bar on its own row the buttons' row has room for the wedge again.
    for (auto& c : Children())
        if (auto* v = dynamic_cast<VolumeControl*>(c.get())) v->SetCollapsed(minimal_ || (!twoRows && rect.w < 900));
    if (!twoRows) {
        Widget::OnLayout();
        return;
    }
    // The items keep their row at the bottom, the seek bar's slot in it left empty between the
    // left and right groups; then the seek bar moves up into a row across the whole bar.
    const Rect full = rect;
    rect = {full.x, full.Bottom() - 56, full.w, 56};
    Widget::OnLayout();
    rect = full;
    for (auto& c : Children())
        if (auto* seek = dynamic_cast<SeekBar*>(c.get()))
            seek->Arrange({full.x + pad.l - seek->pad.l, full.y + 8, full.w - pad.H() + seek->pad.H(), 32});
}

void ControlBar::Paint(Painter& p) {
    // The bar and everything on it (buttons, seek bar, times, the seek tip in PaintOver) fade as
    // one: the opacity multiplies every primitive until PaintOver pops it, no offscreen layer.
    p.PushOpacity(opacity);
    if (floating) {
        // Over the picture: a rounded, opaque panel with a soft shadow, inset from the edges. Opaque,
        // so the picture's colours never show through it (no hue seam where the video changes).
        // A skin may ask for a see-through panel (controlBar.opacity); the shadow fades with it so it
        // does not darken the picture under the bar.
        const float r = minimal_ ? 20.0f : 14.0f;
        const float k = Theme::Get().BarOpacity();
        p.Shadow(rect, r, 18, 6, 0.40f * k);
        p.Fill(rect, P().bgChrome.Fade(k), r);
        p.Stroke(rect, P().line, r);
        return;
    }
    p.Fill(rect, P().bgChrome);
}

void ControlBar::PaintOver(Painter& p) {
    p.PopOpacity();
}

}  // namespace app
