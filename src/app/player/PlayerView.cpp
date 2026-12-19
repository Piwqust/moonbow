#include "app/player/PlayerView.h"

#include "Util.h"
#include "app/Actions.h"
#include "app/App.h"
#include "app/Cast.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/Shell.h"
#include "app/StandInArt.h"
#include "app/Torrents.h"
#include "app/library/LibraryCommon.h"
#include "app/player/Colorist.h"
#include "app/player/ColorReport.h"
#include "app/player/ControlBar.h"
#include "app/player/DetachedWindows.h"
#include "app/player/Episodes.h"
#include "app/player/LiveState.h"
#include "app/player/NowPlaying.h"
#include "app/player/PanelKit.h"
#include "app/player/PanelTabs.h"
#include "app/player/PlayerOverlays.h"
#include "app/player/SubStyle.h"
#include "app/player/VideoGrid.h"
#include "audio/LoopbackSupport.h"
#include "gfx/Text.h"
#include "library/MediaTypes.h"
#include "torrent/TorrentSource.h"

#include <algorithm>
#include <cmath>

namespace app {

using namespace ui;

namespace {

constexpr float kSideRail = 56;
constexpr float kSidePanel = 360;
constexpr float kFloatMargin = 16;  // the floating control bar's distance from the window edges
constexpr float kVideoPad = 10;

const PlayerState& PS() {
    return TheApp().player().State();
}

// The open video or PiP context menu: its labels ("Play", the checked track, the queue) are a
// snapshot, so it closes when the file, play/pause or the window mode changes under it.
Host* g_menuHost = nullptr;
Widget* g_menu = nullptr;

// The pointer outlives the menu: the id tells it from another popup made later at the address.
constexpr const char* kStaleMenuId = "player-menu";

void KeepMenu(Host* host, Widget* menu) {
    if (menu) menu->id = kStaleMenuId;
    g_menuHost = host;
    g_menu = menu;
}

// Posted: it can be asked for in the middle of a layout (a fullscreen switch lays out from WM_SIZE).
void CloseStaleMenu() {
    if (!g_menuHost || !g_menu) return;
    Host* host = g_menuHost;
    Widget* menu = g_menu;
    g_menuHost = nullptr;
    g_menu = nullptr;
    host->Post([host, menu] {
        if (host->IsPopupOpen(menu) && menu->id == kStaleMenuId) host->ClosePopup(menu);
    });
}

MenuItem Item(const wchar_t* label, Action a, const char* icon = "") {
    MenuItem m{Tr(label), ShortcutText(a), icon};
    m.enabled = Enabled(a);
    m.action = [a] { Run(a); };
    return m;
}

// One track of a type is active: radio items (a dot marks the current one).
std::vector<MenuItem> TrackItems(const wchar_t* type, const char* prop, bool allowOff) {
    std::vector<MenuItem> items;
    bool any = false;
    int ordinal = 0;
    for (const Track& t : PS().tracks) {
        if (t.type != type) continue;
        const std::wstring detail = panel::TrackDetail(t, false);  // no codec jargon, as in the panel
        const std::wstring name = panel::TrackName(t, ++ordinal);
        MenuItem m{detail.empty() ? name : name + L" · " + detail};
        m.radio = true;
        m.checked = t.selected;
        any |= t.selected;
        const int64_t id = t.id;
        m.action = [prop, id] { TheApp().player().SetTrack(prop, id); };
        items.push_back(std::move(m));
    }
    if (allowOff) {
        MenuItem off{Tr(L"Disable")};
        off.radio = true;
        off.checked = !any;
        off.action = [prop] { TheApp().player().SetTrack(prop, 0); };
        items.insert(items.begin(), std::move(off));
    }
    if (items.empty()) {
        MenuItem none{Tr(L"No tracks")};
        none.enabled = false;
        items.push_back(none);
    }
    return items;
}

MenuItem SpeedMenu(std::initializer_list<double> speeds) {
    MenuItem speed{Tr(L"Speed")};
    for (double sp : speeds) {
        wchar_t buf[32];
        swprintf_s(buf, L"%g×", sp);
        MenuItem m{panel::LocalDecimal(buf)};
        m.radio = true;
        m.checked = std::abs(PS().speed - sp) < 0.01;
        m.action = [sp] { TheApp().player().SetSpeed(sp); };
        speed.submenu.push_back(std::move(m));
    }
    return speed;
}

MenuItem PlayItem() {
    const PlayerState& s = PS();
    return Item(s.paused || !s.fileLoaded ? L"Play" : L"Pause", Action::PlayPause, s.paused || !s.fileLoaded ? "play" : "pause");
}

// The selected track of a type, by name as in the panels; "Off" without one.
std::wstring TrackValue(const wchar_t* type) {
    int ordinal = 0;
    for (const Track& t : PS().tracks) {
        if (t.type != type) continue;
        ++ordinal;
        if (t.selected) return panel::TrackName(t, ordinal);
    }
    return Tr(L"Off");
}

// A row that opens a bar button's panel (or one of its pages), its current value on the right.
MenuItem PanelRow(const wchar_t* label, const char* icon, PanelKind kind, std::wstring value, int page = 0) {
    MenuItem m{Tr(label), std::move(value), icon};
    m.action = [kind, page] {
        TogglePlayerPanel(kind, {});
        if (page) panel::ShowPanelPage(page);
    };
    return m;
}

// Short, as in design/explorations/2026-11-19-interface.html (04): the four commands people use
// most as big icons on top, what plays with its value on the right (a row opens the same panel
// as its bar button), a few tools, and everything else behind "All commands" (Ctrl+K).
// `head`: rows for the part under the pointer (the visualization...), on top. `tail`: rows that hide
// that part, at the end: right under the pointer a click one row off would hide the title.
void ShowVideoContextMenu(Host* host, Point at, std::vector<MenuItem> head, std::vector<MenuItem> tail = {}) {
    const PlayerState& s = PS();
    const bool music = s.fileLoaded && !s.hasVideo;
    std::vector<MenuItem> items = std::move(head);
    if (!items.empty()) items.push_back(MenuItem::Separator());
    if (!s.fileLoaded) {
        items.push_back(Item(L"Open file", Action::OpenFile, "file"));
        items.push_back(Item(L"Open folder", Action::OpenFolder, "folder"));
        items.push_back(Item(L"Open network stream", Action::OpenNetwork, "streaming"));
    } else {
        items.push_back(PanelRow(L"Audio", "audio-tracks", PanelKind::Tracks, TrackValue(L"audio")));
        if (music) {
            MenuItem lyrics{Tr(L"Lyrics style"), L"", "music"};
            lyrics.submenu = LyricsStyleItems();
            items.push_back(std::move(lyrics));
        } else {
            items.push_back(PanelRow(L"Subtitles", "subtitles", PanelKind::Subtitles, TrackValue(L"sub")));
            items.push_back(PanelRow(L"Video", "video", PanelKind::Video, L""));
        }
        items.push_back(PanelRow(L"Speed", "speed", PanelKind::Settings, panel::SpeedValue(), panel::kPlaySpeed));
        items.push_back(PanelRow(L"Sleep Timer", "sleep", PanelKind::Settings, panel::SleepValue(), panel::kPlaySleep));
        if (Has(parts::Tv)) items.push_back(PanelRow(L"Play on TV", "tv", PanelKind::Settings, Cast::Get().DeviceName(), panel::kPlayCast));
        items.push_back(MenuItem::Separator());
        items.push_back(Item(L"Queue", Action::TogglePlaylist, "list"));
        if (VideoGrid::Possible()) {
            items.push_back(Item(L"Show the queue as a grid", Action::Grid, "grid"));
            items.back().checked = VideoGrid::Get().On();
        }
        if (music) {
            MenuItem dock{Tr(L"Queue beside the music"), L"", "queue"};
            const std::string side = QueueDockSide();
            for (const auto& [value, label] : {std::pair<const char*, const wchar_t*>{"", L"Not pinned"},
                                               {"left", L"On the left"},
                                               {"right", L"On the right"}}) {
                MenuItem m{Tr(label)};
                m.radio = true;
                m.checked = side == value;
                const std::string v = value;
                m.action = [v] { SetQueueDockSide(v); };
                dock.submenu.push_back(std::move(m));
            }
            items.push_back(std::move(dock));
        }
        // Only when something in the music view was hidden: the way back to it.
        if (music) {
            std::vector<MenuItem> hidden = MusicHiddenItems();
            if (!hidden.empty()) {
                MenuItem back{Tr(L"Bring back hidden"), L"", "view"};
                if (hidden.size() > 1) {
                    std::vector<std::function<void()>> all;
                    for (const MenuItem& m : hidden) all.push_back(m.action);
                    MenuItem every{Tr(L"Bring back all")};
                    every.action = [all] {
                        for (const auto& f : all) f();
                    };
                    hidden.push_back(MenuItem::Separator());
                    hidden.push_back(std::move(every));
                }
                back.submenu = std::move(hidden);
                items.push_back(std::move(back));
            }
        }
        // Settings > Colorist: scopes, views over the picture, guides, picker.
        if (!music && Colorist::Get().Enabled()) items.push_back(Colorist::Get().Menu());
        // Any part of the player in a window of its own: the cover, the seek bar, the meters...
        MenuItem windows{Tr(L"Separate windows"), L"", "window"};
        windows.submenu = PanelWindowItems();
        items.push_back(std::move(windows));
        if (Enabled(Action::ShowInExplorer)) items.push_back(Item(L"Show in File Explorer", Action::ShowInExplorer, "folder"));
    }
    if (!tail.empty()) {
        items.push_back(MenuItem::Separator());
        for (MenuItem& m : tail) items.push_back(std::move(m));
    }
    items.push_back(MenuItem::Separator());
    items.push_back(Item(L"All commands…", Action::CommandPalette, "search"));

    std::vector<MenuItem> quick;
    if (s.fileLoaded) {
        quick.push_back(PlayItem());
        quick.push_back(Item(L"Next Item", Action::Next, "next"));
        if (!music) quick.push_back(Item(L"Picture in Picture", Action::PictureInPicture, "pip"));
        quick.push_back(Item(L"Fullscreen", Action::Fullscreen, "fullscreen"));
    }
    KeepMenu(host, ShowContextMenu(host, at, std::move(items), std::move(quick)));
}

// Whether text is a, or a + "\n" + b when b is not empty, without building that string per frame.
bool TipIs(const std::wstring& text, const std::wstring& a, const std::wstring& b) {
    if (b.empty()) return text == a;
    return text.size() == a.size() + 1 + b.size() && text.compare(0, a.size(), a) == 0 && text[a.size()] == L'\n' &&
           text.compare(a.size() + 1, b.size(), b) == 0;
}

// The basic keys, once: after the file's own messages (the languages picked, "Resuming from")
// are gone and a pause has passed, so one toast never replaces another.
void ShowShortcutHint(MainWindow* w, UINT delay, bool afterToast) {
    w->StartTimer(delay, [w, afterToast] {
        if (!TheApp().PlayerShown()) return;
        // A toast is the top popup: opened over a dialog or menu it would sit on top of it.
        if (ToastShown(w) || w->HasInteractivePopup()) return ShowShortcutHint(w, 250, true);
        if (afterToast) return ShowShortcutHint(w, 600, false);
        ShowToast(w,
                  Fmt(Tr(L"{0} — pause · {1} — fullscreen · {2} — all shortcuts"),
                      {ShortcutText(Action::PlayPause), ShortcutText(Action::Fullscreen),
                       ShortcutText(Action::KeyboardShortcuts)}),
                  "hotkeys", 8000);
    });
}

}  // namespace

void ShowPlayerContextMenu(Host* host, Point at, std::vector<MenuItem> head, std::vector<MenuItem> tail) {
    ShowVideoContextMenu(host, at, std::move(head), std::move(tail));
}

std::string QueueDockSide() {
    return TheApp().UiValue("player.queueDock");
}

void SetQueueDockSide(const std::string& side) {
    TheApp().SetUiValue("player.queueDock", side);
    MainWindow* w = TheApp().main();
    if (!w) return;
    // Posted: the pin button that calls this lives in the popover it closes.
    w->Post([side] {
        if (!side.empty()) ClosePlayerPanels();  // the popover's queue moved into the dock
        if (MainWindow* mw = TheApp().main())
            if (PlayerView* pv = mw->playerView()) pv->InvalidateLayout();
    });
}

void ShowPipContextMenu(Host* host, Point at) {
    // Short: the PiP window is as small as 256x144 DIP and an in-window menu can't leave it.
    std::vector<MenuItem> items;
    items.push_back(PlayItem());
    MenuItem audio{Tr(L"Audio"), L"", "audio-tracks"};
    audio.submenu = TrackItems(L"audio", "aid", true);
    items.push_back(std::move(audio));
    MenuItem subs{Tr(L"Subtitle"), L"", "subtitles"};
    subs.submenu = TrackItems(L"sub", "sid", true);
    items.push_back(std::move(subs));
    MenuItem speed = SpeedMenu({0.5, 1.0, 1.25, 1.5, 2.0});
    speed.icon = "speed";
    items.push_back(std::move(speed));
    items.push_back({Tr(L"Back to full window"), ShortcutText(Action::PictureInPicture), "open", false, true, false, false,
                     [] { TheApp().main()->Post([] { TheApp().main()->SetPictureInPicture(false); }); }});
    KeepMenu(host, ShowContextMenu(host, at, std::move(items)));
}

// The video rectangle: a transparent hole the mpv child window shows through,
// framed by the chrome color. Handles clicks, double clicks, wheel, menu, and
// press-and-hold for a temporary 2× speed.
class PlayerView::VideoArea : public Widget {
public:
    VideoArea(MainWindow* window, PlayerView* owner) : window_(window), owner_(owner) {
        interactive = true;
        onContextMenu = [this](const MouseEvent& e) { ShowVideoContextMenu(GetHost(), {e.x, e.y}, {}); };
    }
    ~VideoArea() override {
        window_->CancelTimer(holdTimer_);
        window_->CancelTimer(revealTimer_);
        if (holding_) TheApp().player().SetSpeed(holdSpeed_);
    }
    bool Holding() const { return holding_; }
    bool OnMouseDown(const MouseEvent& e) override {
        // Before / after: a press on the line drags it, no click.
        if (e.button == MouseButton::Left && GetHost() &&
            Colorist::Get().CompareHit(owner_->VideoRect(), e.x, e.y, GetHost()->Scale())) {
            compareDrag_ = true;
            down_ = clickPending_ = false;
            return true;
        }
        if (e.button == MouseButton::Left) {
            // The click acts on release, so that a long press can mean 2× instead.
            down_ = true;
            downX_ = e.x;
            downY_ = e.y;
            clickPending_ = false;
            window_->CancelTimer(holdTimer_);
            holdTimer_ = 0;
            const PlayerState& s = PS();
            if (s.fileLoaded && !s.paused && !s.eof && TheApp().config().GetBool("controls.holdSpeed"))
                holdTimer_ = window_->StartTimer(kHoldMs, [this] {
                    holdTimer_ = 0;
                    BeginHold();
                });
        } else if (e.button == MouseButton::Middle) {
            if (TheApp().config().GetBool("controls.middleClick")) Run(Action::Fullscreen);
        } else if (e.button == MouseButton::X1 || e.button == MouseButton::X2) {
            if (TheApp().config().GetBool("controls.sideButtons"))
                Run(e.button == MouseButton::X1 ? Action::Previous : Action::Next);
        }
        return true;
    }
    bool OnMouseUp(const MouseEvent& e) override {
        if (compareDrag_) {
            compareDrag_ = false;
            return true;
        }
        panning_ = false;
        if (e.button != MouseButton::Left || !down_) return true;  // e.g. the release after a double click
        down_ = false;
        window_->CancelTimer(holdTimer_);
        holdTimer_ = 0;
        if (holding_) EndHold();
        else clickPending_ = true;
        return true;
    }
    // Host calls this right after OnMouseUp, and only for a release over the video: a release
    // elsewhere or a lost capture (Alt+Tab mid-press) is no click.
    void OnClick() override {
        if (!clickPending_) return;
        clickPending_ = false;
        // The picker's click copies the values instead of pausing.
        if (Colorist::Get().PickerClick()) return;
        // The grid: another picture gets the sound and the controls.
        if (VideoGrid& grid = VideoGrid::Get(); grid.Showing() && GetHost()) {
            const Point m = GetHost()->MousePos();
            const int cell = grid.CellAt(m.x, m.y);
            if (cell >= 0 && !grid.IsCurrent(cell)) {
                pausedByClick_ = false;
                return grid.Choose(cell);
            }
        }
        // A DVD or Blu-ray menu takes the click on its buttons: mpv learns where the pointer is in
        // the video window's pixels, then presses what is there (discnav).
        if (Live().V().discMenu) {
            if (Host* h = GetHost()) {
                const Point m = h->MousePos();
                const float s = h->Scale();
                Player& p = TheApp().player();
                p.Command({"mouse", std::to_string(static_cast<int>((m.x - rect.x) * s)),
                           std::to_string(static_cast<int>((m.y - rect.y) * s))});
                p.Command({"discnav", "mouse-click"});
            }
            return;
        }
        // Clicks right after a double click at an edge go on seeking there, as on YouTube.
        if (Host* h = GetHost(); h && edgeSide_ && GetTickCount64() - edgeAt_ < kEdgeRepeatMs &&
                                 EdgeAt(h->MousePos().x) == edgeSide_) {
            SeekEdge(edgeSide_);
            return;
        }
        // Settings > Controls > Mouse; play/pause by default, like MPC-HC (a double click undoes it).
        pausedByClick_ = PS().fileLoaded && TheApp().config().GetString("controls.singleClick") == "playPause";
        VideoSingleClick();
    }
    bool OnDoubleClick(const MouseEvent& e) override {
        down_ = clickPending_ = false;
        if (window_->PictureInPicture()) return true;
        const bool undo = pausedByClick_ && TheApp().config().GetString("controls.doubleClick") != "none";
        pausedByClick_ = false;
        if (undo) Run(Action::PlayPause);
        if (VideoGrid::Get().Showing()) {  // the first click chose the picture: it alone from now on
            VideoGrid::Get().Leave();
            return true;
        }
        if (const int side = EdgeAt(e.x)) {
            SeekEdge(side);
            return true;
        }
        edgeSide_ = 0;
        VideoDoubleClick();
        return true;
    }
    bool OnMouseMove(const MouseEvent& e) override {
        // The colour picker: a cross over the picture, the values follow it; no window drag.
        Colorist& colorist = Colorist::Get();
        if (compareDrag_ && GetHost()) {
            colorist.CompareDragTo(owner_->VideoRect(), e.x, GetHost()->Scale());
            return true;
        }
        const bool onLine = GetHost() && colorist.CompareHit(owner_->VideoRect(), e.x, e.y, GetHost()->Scale());
        cursor = onLine ? IDC_SIZEWE : colorist.Picker() ? IDC_CROSS : panning_ ? IDC_SIZEALL : IDC_ARROW;
        if (colorist.Picker() && GetHost()) {
            colorist.PickerMove(owner_->VideoRect(), e.x, e.y, GetHost()->Scale());
            owner_->Invalidate();
            down_ = false;
        }
        if (PanTo(e)) return true;
        if (down_ && DragStarted(e)) {
            BeginWindowDrag();
            return true;
        }
        window_->PointerMoved(e.x, e.y);
        if (VideoGrid& grid = VideoGrid::Get(); grid.Showing()) {
            const int cell = grid.CellAt(e.x, e.y);
            if (grid.Hover(cell)) owner_->Invalidate();
            tooltip = grid.IsCurrent(cell) ? std::wstring() : grid.NameOf(cell);
        } else if (owner_->topTip_.empty() || !owner_->topInfo_.Contains(e.x, e.y)) tooltip.clear();
        else if (tooltip != owner_->topTip_) tooltip = owner_->topTip_;
        // Near the bottom edge the floating bar stays up while the pointer rests there.
        // The card wherever it stands.
        const ControlBar* bar = owner_->bar_;
        const bool nearBottom = window_->BarOverlays() && (bar->Card() ? bar->rect.Inset(-48).Contains(e.x, e.y)
                                                                       : e.y >= rect.Bottom() - kRevealZone);
        if (nearBottom && !revealTimer_) {
            revealTimer_ = window_->StartTimer(500, [this] {
                if (window_->Hot() == this && window_->BarOverlays()) window_->PokeChrome();
            }, true);
        } else if (!nearBottom && revealTimer_) {
            window_->CancelTimer(revealTimer_);
            revealTimer_ = 0;
        }
        return false;
    }
    void OnMouseLeave() override {
        window_->CancelTimer(revealTimer_);
        revealTimer_ = 0;
        if (VideoGrid::Get().Hover(-1)) owner_->Invalidate();
        if (Colorist::Get().Picker()) {
            Colorist::Get().PickerLeave();
            owner_->Invalidate();
        }
    }
    bool OnWheel(const WheelEvent& e) override {
        if (const Rect v = owner_->VideoRect(); e.mods.ctrl && !e.horizontal) {  // zoom to the pointer
            const double s = GetHost()->Scale();
            ZoomVideo(e.delta * 0.15, (e.x - v.Cx()) * s, (e.y - v.Cy()) * s);
            return true;
        }
        VideoWheel(e.delta, e.horizontal);
        return true;
    }
    // From edge to edge under the card, as it leaves no bar for the picture to line up with.
    Rect Inner(bool immersive) const {
        return immersive || owner_->bar_->Card() ? rect : Rect{rect.x + kVideoPad, rect.y, rect.w - 2 * kVideoPad, rect.h};
    }

private:
    static constexpr UINT kHoldMs = 400;
    static constexpr ULONGLONG kEdgeRepeatMs = 700;
    static constexpr float kRevealZone = 120;
    // -1 / 1 for a point in the left / right quarter of the picture, when a double click there
    // seeks (controls.doubleClickEdges); 0 elsewhere.
    int EdgeAt(float x) const {
        const PlayerState& s = PS();
        if (!s.fileLoaded || s.duration <= 0 || !TheApp().config().GetBool("controls.doubleClickEdges")) return 0;
        const float zone = rect.w * 0.25f;
        return x < rect.x + zone ? -1 : x >= rect.Right() - zone ? 1 : 0;
    }
    void SeekEdge(int side) {
        edgeSide_ = side;
        edgeAt_ = GetTickCount64();
        Run(side < 0 ? Action::SeekBackward : Action::SeekForward);
    }
    // A picture larger than its area, or a 360° one, goes with the hand instead of the window. True
    // when the move was that.
    bool PanTo(const MouseEvent& e) {
        Host* h = GetHost();
        if (!h || h->Pressed() != this || window_->PictureInPicture() || !Live().PictureMovable()) {
            panning_ = false;
            return false;
        }
        const float s = h->Scale(), dx = (e.x - downX_) * s, dy = (e.y - downY_) * s;
        if (!panning_) {
            if (!down_ || (std::fabs(dx) < GetSystemMetrics(SM_CXDRAG) && std::fabs(dy) < GetSystemMetrics(SM_CYDRAG)))
                return false;
            panning_ = true;
            down_ = clickPending_ = false;
            window_->CancelTimer(holdTimer_);
            holdTimer_ = 0;
            if (holding_) EndHold();
        }
        Live().DragPicture(dx, dy);
        downX_ = e.x, downY_ = e.y;
        return true;
    }
    // Past the system drag distance a press on the video moves the window (Media Player Classic):
    // drag beats the click and the 2× hold.
    bool DragStarted(const MouseEvent& e) const {
        Host* h = GetHost();
        if (!h || h->IsFullscreen() || window_->PictureInPicture() || !TheApp().config().GetBool("controls.dragWindow"))
            return false;
        // The move loop follows the real button: a posted test press (input.ps1) must not start it.
        if (GetKeyState(VK_LBUTTON) >= 0) return false;
        const float s = h->Scale();
        return std::fabs(e.x - downX_) * s >= GetSystemMetrics(SM_CXDRAG) ||
               std::fabs(e.y - downY_) * s >= GetSystemMetrics(SM_CYDRAG);
    }
    void BeginWindowDrag() {
        down_ = clickPending_ = false;
        window_->CancelTimer(holdTimer_);
        holdTimer_ = 0;
        if (holding_) EndHold();
        const HWND hwnd = GetHost()->Hwnd();
        POINT pt;
        GetCursorPos(&pt);
        ::ReleaseCapture();  // Host cancels the press; the window's own move loop takes the mouse
        SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(pt.x, pt.y));
    }
    void BeginHold() {
        const PlayerState& s = PS();
        if (!down_ || !s.fileLoaded || s.paused) return;
        holding_ = true;
        holdSpeed_ = s.speed;
        TheApp().player().SetSpeed(2.0);
        owner_->Invalidate();
    }
    void EndHold() {
        holding_ = false;
        TheApp().player().SetSpeed(holdSpeed_);
        owner_->Invalidate();
    }
    MainWindow* window_;
    PlayerView* owner_;
    bool pausedByClick_ = false;
    bool down_ = false, holding_ = false, clickPending_ = false;
    bool compareDrag_ = false;  // dragging the before / after line
    bool panning_ = false;      // dragging a zoomed or 360° picture
    float downX_ = 0, downY_ = 0;
    double holdSpeed_ = 1;
    UINT_PTR holdTimer_ = 0, revealTimer_ = 0;
    int edgeSide_ = 0;     // the edge of the last seeking double click
    ULONGLONG edgeAt_ = 0;  // when it (or a click after it) seeked
};

// Shown instead of a black player when a file can't be opened.
class PlayerView::ErrorCard : public Widget {
public:
    ErrorCard() {
        dir = Dir::Column;
        align = Align::Center;
        gap = 8;
        pad = Insets::All(28);
        width = Length::Px(440);
        // The library's "Damaged file" chip says the same thing with the same sign (ItemGrid.cpp).
        icon_ = Add<IconView>("warning", 32);
        icon_->color = [] { return P().danger; };
        title_ = Add<Label>(L"", TextStyle::Heading, Tone::Primary);
        title_->halign = HAlign::Center;
        title_->wrap = true;
        title_->maxLines = 2;
        title_->width = Length::Grow();
        body_ = Add<Label>(L"", TextStyle::Body, Tone::Secondary);
        body_->halign = HAlign::Center;
        body_->wrap = true;
        body_->width = Length::Grow();
        // mpv's own words help a bug report, not the person in front of the card: only on request.
        more_ = Add<LinkButton>(L"", TextStyle::Small);
        more_->onClick = [this] {
            more_->visible = false;
            detail_->visible = true;
            InvalidateLayout();
        };
        detail_ = Add<Label>(L"", TextStyle::Small, Tone::Tertiary);
        detail_->halign = HAlign::Center;
        detail_->width = Length::Grow();
        auto* row = Add<Widget>();
        row->dir = Dir::Row;
        row->gap = 8;
        row->pad.t = 12;
        next_ = row->Add<Button>(L"", ButtonKind::Primary, "next");
        next_->onClick = [] { Run(Action::Next); };
        // A single file has nothing to go on to: the way out is back where it was opened from.
        back_ = row->Add<Button>(L"", ButtonKind::Primary);
        back_->onClick = [] { TheApp().ShowPlayer(false); };
        // Outlined: a Secondary button's fill is the card's own colour.
        close_ = row->Add<Button>(L"", ButtonKind::Outline);
        close_->onClick = [] { Run(Action::CloseMedia); };
    }
    // Like a dialog: named by what went wrong, and the keyboard starts on its first button.
    void Describe(A11y& a) override {
        a.role = Role::Window;
        a.name = title_->Text() + L". " + body_->Text();
    }
    void OnShown() {
        Widget* first = next_->visible ? next_ : back_->visible ? back_ : close_;
        if (Host* h = GetHost())
            h->Post([this, h, first] {
                if (visible) h->SetFocus(first, true);
            });
    }
    void Refresh() {
        App& app = TheApp();
        title_->SetText(Fmt(Tr(L"Can't open “{0}”"), {FileNameOf(app.FailedPath())}));
        const std::wstring& err = app.FailedError();
        const std::wstring& path = app.FailedPath();
        const bool stream = path.find(L"://") != std::wstring::npos;
        const bool missing = !stream && !lib::MaybeExists(path);
        // A 0-byte file is a download or copy that never finished: "damaged or unsupported" would
        // send the person to look for another player.
        const bool empty = !stream && !missing && lib::IsEmptyLocalFile(path);
        body_->SetText(missing  ? Tr(L"The file was moved or deleted.")
                       : torrent::IsStreamUrl(path)
                           ? Tr(L"This torrent couldn't be opened. It may no longer be in Torrents: add it again.")
                       : stream ? Tr(L"The stream is unavailable. Check the link and your connection.")
                       : empty  ? Tr(L"The file is empty: it was probably not fully downloaded or copied.")
                                : Tr(L"The file is damaged or its format isn't supported."));
        detail_->SetText(err.empty() ? std::wstring() : L"mpv: " + err);
        more_->text = Tr(L"More details");  // here, not when built: after a language switch too
        next_->SetText(Tr(L"Next file"));
        back_->SetText(Tr(L"Back to library"));
        close_->SetText(Tr(L"Close"));
        detail_->visible = false;
        more_->visible = !err.empty();
        const int nextIndex = app.queue().NextIndex(true);
        next_->visible = nextIndex >= 0 && nextIndex != app.queue().Current();
        back_->visible = !next_->visible && HasLibrary();
        InvalidateLayout();
    }
    void Paint(Painter& p) override { p.Fill(rect, P().bgPanel, 12); }
    std::wstring Spoken() const { return title_->Text() + L". " + body_->Text(); }

private:
    IconView* icon_;
    Label *title_, *body_, *detail_;
    LinkButton* more_;
    Button *next_, *back_, *close_;
};

PlayerView::PlayerView(MainWindow* window) : window_(window) {
    dir = Dir::None;
    width = Length::Grow();
    height = Length::Grow();

    // Children paint first-to-last and are hit-tested last-to-first: whatever may lie over the
    // full-size video (the fullscreen side panel, the chips, the bar) comes after it.
    video_ = Add<VideoArea>(window, this);
    music_ = AddChild(CreateMusicView());
    music_->visible = false;
    start_ = AddChild(CreateStartView());
    start_->visible = false;
    auto* dock = Add<Panel>();
    dock->fill = [] { return P().bgBase; };
    dock->dir = Dir::Column;
    dock->AddChild(panel::BuildQueueTab(false, true));
    dock->visible = false;
    dock_ = dock;
    error_ = Add<ErrorCard>();
    error_->visible = false;

    // Opaque: the rail draws its panel 8 DIP inside, and over the picture that gutter showed video.
    auto* side = Add<Panel>();
    side->fill = [] { return P().bgBase; };
    side_ = side;
    side_->dir = Dir::Row;
    sideWanted_ = TheApp().UiValue("player.sidePanel") == "1";  // as it was left (ui.json)
    side_->visible = sideWanted_;
    auto* rail = side_->Add<NavSidebar>();
    rail->SetCollapsed(true);
    rail->SetInPlayer(true);
    sidePane_ = side_->Add<LibraryPane>(true);
    sidePane_->width = Length::Px(kSidePanel);

    pip_ = AddChild(CreatePipOverlay(window));
    pip_->visible = false;
    nextEpisode_ = Add<NextEpisodeCard>(window);
    skipChapter_ = Add<SkipChapterButton>(nextEpisode_);
    castCard_ = AddChild(MakeCastCard());
    castConn_ = Connect(Cast::Get().changed, [this] { InvalidateLayout(); });
    bar_ = Add<ControlBar>();
    stats_ = std::make_unique<StatsOverlay>(window, [this] { Invalidate(); });
    colorReport_ = std::make_unique<ColorReportOverlay>([this] { Invalidate(); });

    playerConn_ = Connect(TheApp().playerChanged, [this](unsigned m) {
        if (covered_ && TheApp().OpeningSince() < 0) {
            covered_ = false;
            // mpv has presented the first picture. Uncover local video in this paint.
            if (PS().hasVideo && PS().shownSerial == PS().loadSerial && PS().path.find(L"://") == std::wstring::npos)
                picture_.Set(1.0f);
            else
                picture_.To(1.0f, 90, ui::Ease::Out);
            InvalidateLayout();  // the card's glass goes over the picture from now on
        }
        if (m & (kChangeError | kChangeFile)) error_->Refresh();
        if ((m & kChangeError) && !TheApp().FailedPath().empty()) a11y::Announce(window_, error_->Spoken());
        // The basic keys once, at the first file ever played in the player (the onboarding has no page for
        // them). A song started from the library stays there: the toast would cover the page header.
        if ((m & kChangeFile) && PS().fileLoaded && (TheApp().PlayerShown() || TheApp().PlayerPending()) &&
            TheApp().UiValue("hint.shortcuts") != "1") {
            TheApp().SetUiValue("hint.shortcuts", "1");
            ShowShortcutHint(window_, 1800, false);
        }
        if ((m & kChangeFile) || ((m & kChangeState) && PS().paused != menuPaused_)) CloseStaleMenu();
        menuPaused_ = PS().paused;
        // The fullscreen top panel names the chapter and the title.
        if ((m & (kChangeChapters | kChangeMeta)) && window_->IsFullscreen()) Invalidate();
        // In a queue mpv goes on to the next file by itself: say which one it skipped.
        if ((m & kChangeAdvance) && !PS().skippedPath.empty())
            ShowToast(window_, Fmt(Tr(L"Skipped “{0}”: it can't be played"), {FileNameOf(PS().skippedPath)}), "info",
                      4000);
        if (m & (kChangeTracks | kChangeFile | kChangeState | kChangeError)) InvalidateLayout();
        // The thin progress line repaints only when it grows by a pixel.
        if ((m & kChangeTime) && thinShown_) {
            const PlayerState& s = PS();
            const int px = s.duration > 0 ? static_cast<int>(thinW_ * std::clamp(s.position / s.duration, 0.0, 1.0)) : 0;
            if (px != thinPx_) Invalidate();
        }
    });
    screenConn_ = Connect(TheApp().screenChanged, [this] {
        UpdateStats();
        if (TheApp().PlayerShown()) TheApp().images().Trim();  // the library's pictures are out of sight
    });
    window->onMinimized = [] { TheApp().images().Trim(); };
    coloristConn_ = Connect(Colorist::Get().changed, [this] { Invalidate(); });
    sampleConn_ = Connect(Colorist::Get().sampled, [this] { Invalidate(); });
    // Subtitles shown, moved or resized: the skip / next-episode chips keep clear of them.
    liveConn_ = Connect(Live().changed, [this] {
        if (skipChapter_->visible || nextEpisode_->visible) InvalidateLayout();
    });
    configToken_ = TheApp().config().Subscribe("general.developerMode", [this](const std::string&) { UpdateStats(); });
    colorReportToken_ = TheApp().config().Subscribe("video.colorReport", [this](const std::string&) { UpdateStats(); });
    // The bar, the cards and the music view follow a language switch themselves (or translate when
    // painted); the error card and the pinned queue take their strings when built.
    langConn_ = Connect(TheApp().languageChanged, [this] {
        error_->Refresh();
        dock_->ClearChildren();
        dock_->AddChild(panel::BuildQueueTab(false, true));
        InvalidateLayout();
    });
}

PlayerView::~PlayerView() {
    TheApp().config().Unsubscribe(configToken_);
    TheApp().config().Unsubscribe(colorReportToken_);
    if (torrentTimer_) window_->CancelTimer(torrentTimer_);
}

void PlayerView::UpdateStats() {
    stats_->SetShown(TheApp().config().GetBool("general.developerMode") && TheApp().PlayerShown() &&
                     !window_->PictureInPicture());
    colorReport_->SetShown(TheApp().config().GetBool("video.colorReport") && TheApp().PlayerShown() &&
                           !window_->PictureInPicture());
}

void PlayerView::SetSidePanel(bool shown) {
    sideWanted_ = shown;
    TheApp().SetUiValue("player.sidePanel", shown ? "1" : "0");
    side_->visible = shown && !window_->PictureInPicture() && HasLibrary();
    InvalidateLayout();
}

bool PlayerView::PipControlsShown() const {
    return pip_ && PipOverlayShown(pip_);
}

Rect PlayerView::VideoRect() const {
    if (music_->visible) return {};
    const VideoGrid& grid = VideoGrid::Get();
    return grid.Showing() && !window_->PictureInPicture() ? grid.MainRect() : PictureRect();
}

Rect PlayerView::PictureRect() const {
    // While App::PlayerPending the player is laid out unseen: mpv's window goes there already.
    if (!visible && !TheApp().PlayerPending()) return {};
    return video_->Inner(window_->IsFullscreen() || window_->UiHidden());
}

// Height of the strip mpv draws two lines of subtitles in, from the bottom of a picture `h` DIP
// tall; 0 while none are shown. mpv sizes them in pixels of a 720-line picture.
float PlayerView::SubtitleBand(float h) const {
    const PlayerState& s = PS();
    const LiveValues& lv = Live().V();
    const bool shown = lv.subVisible && std::any_of(s.tracks.begin(), s.tracks.end(), [](const Track& t) {
        return t.selected && t.type == L"sub";
    });
    if (!shown || h <= 0) return 0;
    const Config& c = TheApp().config();
    const double lines = 2.5 * SubtitleFontSize(c) * (lv.subScale > 0 ? lv.subScale : 1);
    const double margin = c.GetDouble("subtitles.marginBottom");
    const double raised = std::clamp(100 - lv.subPos, 0.0, 100.0) / 100 * h;
    if (c.GetString("subtitles.sizeMode") == "pixels") {
        const float scale = GetHost() ? GetHost()->Scale() : 1.0f;
        return static_cast<float>((lines + margin * h / 720) / scale + raised);
    }
    return static_cast<float>((lines + margin) / 720 * h + raised);
}

void PlayerView::OnLayout() {
    const bool immersive = window_->IsFullscreen() || window_->UiHidden();
    const PlayerState& s = PS();
    // Fullscreen, hide-UI or PiP switched: an open video menu sits where the old layout had it.
    const int mode = (window_->IsFullscreen() ? 1 : 0) | (window_->UiHidden() ? 2 : 0) | (window_->PictureInPicture() ? 4 : 0);
    if (mode != layoutMode_) {
        if (layoutMode_ >= 0) CloseStaleMenu();
        layoutMode_ = mode;
    }
    // A song opened at launch has the music view before it loads: no video layout in between.
    const QueueItem* opening = TheApp().OpeningSince() >= 0 ? TheApp().queue().CurrentItem() : nullptr;
    // During replacement mpv clears the old tracks before reporting the new ones. Don't
    // build the music screen and request a cover for a video in that gap.
    if (opening && TheApp().player().FileSettled() && !s.tracks.empty()) opening = nullptr;
    const bool audioOnly = opening ? library::KindOf(opening->path) == library::MediaKind::Audio
                                   : s.fileLoaded && !s.hasVideo;
    const float barH = bar_->BarHeight(rect.w);
    const bool card = bar_->Card();
    const float docked = card ? 0.0f : barH;  // the row a bar that isn't a card has under the video
    const bool pip = window_->PictureInPicture();

    // PiP has no room for it; it comes back with the full window.
    side_->visible = sideWanted_ && !pip && HasLibrary();
    float x = rect.x;
    // At most 45% of a small window (800 DIP: 360 instead of 416), so the video stays usable.
    const float sideW = std::min({kSideRail + kSidePanel, std::max(280.0f, std::floor(rect.w * 0.45f)), rect.w});
    if (side_->visible) sidePane_->width = Length::Px(std::max(0.0f, sideW - kSideRail));
    if (side_->visible && !immersive) {
        side_->Arrange({rect.x, rect.y, sideW, rect.h - docked});
        x += sideW;
    } else if (side_->visible) {
        // Fullscreen: an opaque sheet along the whole left edge over the picture (it kept its
        // windowed rect before, with the video showing around it). The bar draws on top of it.
        side_->Arrange({rect.x, rect.y, sideW, rect.h});
    }
    // A floating bar (fullscreen, or windowed auto-hide) leaves the whole height to the video.
    const bool overlay = window_->BarOverlays() && !audioOnly;
    const Rect area = immersive ? rect : Rect{x, rect.y, rect.Right() - x, rect.h - (overlay ? 0.0f : docked)};
    video_->Arrange(area);
    music_->visible = audioOnly;
    // The pinned queue takes a side of the music view while there is room for both (not over
    // the floating fullscreen bar).
    Rect musicArea = immersive ? area : video_->Inner(false);
    const std::string dockSide = QueueDockSide();
    const float dockW = 360;
    dock_->visible = audioOnly && !pip && !immersive && !dockSide.empty() && musicArea.w - dockW >= 480;
    if (dock_->visible) {
        dock_->Arrange({dockSide == "left" ? musicArea.x : musicArea.Right() - dockW, musicArea.y, dockW, musicArea.h});
        if (dockSide == "left") musicArea.x += dockW;
        musicArea.w -= dockW;
    }
    if (audioOnly) {
        const float strip = card && !immersive ? bar_->CardStrip() : 0.0f;
        SetMusicBleed(strip);
        music_->Arrange({musicArea.x, musicArea.y, musicArea.w, musicArea.h - strip});
    }

    const float chrome = window_->ChromeOpacity();
    bar_->opacity = immersive || overlay ? chrome : 1.0f;
    // Tab brings a hidden bar back (MainWindow::HandleMessage) before its fade has begun.
    const bool keyboardOnBar = window_->FocusVisible() && bar_->IsAncestorOf(window_->Focus());
    bar_->visible = !pip && (!(immersive || overlay) || chrome > 0.01f || keyboardOnBar);
    // Over the video the bar floats (unless "full width" is chosen) and slides a few DIP while it
    // fades, so showing and hiding read as one motion rather than a blink.
    // The fullscreen side panel is a full-height sheet: the bar keeps to the picture beside it
    // (centred there), or it covered the panel's bottom rows (VF-02).
    const float barX = side_->visible && immersive ? rect.x + sideW : rect.x;
    const float barW = rect.Right() - barX;
    const bool floats = (immersive || overlay) && !bar_->Classic() && barW >= 480;
    bar_->floating = floats;
    const bool inGrid = VideoGrid::Get().Showing();
    bar_->overPicture = (s.fileLoaded && s.hasVideo && !covered_) || inGrid;
    const float slide = immersive || overlay ? (1 - chrome) * 10 : 0.0f;
    if (card) {
        const float from = immersive ? barX : x;
        bar_->Arrange(bar_->CardRect(audioOnly && !immersive ? musicArea : Rect{from, rect.y, rect.Right() - from, rect.h}));
    } else if (floats) {
        // Fullscreen and maximized: a longer timeline (70 % of the width, 1180-1600 DIP) instead
        // of 13 s per DIP of a film on a 2560-wide screen; the minimal bar keeps its narrow width.
        const bool wide = window_->IsFullscreen() || window_->IsWindowMaximized();
        const float full = wide ? std::clamp(std::floor(rect.w * 0.7f), 1180.0f, 1600.0f) : 1180.0f;
        const float w = std::min(barW - 32, bar_->Minimal() ? 760.0f : full);
        bar_->Arrange({std::round(barX + (barW - w) / 2), rect.Bottom() - kFloatMargin - barH + slide, w, barH});
    } else {
        bar_->Arrange({barX, rect.Bottom() - barH + slide, barW, barH});
    }
    const float barSpace = barH + (floats ? kFloatMargin : 0.0f);
    pip_->visible = pip;
    if (pip) pip_->Arrange(rect);

    // Only once mpv has nothing left to try: a failed file in a queue is skipped (a toast says so),
    // and the card would flash with the next file's name.
    const bool errorWas = error_->visible;
    error_->visible = !s.fileLoaded && !TheApp().FailedPath().empty() && s.idle && !pip && !inGrid;  // its cell says so
    if (error_->visible && !errorWas) error_->OnShown();
    // The card's button must not keep the keyboard once the card is gone (the next file opened
    // from Explorer): Space would press it instead of pausing.
    if (!error_->visible && errorWas)
        if (Host* h = GetHost(); h && error_->IsAncestorOf(h->Focus())) h->SetFocus(nullptr, false);
    if (error_->visible) {
        const Rect v = video_->Inner(immersive);
        const Size sz = error_->Measure(std::min(440.0f, v.w - 32), v.h);
        error_->Arrange(v.Center(sz.w, sz.h));
    }

    // `idle`: not in the moment between two files of the queue.
    start_->visible = !HasLibrary() && !s.fileLoaded && s.idle && TheApp().OpeningSince() < 0 && !error_->visible && !pip;
    if (start_->visible) start_->Arrange(video_->Inner(immersive));

    // Bottom-right of the picture, above a floating bar and above the subtitle lines; top-right
    // when that would put them in the upper half of a small picture.
    // The floating bar's room stays reserved while it is hidden: the chips dropped 72 DIP in one
    // frame as it faded out.
    const Rect v = video_->Inner(immersive);
    const float lift = !card && (immersive || overlay) ? barSpace : 0.0f;
    const float bottom = v.Bottom() - lift - std::max(20.0f, SubtitleBand(v.h) + 12);
    auto place = [&](Widget* w, Size sz) {
        const float top = bottom - sz.h < v.y + v.h * 0.5f ? v.y + (immersive ? 64.0f : 20.0f) : bottom - sz.h;
        Rect at{v.Right() - 24 - sz.w, top, sz.w, sz.h};
        if (const Rect keep = bar_->rect.Inset(-12); card && at.Intersects(keep)) at.y = keep.y - sz.h >= v.y + 20 ? keep.y - sz.h : keep.Bottom();
        w->Arrange(at);
    };
    castCard_->visible = Cast::Get().On() && !pip && !error_->visible;
    if (castCard_->visible) {
        const Size sz = castCard_->Measure(std::min(420.0f, v.w - 32), v.h);
        // Beside the cover of a song, not on it.
        castCard_->Arrange(audioOnly ? Rect{musicArea.Right() - 24 - sz.w, musicArea.Bottom() - 24 - sz.h, sz.w, sz.h} : v.Center(sz.w, sz.h));
    }
    nextEpisode_->visible = nextEpisode_->Wanted() && s.fileLoaded && !pip && v.w > 400;
    if (nextEpisode_->visible) place(nextEpisode_, nextEpisode_->Measure(std::min(340.0f, v.w - 48), v.h));
    skipChapter_->visible = skipChapter_->Wanted() && !nextEpisode_->visible && !pip;
    if (skipChapter_->visible) place(skipChapter_, skipChapter_->Measure(v.w, 40));
    UpdateStats();
}

Rect PlayerView::ToastBand(float* top) const {
    if (top) *top = -1;
    // Not on the cover (VIS-13).
    if (const Rect slot = music_->visible ? MusicToastSlot() : Rect{}; !slot.Empty()) {
        if (top) *top = slot.y;
        return slot;
    }
    Rect a = video_->rect;
    // The toast, at most band.w - 32 wide and centred, keeps 16 DIP from an open popover.
    if (const Rect panel = PlayerPanelRect(); !panel.Empty() && panel.x - a.x >= 320) a.w = std::min(a.w, panel.x - a.x);
    return a;
}

void PlayerView::CoverPicture(bool cover) {
    covered_ = cover;
    picture_.Set(cover ? 0.0f : 1.0f);
    Invalidate();
}

void PlayerView::Paint(Painter& p) {
    const bool immersive = window_->IsFullscreen() || window_->UiHidden();
    // Black over the picture until it is up (CoverPicture), so mpv's first frames never pop in.
    // Dimmed while a TV plays: the still frame here is not what is going on.
    const float cover = music_->visible || VideoGrid::Get().Showing() ? 0.0f : std::max(1.0f - picture_.Get(), castCard_->visible ? 0.65f : 0.0f);
    if (immersive) {
        if (cover > 0) p.Fill(video_->Inner(true), P().videoBg.Fade(cover));
        return;
    }
    // Chrome around the video hole (never paint over the video itself).
    const Rect a = video_->rect;
    if (!bar_->Card()) {
        p.Fill({a.x, a.y, kVideoPad, a.h}, P().bgChrome);
        p.Fill({a.Right() - kVideoPad, a.y, kVideoPad, a.h}, P().bgChrome);
    }
    if (VideoGrid::Get().Showing()) return;
    if (!PS().fileLoaded) p.Fill(video_->Inner(false), start_->visible ? P().bgBase : P().videoBg);
    else if (cover > 0) p.Fill(video_->Inner(false), P().videoBg.Fade(cover));
}

// Fullscreen: the title (and the chapter) in a panel at the top that comes and goes with the
// control bar, under the same opacity, sliding the other way (uosc, IINA). Painted, not a widget,
// so clicks on it still reach the video. Returns the height it takes from the top.
float PlayerView::PaintTopInfo(Painter& p) {
    const PlayerState& s = PS();
    const float k = window_->ChromeOpacity();
    auto none = [this] {
        topInfo_ = {};
        video_->tooltip.clear();  // the panel went with the chrome: so does its tooltip
        return 0.0f;
    };
    if (!window_->IsFullscreen() || window_->PictureInPicture() || !s.fileLoaded || !bar_->visible || k <= 0.01f)
        return none();
    const QueueItem* item = TheApp().queue().CurrentItem();
    const std::wstring& tagTitle = CurrentTags().title;
    std::wstring title = !tagTitle.empty() ? tagTitle : item ? FileNameOf(item->path) : std::wstring();
    // Untagged, mpv's media-title is the file name: shown without its extension, as the title
    // bar and the queue show it (VF-06).
    if (item && (item->path.find(L"://") == std::wstring::npos || torrent::IsStreamUrl(item->path)) &&
        _wcsicmp(title.c_str(), FileNameOf(item->path).c_str()) == 0) {
        const size_t dot = title.find_last_of(L'.');
        if (dot != std::wstring::npos && dot > 0) title.resize(dot);
    }
    if (title.empty()) return none();
    std::wstring chapter;
    if (s.chapter >= 0 && s.chapter < static_cast<int64_t>(s.chapters.size()))
        chapter = s.chapters[static_cast<size_t>(s.chapter)].title;
    const float side = 20, space = 10, h = 40;
    // Over the picture beside the fullscreen side panel, like the bar (VF-02).
    const float left = side_->visible ? side_->rect.Right() : rect.x;
    const float widest = std::min(rect.Right() - left - 32, std::max(bar_->rect.w, bar_->Card() ? 760.0f : 480.0f));
    const float cw = chapter.empty() ? 0.0f : gfx::Text::Get().Measure(chapter, TextStyle::Body).width + 2;
    const float sep = chapter.empty() ? 0.0f : space * 2 + 1;
    const float chapterW = std::min(cw, std::floor((widest - 2 * side - sep) * 0.4f));
    const float titleNatural = gfx::Text::Get().Measure(title, TextStyle::BodyStrong).width + 2;
    const float titleW = std::min(titleNatural, widest - 2 * side - sep - chapterW);
    const float w = std::round(titleW + sep + chapterW + 2 * side);
    const Rect r{std::round((left + rect.Right()) / 2 - w / 2), rect.y + kFloatMargin - (1 - k) * 10, w, h};
    if (bar_->Card() && r.Intersects(bar_->rect.Inset(-8))) return none();  // the card was dragged up here
    topInfo_ = r;
    if (titleNatural <= titleW + 0.5f && cw <= chapterW + 0.5f) topTip_.clear();
    else if (!TipIs(topTip_, title, chapter)) topTip_ = chapter.empty() ? title : title + L"\n" + chapter;
    p.PushOpacity(k);
    p.Shadow(r, 14, 18, 6, 0.40f);
    p.Fill(r, P().bgChrome, 14);
    p.Stroke(r, P().line, 14);
    p.Text(title, {r.x + side, r.y, titleW, h}, TextStyle::BodyStrong, P().textPrimary);
    if (!chapter.empty()) {
        const float x = r.x + side + titleW + space;
        p.Fill({x, r.y + 12, 1, h - 24}, P().lineStrong);
        p.Text(chapter, {x + 1 + space, r.y, chapterW, h}, TextStyle::Body, P().textSecondary);
    }
    p.PopOpacity();
    return kFloatMargin + h;
}

void PlayerView::PaintOver(Painter& p) {
    const PlayerState& s = PS();
    const bool immersive = window_->IsFullscreen() || window_->UiHidden();
    const Rect video = video_->Inner(immersive);
    const bool pip = window_->PictureInPicture();
    VideoGrid::Get().Paint(p, immersive ? window_->ChromeOpacity() : 1.0f);
    // The colorist's guides, the view's label and the picker, under the player's own overlays.
    if (!pip && s.hasVideo && !music_->visible)
        Colorist::Get().PaintOver(p, VideoRect(), GetHost() ? GetHost()->Scale() : 1.0f, window_->ChromeOpacity() > 0.5f);
    if (!pip) {
        stats_->Paint(p, video);
        colorReport_->Paint(p, video, stats_->Box(video));
    }

    const float info = PaintTopInfo(p);
    if (video_->Holding()) {
        const Rect badge{std::round(video.Cx() - 36), video.y + 20 + info, 72, 32};
        p.Fill(badge, P().bgMenu.Fade(0.9f), 16);
        p.Icon("speed", {badge.x + 10, badge.y + 6, 20, 20}, P().textPrimary);
        p.Text(L"2×", {badge.x + 34, badge.y, badge.w - 40, badge.h}, TextStyle::BodyStrong, P().textPrimary);
    }

    // Settings > Interface: a thin progress line along the bottom while the floating bar is hidden.
    std::string thin = TheApp().config().GetString("interface.thinProgress");
    if (thin.empty()) thin = "fullscreen";
    const bool overlay = window_->BarOverlays() && s.hasVideo;
    const float hidden = 1.0f - window_->ChromeOpacity();
    thinShown_ = s.fileLoaded && s.duration > 0 && s.hasVideo && !pip && hidden > 0.01f &&
                 (thin == "always" ? immersive || overlay : thin == "fullscreen" && window_->IsFullscreen());
    if (thinShown_) {
        const float scale = GetHost() ? GetHost()->Scale() : 1.0f;
        thinW_ = video.w * scale;
        const double k = std::clamp(s.position / s.duration, 0.0, 1.0);
        thinPx_ = static_cast<int>(thinW_ * k);
        const Rect track{video.x, video.Bottom() - 3, video.w, 3};
        p.Fill(track, P().bgDeep.Fade(0.55f * hidden));
        p.Fill({track.x, track.y, static_cast<float>(thinPx_) / scale, track.h}, P().accent.Fade(0.9f * hidden));
    }

    const bool buffering =
        s.buffering || (s.fileLoaded && s.bufferPercent > 0 && s.bufferPercent < 100 && s.paused && !s.eof);
    // A torrent also says how its peers are doing, and while it waits for its first data, which
    // can take a while: after the delay of the loading line, so a quick open shows nothing.
    const double opening = TheApp().OpeningSince();
    const bool starting = opening >= 0 && ui::AnimFloat::Now() - opening >= App::kLoadingLineMs;
    const QueueItem* current = TheApp().queue().CurrentItem();
    const std::wstring peers =
        (buffering || starting) && current ? torrents::StatusLine(current->path, s.duration) : std::wstring();
    if (buffering || !peers.empty()) {
        const Rect v = video_->Inner(window_->IsFullscreen() || window_->UiHidden());
        std::wstring text = buffering ? Fmt(Tr(L"Buffering {0}%"), static_cast<long long>(s.bufferPercent)) : peers;
        const std::wstring detail = buffering ? peers : std::wstring();
        float w = gfx::Text::Get().Measure(text, TextStyle::Body).width;
        if (!detail.empty()) w = std::max(w, gfx::Text::Get().Measure(detail, TextStyle::Small).width);
        const Rect box = v.Center(std::min(w + 32, v.w - 16), detail.empty() ? 36.0f : 56.0f);
        p.Fill(box, P().bgMenu.Fade(0.92f), 6);
        if (detail.empty()) {
            p.Text(text, box, TextStyle::Body, P().textPrimary, HAlign::Center);
        } else {
            p.Text(text, {box.x, box.y + 8, box.w, 20}, TextStyle::Body, P().textPrimary, HAlign::Center);
            p.Text(detail, {box.x, box.y + 30, box.w, 18}, TextStyle::Small, P().textSecondary, HAlign::Center);
        }
        if (!peers.empty() && !torrentTimer_)
            torrentTimer_ = window_->StartTimer(500, [this] {
                torrentTimer_ = 0;
                Invalidate();
            });
    }
}

// --- MiniPlayer -------------------------------------------------------------------

namespace {

constexpr float kMiniW = 280;
constexpr float kMiniVideoH = 148;
// Below this window size the full card would cover a third of the library.
constexpr float kMiniCompactW = 1000, kMiniCompactH = 560;
constexpr float kMiniCompactCardW = 320, kMiniCompactCardH = 72;

// Runs `action` and names its key; Next dims like the control bar's while it has nothing to play.
class MiniOverlayButton : public IconButton {
public:
    MiniOverlayButton(const char* icon, const wchar_t* tip, Action action, int box, int isz)
        : IconButton(icon, Tr(tip), box, isz), tip_(tip), action_(action) {
        round = true;
        onClick = [action] { Run(action); };
        tooltip = WithKey(Tr(tip), action);
    }
    void Paint(Painter& p) override {
        if (action_ == Action::Next) enabled = Enabled(Action::Next);
        tooltip = WithKey(Tr(action_ == Action::PlayPause && !PS().paused ? L"Pause" : tip_), action_);
        IconButton::Paint(p);
    }

private:
    const wchar_t* tip_;
    Action action_;
};

// The buttons over the picture stay in the Tab order and the UIA tree; they are drawn only while
// the card is hovered or one of them has keyboard focus (MiniPlayer::OverlayShown).
class MiniOverlay : public Widget {
public:
    std::function<float()> shown;
    void PaintChildren(Painter& p) override {
        const float k = shown();
        if (k <= 0.01f) return;
        p.PushOpacity(k);
        Widget::PaintChildren(p);
        p.PopOpacity();
    }
};

}  // namespace

MiniPlayer::MiniPlayer(MainWindow*) {
    interactive = true;
    width = Length::Auto();
    height = Length::Auto();
    dir = Dir::None;
    onClick = [] { TheApp().ShowPlayer(true); };

    auto* overlay = Add<MiniOverlay>();
    overlay->shown = [this] { return OverlayShown(); };
    overlay_ = overlay;
    overlay_->dir = Dir::None;
    auto* close = overlay_->Add<MiniOverlayButton>("stop", L"Stop", Action::Stop, 28, 18);
    close->id = "close";
    // An upward chevron, as Spotify's and YouTube's mini players expand: "open" read as a new window.
    auto* expand = overlay_->Add<MiniOverlayButton>("chevron_up", L"Open player", Action::None, 28, 18);
    expand->id = "expand";
    expand->onClick = [] { TheApp().ShowPlayer(true); };
    auto* prev = overlay_->Add<MiniOverlayButton>("previous", L"Previous", Action::Previous, 36, 24);
    prev->id = "prev";
    auto* play = overlay_->Add<MiniOverlayButton>("play", L"Play", Action::PlayPause, 40, 28);
    play->id = "play";
    next_ = overlay_->Add<MiniOverlayButton>("next", L"Next", Action::Next, 36, 24);
    next_->id = "next";
    class QueueButton : public IconButton {
    public:
        QueueButton() : IconButton("list", Tr(L"Queue"), 28, 20) {}
        void Paint(Painter& p) override {
            active = PlayerPanelOpen(PanelKind::Queue);
            tooltip = WithKey(Tr(L"Queue"), Action::TogglePlaylist);
            IconButton::Paint(p);
        }
    };
    auto* queue = Add<QueueButton>();
    queue->id = "queue";
    queue->onClick = [this] { TogglePlayerPanel(PanelKind::Queue, rect); };
    // A song's lyrics are one click away from the library too: the player opens on them.
    auto* lyrics = Add<IconButton>("subtitle-2", Tr(L"Lyrics"), 28, 20);
    lyrics->id = "lyrics";
    lyrics->onClick = [] {
        TheApp().ShowPlayer(true);
        ShowMusicLyrics();
    };
    auto* seek = Add<SeekBar>();
    seek->compact = true;
    seek->id = "seek";

    playerConn_ = Connect(TheApp().playerChanged, [this](unsigned m) {
        if (m & (kChangeState | kChangeFile | kChangeMeta)) {
            for (auto& c : overlay_->Children())
                if (c->id == "play") static_cast<IconButton*>(c.get())->icon = PS().paused ? "play" : "pause";
            Invalidate();
        } else if ((m & kChangeTime) && next_->visible && next_->enabled != Enabled(Action::Next)) {
            // The folder search for the next episode ends after the file loads. Set here as in Paint:
            // hidden, the card never paints, and every time tick repainted the window.
            next_->enabled = Enabled(Action::Next);
            next_->Invalidate();
        }
    });
    queueConn_ = Connect(TheApp().queue().changed, [this] { next_->Invalidate(); });
    imagesConn_ = Connect(TheApp().images().ready, [this] { Invalidate(); });
}

MiniPlayer::~MiniPlayer() = default;

void MiniPlayer::Describe(A11y& a) {
    a.name = Tr(L"Mini player");
}

Size MiniPlayer::MeasureContent(float availW, float availH) {
    compact_ = availW < kMiniCompactW || availH < kMiniCompactH;
    return compact_ ? Size{kMiniCompactCardW, kMiniCompactCardH} : Size{kMiniW, kMiniVideoH + 16 + 60};
}

Rect MiniPlayer::VideoBox() const {
    if (compact_) return {rect.x + 8, rect.y + 8, 100, rect.h - 16};  // 16:9 at 56 DIP
    return {rect.x + 8, rect.y + 8, rect.w - 16, kMiniVideoH};
}

Rect MiniPlayer::VideoRect() const {
    if (!visible || !TheApp().player().State().hasVideo) return {};
    return VideoBox();
}

void MiniPlayer::OnLayout() {
    const Rect v = VideoBox();
    if (compact_) {
        // Play/pause stays visible on the card (not over the picture); the rest is one click away
        // in the player.
        overlay_->Arrange(rect);
        overlay_->visible = true;
        for (auto& c : overlay_->Children()) {
            c->visible = c->id == "play";
            if (c->visible) {
                const Size s = c->Measure(100, 100);
                c->Arrange({rect.Right() - 12 - s.w, rect.Cy() - s.h / 2, s.w, s.h});
            }
        }
        for (auto& c : Children()) {
            if (c->id == "queue" || c->id == "lyrics") c->visible = false;
            if (c->id == "seek") c->Arrange({v.Right() + 10, rect.Bottom() - 24, rect.Right() - 60 - v.Right() - 10, 24});
        }
        return;
    }
    overlay_->Arrange(v);
    overlay_->visible = true;
    for (auto& c : overlay_->Children()) {
        c->visible = true;
        const Size s = c->Measure(100, 100);
        if (c->id == "close") c->Arrange({v.x + 6, v.y + 6, s.w, s.h});
        else if (c->id == "expand") c->Arrange({v.Right() - 6 - s.w, v.y + 6, s.w, s.h});
        else if (c->id == "prev") c->Arrange({v.Cx() - 20 - 36 - 8, v.Cy() - 18, s.w, s.h});
        else if (c->id == "play") c->Arrange({v.Cx() - 20, v.Cy() - 20, s.w, s.h});
        else if (c->id == "next") c->Arrange({v.Cx() + 20 + 8, v.Cy() - 18, s.w, s.h});
    }
    for (auto& c : Children()) {
        // 24 DIP tall for the pointer (WCAG 2.5.8); the thin track stays where it was.
        if (c->id == "seek") c->Arrange({rect.x + 8, v.Bottom() - 2, rect.w - 16, 24});
        if (c->id == "queue") {
            c->visible = true;
            c->Arrange({rect.Right() - 8 - 28, rect.Bottom() - 8 - 28, 28, 28});
        }
        if (c->id == "lyrics") {
            c->visible = !PS().hasVideo;
            static_cast<IconButton*>(c.get())->tooltip = Tr(L"Lyrics");
            c->Arrange({rect.Right() - 8 - 28 - 4 - 28, rect.Bottom() - 8 - 28, 28, 28});
        }
    }
}

float MiniPlayer::OverlayShown() const {
    if (compact_) return 1;
    // A button under the pointer (it can come straight onto one) or reached with Tab shows them all.
    const Host* h = GetHost();
    const bool onButton = h && (overlay_->IsAncestorOf(h->Hot()) || (h->FocusVisible() && overlay_->IsAncestorOf(h->Focus())));
    return onButton ? 1.0f : hover_.Get();
}

void MiniPlayer::DebugInfo(std::string& out) const {
    if (!compact_ && OverlayShown() > 0.01f) out += " overlay";
}

void MiniPlayer::OnMouseEnter() {
    hover_.To(1, 120);
    InvalidateLayout();
}

void MiniPlayer::OnMouseLeave() {
    Host* h = GetHost();
    // Leaving onto one of our own buttons keeps the overlay.
    if (h && h->Hot() && IsAncestorOf(h->Hot())) return;
    hover_.To(0, 160);
    InvalidateLayout();
}

void MiniPlayer::Paint(Painter& p) {
    const PlayerState& s = PS();
    const Rect v = VideoBox();
    const float k = compact_ ? 0.0f : OverlayShown();
    p.Shadow(rect, kRadiusPopup, 18, 8);
    p.Fill(rect, P().bgMenu, kRadiusPopup);
    p.Stroke(rect, P().line, kRadiusPopup);
    if (s.hasVideo) {
        p.Fill(v, P().videoBg, 4);
        // mpv's window sits under the whole UI layer at VideoRect(), and the library page
        // below us paints there too: clear the area to transparent so the video shows through.
        if (s.fileLoaded) {
            p.Ctx()->PushAxisAlignedClip(v.D2D(), D2D1_ANTIALIAS_MODE_ALIASED);
            p.Ctx()->Clear(D2D1::ColorF(0, 0, 0, 0));
            p.Ctx()->PopAxisAlignedClip();
        }
    } else {
        const QueueItem* cur = TheApp().queue().CurrentItem();
        const std::wstring path = cur ? cur->path : s.path;
        ID2D1Bitmap* bmp = nullptr;
        const int px = GetHost() ? static_cast<int>(std::ceil(v.w * GetHost()->Scale())) : 0;
        if (!path.empty() && GetHost()) bmp = TheApp().images().Get(path, px);
        p.Fill(v, P().bgCard, 4);
        const float appear = TheApp().images().Appear(path, px);
        if (bmp) {
            // Square cover centered over a dimmed, cropped copy of itself.
            p.Image(bmp, v, 4, true, 0.35f * appear);
            p.Image(bmp, {std::round(v.Cx() - v.h / 2), v.y, v.h, v.h}, 0, true, appear);
            p.ImageOutline(v, 4, appear);
        } else if (!TheApp().images().Loading(path, px) && !compact_) {
            // No artwork: the stand-in record of the music view and the library, where a cover goes.
            p.PushOpacity(appear);
            PaintStandInArt(p, {std::round(v.Cx() - v.h / 2), v.y, v.h, v.h}, 0, ArtSeed(path),
                            {P().bgCard, P().textPrimary, P().textTertiary});
            p.PopOpacity();
        } else if (!TheApp().images().Loading(path, px)) {
            p.Icon("music", v.Center(24, 24), P().textTertiary.Fade(appear));  // the one-row card: too small for it
        }
    }
    const QueueItem* item = TheApp().queue().CurrentItem();
    const PlayingTags& tags = CurrentTags();
    // An episode as the window names it ("Show — S01E02"): a container's title tag rarely says which.
    const std::wstring episode = item && s.hasVideo ? episodes::Title(item->path) : L"";
    const std::wstring name = !episode.empty() ? episode : item ? (tags.title.empty() ? FileNameOf(item->path) : tags.title) : L"";
    // A cut title stays readable in the card's tooltip.
    const float titleW = compact_ ? std::max(0.0f, rect.Right() - 60 - v.Right() - 12) : rect.w - 24;
    tooltip = gfx::Text::Get().Measure(name, TextStyle::Body).width > titleW ? name : std::wstring();
    if (compact_) {
        // Title and folder/artist between the thumbnail and the play button; seek bar below.
        const float x = v.Right() + 12, w = std::max(0.0f, rect.Right() - 60 - x);
        p.Text(name, {x, rect.y + 10, w, 20}, TextStyle::Body, P().textPrimary);
        std::wstring sub = tags.artist;
        if (sub.empty() && item) {
            const size_t slash = item->path.find_last_of(L"\\/");
            if (slash != std::wstring::npos && item->path.find(L"://") == std::wstring::npos)
                sub = FileNameOf(item->path.substr(0, slash));
        }
        p.Text(sub, {x, rect.y + 30, w, 18}, TextStyle::Small, P().textTertiary);
        return;
    }
    p.Text(name, {rect.x + 12, v.Bottom() + 18, rect.w - 24, 20}, TextStyle::Body, P().textPrimary);
    std::wstring folder;
    if (item) {
        const size_t slash = item->path.find_last_of(L"\\/");
        if (slash != std::wstring::npos && item->path.find(L"://") == std::wstring::npos)
            folder = FileNameOf(item->path.substr(0, slash));
    }
    if (!tags.artist.empty()) folder = tags.artist;
    p.Icon(tags.artist.empty() ? "folder" : "artist", {rect.x + 10, rect.Bottom() - 32, 20, 20}, P().textTertiary);
    p.Text(folder, {rect.x + 36, rect.Bottom() - 34, rect.w - (s.hasVideo ? 84.0f : 116.0f), 24}, TextStyle::Small, P().textTertiary);
    // Hover scrim over the video (DComp draws it above mpv's window); the
    // overlay buttons are children, so they paint on top of it. They get solid backings of
    // their own: through the scrim alone, light cover art (its title text) reads through the icons.
    if (k > 0.01f) {
        p.Fill(v, Color::Hex(0x000000, 0.72f * k), 4);
        const Color back = P().bgPanel.Fade(0.92f * k), edge = P().line.Fade(k);
        const Rect pill{v.Cx() - 20 - 36 - 8 - 6, v.Cy() - 26, 6 + 36 + 8 + 40 + 8 + 36 + 6, 52};
        p.Fill(pill, back, 26);
        p.Stroke(pill, edge, 26);
        for (const Rect& r : {Rect{v.x + 6, v.y + 6, 28, 28}, Rect{v.Right() - 34, v.y + 6, 28, 28}}) {
            p.Fill(r, back, 14);
            p.Stroke(r, edge, 14);
        }
    }
}

}  // namespace app
