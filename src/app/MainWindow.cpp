#include "app/MainWindow.h"
#include "app/LibraryView.h"

#include "Player.h"
#include "Trace.h"
#include "app/Actions.h"
#include "app/I18n.h"
#include "app/App.h"
#include "app/Desktop.h"
#include "app/Shell.h"
#include "app/Torrents.h"
#include "app/player/ControlBar.h"
#include "app/player/LiveState.h"
#include "app/library/LibraryCommon.h"
#include "app/player/PlayerView.h"
#include "app/player/ScreenColor.h"
#include "app/player/SeekPreview.h"
#include "app/player/VideoGrid.h"
#include "core/Log.h"
#include "library/MediaTypes.h"

#include <shlwapi.h>
#include <windowsx.h>

#include <cmath>
#include <thread>

namespace app {

using namespace ui;

namespace {

constexpr wchar_t kVideoClass[] = L"MoonbowVideo";
constexpr UINT WM_APP_CLOSED = WM_APP + 71;
constexpr UINT kChromeHideMs = 2200;

// Lays out the library layer, the player and the floating mini player.
class ShellBody : public Widget {
public:
    ShellBody(Widget* library, NavSidebar* nav, PlayerView* player, MiniPlayer* mini)
        : library_(library), nav_(nav), player_(player), mini_(mini) {
        dir = Dir::None;
        width = Length::Grow();
        height = Length::Grow();
    }
    void OnLayout() override {
        const bool playerShown = TheApp().PlayerShown();
        // Waiting for the opened file's first frame: the library stays, the player is laid out
        // unseen (mpv's window and the cover get their size), no mini player in between.
        const bool pending = TheApp().PlayerPending();
        library_->visible = !playerShown;
        player_->visible = playerShown;
        const PlayerState& s = TheApp().player().State();
        mini_->visible = !playerShown && !pending && s.fileLoaded;
        // The mini player goes first: the library's scroll views keep their last rows reachable above it.
        Rect card;
        if (!playerShown) nav_->FitWindow(rect.w);
        if (mini_->visible) {
            const Size m = mini_->Measure(rect.w, rect.h);
            card = {rect.Right() - m.w - 24, rect.Bottom() - m.h - 24, m.w, m.h};
            // A narrow window: a strip along the bottom of the page, from the sidebar to the right
            // edge. As a card in the corner it covered the right half of three list rows there,
            // their length included; a strip is the list's bottom edge and covers no row halfway.
            if (mini_->Compact() && rect.w < 1000) {
                const float left = rect.x + (nav_->Collapsed() ? 56.0f : 200.0f) + 16;
                card = {left, rect.Bottom() - m.h - 16, rect.Right() - 16 - left, m.h};
            }
        }
        if (Host* h = GetHost()) h->floatingCard = card;
        if (playerShown || pending) player_->Arrange(rect);
        if (!playerShown) library_->Arrange(rect);
        if (mini_->visible) mini_->Arrange(card);
    }

private:
    Widget* library_;
    NavSidebar* nav_;
    PlayerView* player_;
    MiniPlayer* mini_;
};

class ShellRoot : public Widget {
public:
    explicit ShellRoot(MainWindow* w) : window_(w) {
        dir = Dir::Column;
        width = Length::Grow();
        height = Length::Grow();
    }
    void OnLayout() override {
        // The title bar hides in fullscreen and hide-UI mode.
        Widget* title = Children()[0].get();
        title->visible = !window_->IsFullscreen() && !window_->UiHidden() &&
                         (TheApp().config().GetBool("interface.decorations") || !TheApp().PlayerShown());
        Widget::OnLayout();
    }

private:
    MainWindow* window_;
};

}  // namespace

MainWindow::MainWindow() = default;

MainWindow::~MainWindow() {
    if (chromeTimer_) CancelTimer(chromeTimer_);
}

bool MainWindow::Create() {
    HostOptions o;
    o.title = kMainWindowTitle;
    o.width = 1280;
    o.height = 780;
    o.minWidth = 720;
    o.minHeight = 440;
    o.mainWindow = true;
    if (!Host::Create(o)) return false;
    if (g_instanceGroup) SetPropW(Hwnd(), kInstanceGroupProp, reinterpret_cast<HANDLE>(g_instanceGroup));

    static bool registered = [] {
        WNDCLASSEXW vc{sizeof(vc)};
        vc.lpfnWndProc = DefWindowProcW;
        vc.hInstance = GetModuleHandleW(nullptr);
        vc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        vc.lpszClassName = kVideoClass;
        return RegisterClassExW(&vc) != 0;
    }();
    if (!registered) return false;
    // Disabled, so mouse input over the video reaches this window's widgets.
    video_ = CreateWindowExW(WS_EX_NOPARENTNOTIFY, kVideoClass, L"",
                             WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_DISABLED, 0, 0, 1, 1, Hwnd(), nullptr,
                             GetModuleHandleW(nullptr), nullptr);
    if (!video_) return false;

    BuildUi();
    // Over video toasts sit at the top. In the library they sit at the bottom, like a snackbar:
    // at the top they covered the page's header rows (tabs, "Shuffle", an album's title).
    // In fullscreen they go below the top info panel while it shows (PlayerView::PaintTopInfo).
    toastTop = [this](float h) {
        if (!TheApp().PlayerShown()) {
            float bottom = ClientSize().h - 24;
            // Above the mini player when a centred toast (at most 600 DIP wide) could reach it.
            if (mini_ && mini_->visible && mini_->rect.x < (ClientSize().w + 600) / 2) bottom = mini_->rect.y - 12;
            return bottom - h;
        }
        float top = -1;
        player_->ToastBand(&top);  // the music view puts it under the cover
        if (top >= 0) return top;
        // Under the control bar's card when it stands up there.
        if (const ControlBar* bar = player_->Bar(); bar->Card() && bar->visible && bar->rect.y < 56 + h + 12) return bar->rect.Bottom() + 12;
        return IsFullscreen() && ChromeOpacity() > 0.5f ? 72.0f : 56.0f;
    };
    toastBand = [this] { return TheApp().PlayerShown() ? player_->ToastBand() : Rect{0, 0, ClientSize().w, 0}; };

    onKey = [this](const KeyEvent& e) {
        // The Menu key (Shift+F10) where the focus has no menu of its own: the video's, as a right
        // click in its middle would open it.
        if (e.key == VK_APPS && TheApp().PlayerShown()) {
            const Rect v = player_->VideoRect();
            for (Widget* w = Root()->HitTest(v.Cx(), v.Cy()); w; w = w->Parent())
                if (w->onContextMenu) {
                    w->onContextMenu({v.Cx(), v.Cy(), MouseButton::Right, e.mods});
                    return true;
                }
        }
        const bool arrow = e.key == VK_UP || e.key == VK_DOWN || e.key == VK_LEFT || e.key == VK_RIGHT;
        // A DVD or Blu-ray menu is up: the arrows move between its buttons, Enter presses one,
        // Backspace goes back a menu (mpv's discnav).
        if (TheApp().PlayerShown() && LiveState::Get().V().discMenu && !e.mods.ctrl && !e.mods.alt && !e.mods.shift &&
            !Focus()) {
            const char* nav = e.key == VK_UP      ? "up"
                              : e.key == VK_DOWN  ? "down"
                              : e.key == VK_LEFT  ? "left"
                              : e.key == VK_RIGHT ? "right"
                              : e.key == VK_RETURN ? "select"
                              : e.key == VK_BACK  ? "prev"
                                                  : nullptr;
            if (nav) {
                TheApp().player().Command({"discnav", nav});
                return true;
            }
        }
        if (arrow && !TheApp().PlayerShown() && !Focus() && !e.mods.ctrl && !e.mods.alt && library_ && library_->View())
            if (Widget* first = library_->View()->InitialFocus()) {
                SetFocus(first, true);
                if (first->OnKeyDown(e)) {
                    RequestRender();
                    return true;
                }
            }
        const Action a = ActionForKey(e);
        if (a == Action::None) return false;
        // Esc and F leave Picture in Picture first.
        if (pip_ && (a == Action::ExitFullscreen || a == Action::Fullscreen)) {
            SetPictureInPicture(false);
            if (a == Action::Fullscreen) Run(a);
            return true;
        }
        // Esc leaves fullscreen / hide-UI first, then the grid; in the windowed player it returns to the library.
        if (a == Action::ExitFullscreen && !IsFullscreen() && !UiHidden()) {
            if (!TheApp().PlayerShown()) return false;
            if (VideoGrid::Get().Showing()) {
                VideoGrid::Get().Set(false);
                return true;
            }
            TheApp().ShowPlayer(false);
            return true;
        }
        Run(a);
        PokeChrome();
        return true;
    };
    // Dropped while the queue is open (the drop lands on or beside it): added to the queue, as in
    // PotPlayer and VLC. One folder opens as a library page to sort and pick from; anything else
    // plays and replaces the queue.
    onDropFiles = [](std::vector<std::wstring> files) {
        if (PlayerPanelOpen(PanelKind::Queue)) {
            TheApp().Enqueue(files);
        } else if (files.size() == 1 && PathIsDirectoryW(files[0].c_str()) && library::DiscEntry(files[0]).empty()) {
            lib::ShowFolderInLibrary(files[0]);
        } else {
            TheApp().Open(files);
        }
    };
    dropHint = Tr(L"Drop to play");
    langConn_ = Connect(TheApp().languageChanged, [this] { dropHint = Tr(L"Drop to play"); });
    onCloseRequest = [this] {
        // A second close (Quit from the tray, "when finished: close") would start a second
        // shutdown of the same mpv.
        if (TheApp().Quitting()) return false;
        TheApp().BeginQuit();
        Trace("close: requested");
        // mpv's video window is a child of ours, owned by an mpv thread, so
        // shut mpv down off the UI thread while this thread keeps pumping.
        ShowWindow(Hwnd(), SW_HIDE);
        Trace("close: window hidden");
        HWND hwnd = Hwnd();
        std::thread([hwnd] {
            VideoGrid::Get().WaitClosed();  // before libmpv's owner goes
            TheApp().player().Shutdown();
            torrents::Shutdown();  // after mpv: its streams are closed
            PostMessageW(hwnd, WM_APP_CLOSED, 0, 0);
        }).detach();
        return false;
    };
    onDestroyed = [this] {
        for (int id = 101; id <= 105; ++id) UnregisterHotKey(Hwnd(), id);
        RemovePropW(Hwnd(), kInstanceGroupProp);
        TheApp().OnMainDestroyed();
    };
    return true;
}

void MainWindow::SyncGlobalHotkeys() {
    if (!Hwnd()) return;
    for (int id = 101; id <= 105; ++id) UnregisterHotKey(Hwnd(), id);
    if (Host::Automation() || !TheApp().config().GetBool("controls.globalHotkeys")) return;
    const UINT mods = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
    RegisterHotKey(Hwnd(), 101, mods, VK_SPACE);
    RegisterHotKey(Hwnd(), 102, mods, VK_RIGHT);
    RegisterHotKey(Hwnd(), 103, mods, VK_LEFT);
    RegisterHotKey(Hwnd(), 104, mods, VK_UP);
    RegisterHotKey(Hwnd(), 105, mods, VK_DOWN);
}

void MainWindow::BuildUi() {
    auto root = std::make_unique<ShellRoot>(this);
    titleBar_ = root->Add<TitleBar>(this);

    auto library = std::make_unique<Widget>();
    library->dir = Dir::Row;
    library->width = Length::Grow();
    library->height = Length::Grow();
    sidebar_ = library->Add<NavSidebar>();
    library_ = library->Add<LibraryPane>(false);
    libraryLayer_ = library.get();

    auto player = std::make_unique<PlayerView>(this);
    player_ = player.get();
    auto mini = std::make_unique<MiniPlayer>(this);
    mini_ = mini.get();

    auto* body = root->Add<ShellBody>(libraryLayer_, sidebar_, player_, mini_);
    body->AddChild(std::move(library));
    body->AddChild(std::move(player));
    body->AddChild(std::move(mini));
    SetRoot(std::move(root));
}

bool MainWindow::Immersive() const {
    return IsFullscreen() || uiHidden_ || pip_;
}

bool MainWindow::BarOverlays() const {
    if (Immersive()) return true;
    App& app = TheApp();
    return app.PlayerShown() && app.player().State().fileLoaded && app.player().State().hasVideo &&
           (app.config().GetString("interface.autoHide") == "always" || app.config().GetString("interface.barStyle") == "card");
}

// The card's blurred glass lies over mpv's window and under our own layer, so it moves and fades
// with the card from here (gfx/Glass).
void MainWindow::PlaceGlass(bool video) {
    ControlBar* bar = player_ ? player_->Bar() : nullptr;
    gfx::Glass::Look look;
    float radius = 0;
    if (!video || pip_ || !bar || !TheApp().PlayerShown() || !bar->CardGlass(&look, &radius)) {
        if (glass_) glass_->Hide();
        return;
    }
    if (!glass_) glass_ = gfx::Glass::Create(Hwnd());
    const float s = Scale();
    const Rect& r = bar->rect;
    const RECT at{std::lround(r.x * s), std::lround(r.y * s), std::lround(r.Right() * s), std::lround(r.Bottom() * s)};
    if (!glass_ || !glass_->Show(at, radius, bar->opacity, look)) {
        glass_.reset();
        bar->GlassFailed();
    }
}

void MainWindow::SetPictureInPicture(bool on) {
    if (on == pip_) return;
    HWND hwnd = Hwnd();
    if (on) {
        if (!TheApp().player().State().fileLoaded) return;
        if (!TheApp().PlayerShown()) TheApp().ShowPlayer(true);
        CloseAllPopups();
        // From fullscreen straight to the small window, not back to the windowed one first; leaving
        // PiP then restores the window as it was before fullscreen.
        if (IsFullscreen()) {
            pipRestore_ = PlacementBeforeFullscreen();
            LeaveFullscreenInPlace();
        } else {
            GetWindowPlacement(hwnd, &pipRestore_);
            TheApp().SaveWindowPlacement();  // the one to come back to: PiP's own is never saved
        }
        // Last PiP rect (physical pixels) if it is still on a monitor, else bottom-right.
        const float s = Scale();
        RECT r{};
        int x = 0, y = 0, w = 0, h = 0;
        const std::string saved = TheApp().UiValue("pip.rect");
        if (sscanf_s(saved.c_str(), "%d,%d,%d,%d", &x, &y, &w, &h) == 4 && w > 100 && h > 60) r = {x, y, x + w, y + h};
        MONITORINFO mi{sizeof(mi)};
        HMONITOR mon = r.right > r.left ? MonitorFromRect(&r, MONITOR_DEFAULTTONULL) : nullptr;
        if (!mon) {
            GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
            const LONG pw = static_cast<LONG>(480 * s), ph = static_cast<LONG>(270 * s), m = static_cast<LONG>(24 * s);
            r = {mi.rcWork.right - pw - m, mi.rcWork.bottom - ph - m, mi.rcWork.right - m, mi.rcWork.bottom - m};
            const SIZE band = FrameBand();  // invisible, around the 16:9 client area
            r.left -= band.cx;
            r.right += band.cx;
            r.bottom += band.cy;
        }
        pip_ = true;
        ChangeSizeAhead(ClientSizeFor(r), [&] {
            if (IsZoomed(hwnd) || IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
            SetWindowPos(hwnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_SHOWWINDOW | SWP_FRAMECHANGED);
        });
    } else {
        RECT r;
        if (GetWindowRect(hwnd, &r)) {
            char buf[64];
            sprintf_s(buf, "%ld,%ld,%ld,%ld", r.left, r.top, r.right - r.left, r.bottom - r.top);
            TheApp().SetUiValue("pip.rect", buf);
        }
        pip_ = false;
        // A maximized window's client area is the work area (WM_GETMINMAXINFO, WM_NCCALCSIZE).
        SIZE client = ClientSizeFor(pipRestore_.rcNormalPosition);
        MONITORINFO mi{sizeof(mi)};
        if (pipRestore_.showCmd == SW_SHOWMAXIMIZED && GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
            client = {mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top};
        ChangeSizeAhead(client, [&] {
            // Back to "Keep window above other windows" as it is set, not always off (App::ApplyWindowOptions).
            SetWindowPos(hwnd, TheApp().config().GetBool("interface.alwaysOnTop") ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0,
                         0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetWindowPlacement(hwnd, &pipRestore_);
        });
    }
    chrome_.Set(1);
    PokeChrome();
    RequestLayout();
}

namespace {

UINT ChromeHideDelay() {
    const double s = TheApp().config().GetDouble("interface.hideDelay");
    return static_cast<UINT>(std::clamp(s, 0.5, 10.0) * 1000);
}

bool ChromeAutoHides() {
    return TheApp().config().GetString("interface.autoHide") != "never";
}

// "Show controls in fullscreen" off: fullscreen is keyboard-only, the bar never comes up.
bool FullscreenWithoutControls(const MainWindow* w) {
    return w->IsFullscreen() && !TheApp().config().GetBool("interface.controlsInFullscreen");
}

}  // namespace

void MainWindow::WatchMinimized(bool minimized) {
    Player& p = TheApp().player();
    if (minimized && !minimizedPause_ && TheApp().config().GetBool("playback.pauseOnMinimize") && p.State().fileLoaded &&
        p.State().hasVideo && !p.State().paused && !p.State().eof && !p.Remoted()) {
        p.SetPause(true);
        minimizedPause_ = p.Touches();
    } else if (!minimized && minimizedPause_) {
        if (p.Touches() == *minimizedPause_ && p.State().fileLoaded) p.SetPause(false);  // nobody touched it meanwhile
        minimizedPause_.reset();
    }
    if (!minimized) {
        if (!minimizedTimer_) return;
        CancelTimer(minimizedTimer_);
        minimizedTimer_ = 0;
        Live().SetVideoOff(false);
        VideoGrid::Get().SetAsleep(false);
        return;
    }
    if (minimizedTimer_) return;
    minimizedAt_ = GetTickCount64();
    // Again every second: a recording, another window or the next file can change the answer.
    minimizedTimer_ = StartTimer(1000, [this] {
        bool otherWindow = false;  // the separate player windows (the scopes) and Settings
        for (const Host* h : Host::All())
            otherWindow |= h != this && h->Hwnd() && IsWindowVisible(h->Hwnd()) && !IsIconic(h->Hwnd());
        Live().SetVideoOff(GetTickCount64() - minimizedAt_ >= kVideoOffMs && !pip_ && !otherWindow);
        VideoGrid::Get().SetAsleep(GetTickCount64() - minimizedAt_ >= kVideoOffMs);
    }, true);
}

void MainWindow::SetVideoRect(const Rect& r) {
    videoRect_ = r;
    videoWanted_ = !r.Empty();
}

void MainWindow::HideVideo() {
    videoWanted_ = false;
}

void MainWindow::UpdateScreen() {
    CloseAllPopups();
    if (pip_ && !TheApp().PlayerShown()) SetPictureInPicture(false);
    if (!TheApp().PlayerShown() && uiHidden_) uiHidden_ = false;
    RequestLayout();
}

void MainWindow::SetUiHidden(bool hidden) {
    if (hidden == uiHidden_) return;
    if (hidden && !TheApp().PlayerShown()) return;
    uiHidden_ = hidden;
    chrome_.Set(1);
    PokeChrome();
    RequestLayout();
}

void MainWindow::PointerMoved(float x, float y) {
    const float dx = x - lastPointer_.x, dy = y - lastPointer_.y;
    const bool hidden = BarOverlays() && chrome_.Target() < 0.5f;
    if (hidden && dx * dx + dy * dy < 6 * 6) return;  // keep the anchor until a real move
    lastPointer_ = {x, y};
    PokeChrome();
}

void MainWindow::PokeChrome() {
    SetCursorHidden(false);
    if (!BarOverlays()) {
        if (chrome_.Target() != 1) chrome_.Set(1);
        return;
    }
    if (FullscreenWithoutControls(this)) {
        if (chrome_.Target() != 0) {
            chrome_.To(0, 140);
            RequestLayout();
        }
    } else if (chrome_.Target() < 1) {
        chrome_.To(1, 140);
        RequestLayout();
    }
    if (chromeTimer_) CancelTimer(chromeTimer_);
    if (!ChromeAutoHides()) return;
    chromeTimer_ = StartTimer(ChromeHideDelay(), [this] {
        chromeTimer_ = 0;
        if (!BarOverlays()) return;
        // Keep the controls while the pointer is on them or drags one (the seek bar held still above
        // the bar), the keyboard is on one of them, or a menu or panel is open (toasts don't count).
        Widget* hot = Pressed() ? Pressed() : Hot();
        const Widget* bar = player_ ? player_->Bar() : nullptr;
        const bool overBar = hot && bar && bar->IsAncestorOf(hot);
        const bool keyboardOnBar = FocusVisible() && bar && bar->IsAncestorOf(Focus());
        if (HasInteractivePopup() || overBar || keyboardOnBar || TheApp().player().State().paused) {
            PokeChrome();
            return;
        }
        chrome_.To(0, 320, ui::Ease::InOut);
        SetCursorHidden(MouseInside());
        RequestLayout();
    });
}

// Thumbnails that were queued for tiles no longer painted (scrolled away, page left) are
// dropped, so the visible ones don't wait behind them.
void MainWindow::OnFramePainted() {
    TheApp().CheckPlayerHold();  // before EndFrame: a song's cover is asked for while the player waits
    TheApp().images().EndFrame();
}

bool MainWindow::ContentReady() {
    return TheApp().FirstScreenReady();
}

bool MainWindow::ShowInFirstFrame() const {
    return TheApp().PlayerShown() && TheApp().FirstScreenReady();
}

// A big library takes a while to its first screen: meanwhile the title bar and the sidebar are
// there (and work), only the page fades in.
ui::Rect MainWindow::FadeRect() {
    const Size c = ClientSize();
    if (!library_ || library_->rect.w <= 0 || TheApp().OpensFileAtStart() || TheApp().PlayerShown() || Immersive())
        return {0, 0, c.w, c.h};
    return library_->rect;
}

UINT MainWindow::ContentCapMs() {
    return TheApp().OpensFileAtStart() ? 700 : 400;
}

void MainWindow::OnLayoutDone() {
    // Where should the video be this frame?
    Rect target{};
    const bool inPlayer = (TheApp().PlayerShown() || TheApp().PlayerPending()) && player_;
    VideoGrid& grid = VideoGrid::Get();
    grid.Arrange(inPlayer && !pip_ ? player_->PictureRect() : Rect{}, Scale());
    if (inPlayer)
        target = player_->VideoRect();
    else if (mini_ && mini_->visible)
        target = mini_->VideoRect();
    SetVideoRect(target);
    const bool show = videoWanted_ && TheApp().player().State().fileLoaded && TheApp().player().State().hasVideo;

    const float s = Scale();
    RECT r{static_cast<LONG>(std::lround(videoRect_.x * s)), static_cast<LONG>(std::lround(videoRect_.y * s)),
           static_cast<LONG>(std::lround(videoRect_.Right() * s)), static_cast<LONG>(std::lround(videoRect_.Bottom() * s))};
    if (!show) r = {0, 0, 0, 0};
    // A frame drawn ahead of a size change (Host::SwitchSizeAhead): mpv's window moves with the
    // size, its hole is painted where it will be.
    aheadVideo_ = r;
    if (DrawingAhead()) return;
    PlaceGlass(show || grid.Showing());
    if (memcmp(&r, &appliedVideo_, sizeof(RECT)) == 0) return grid.Place();
    appliedVideo_ = r;
    if (show) {
        SetWindowPos(video_, nullptr, r.left, r.top, std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top),
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOCOPYBITS);
    } else {
        ShowWindow(video_, SW_HIDE);
    }
    grid.Place();
}

// Opaque everywhere except the hole where mpv's video window shows through; no hole while the
// player waits for the first frame (the window is placed already, under the library).
void MainWindow::PaintBackground(Painter& p) {
    const Size client = ClientSize();
    const Color bg = P().bgBase;
    const float s = Scale();
    const RECT hole = VideoGrid::Get().Showing() ? VideoGrid::Get().Hole() : DrawingAhead() ? aheadVideo_ : appliedVideo_;
    if (hole.right <= hole.left || hole.bottom <= hole.top ||
        TheApp().PlayerPending()) {
        p.Fill({0, 0, client.w, client.h}, bg);
        // A file given at launch: the picture area is black from the first frame and the player's
        // chrome fades in around it (no light-to-black swing in the light theme).
        if (ContentAppear() < 1 && TheApp().PlayerShown() && player_) p.Fill(player_->PictureRect(), P().videoBg);
        return;
    }
    const float l = hole.left / s, t = hole.top / s, r = hole.right / s,
                b = hole.bottom / s;
    p.Fill({0, 0, client.w, t}, bg);
    p.Fill({0, b, client.w, client.h - b}, bg);
    p.Fill({0, t, l, b - t}, bg);
    p.Fill({r, t, client.w - r, b - t}, bg);
    // The picture fades in with the rest of the window's first content.
    if (const float k = ContentAppear(); k < 1) p.Fill({l, t, r - l, b - t}, P().videoBg.Fade(1 - k));
}

void MainWindow::PaintSkeleton(HDC dc) {
    RECT rc;
    GetClientRect(Hwnd(), &rc);
    auto fill = [dc](RECT r, Color c) {
        const uint32_t v = c.Rgb();
        HBRUSH b = CreateSolidBrush(RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF));
        FillRect(dc, &r, b);
        DeleteObject(b);
    };
    fill(rc, P().bgBase);
    if (!IsFullscreen()) {
        RECT title = rc;
        title.bottom = static_cast<LONG>(40 * Scale());
        fill(title, P().bgChrome);
    }
}

bool MainWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp, LRESULT* result) {
    if (TheApp().system().HandleMessage(msg, wp, lp, result)) return true;
    switch (msg) {
        case WM_APP_MPV_READY:
            TheApp().OnPlayerReady(wp != 0);
            *result = 0;
            return true;
        case WM_APP_MPV_WAKEUP:
            TheApp().OnPlayerEvents();
            *result = 0;
            return true;
        case kLibraryMessage:
            TheApp().OnLibraryScanned();
            *result = 0;
            return true;
        case kLibraryWatchMessage:
            if (!TheApp().library().Scanning()) TheApp().library().Rescan();
            *result = 0;
            return true;
        case kThumbnailsMessage:
            TheApp().OnThumbnails();
            *result = 0;
            return true;
        case kTorrentMessage:
            if (!TheApp().Quitting()) torrents::OnEngineChanged();
            *result = 0;
            return true;
        case kWorkerMessage:
            TheApp().OnWorkerDone();
            *result = 0;
            return true;
        case WM_APP_CLOSED:
            Trace("close: destroying the window");
            glass_.reset();
            Destroy();
            *result = 0;
            return true;
        case WM_ENDSESSION:
            if (wp) TheApp().EndSession();
            *result = 0;
            return true;
        case WM_HOTKEY:
            switch (wp) {
                case 101: Run(Action::PlayPause); break;
                case 102: Run(Action::Next); break;
                case 103: Run(Action::Previous); break;
                case 104: Run(Action::VolumeUp); break;
                case 105: Run(Action::VolumeDown); break;
            }
            *result = 0;
            return true;
        case WM_COPYDATA: {
            auto* cds = reinterpret_cast<COPYDATASTRUCT*>(lp);
            if (cds && cds->dwData == kCopyDataCommand && Host::Automation()) {
                std::wstring command(static_cast<const wchar_t*>(cds->lpData), cds->cbData / sizeof(wchar_t));
                while (!command.empty() && command.back() == L'\0') command.pop_back();
                std::string reply;
                const bool ok = TheApp().AutomationCommand(command, &reply);
                reply = (ok ? "ok\n" : "failed\n") + reply;
                wchar_t tmp[MAX_PATH];
                GetTempPathW(MAX_PATH, tmp);
                const std::wstring path =
                    std::wstring(tmp) + L"moonbow-cmd-" + std::to_wstring(GetCurrentProcessId()) + L".txt";
                if (HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                           FILE_ATTRIBUTE_NORMAL, nullptr);
                    f != INVALID_HANDLE_VALUE) {
                    DWORD written = 0;
                    WriteFile(f, reply.data(), static_cast<DWORD>(reply.size()), &written, nullptr);
                    CloseHandle(f);
                }
                *result = ok ? TRUE : FALSE;
                return true;
            }
            if (!cds || cds->dwData != kCopyDataOpen) return false;
            // Closing: refuse, so the sending instance opens the files itself (main.cpp). Also when
            // the close is queued already: the files would come after it and be dropped.
            MSG queued;
            if (TheApp().Quitting() ||
                PeekMessageW(&queued, Hwnd(), WM_CLOSE, WM_CLOSE, PM_NOREMOVE | PM_QS_POSTMESSAGE)) {
                *result = FALSE;
                return true;
            }
            std::wstring payload(static_cast<const wchar_t*>(cds->lpData), cds->cbData / sizeof(wchar_t));
            while (!payload.empty() && payload.back() == L'\0') payload.pop_back();
            if (!Host::Automation() && (IsIconic(Hwnd()) || !IsWindowVisible(Hwnd()))) ShowWindow(Hwnd(), SW_RESTORE);
            Host::Activate(Hwnd());
            // Handle after this SendMessage returns, so the sender isn't blocked.
            Post([payload] { TheApp().OnCopyData(payload); });
            *result = TRUE;
            return true;
        }
        case WM_GETMINMAXINFO:
            if (!pip_) return false;
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {static_cast<LONG>(256 * Scale()),
                                                                  static_cast<LONG>(144 * Scale())};
            *result = 0;
            return true;
        case WM_SIZING: {
            // PiP keeps the picture's shape while its edges are dragged (no black bars), like Chrome's.
            // shortcut: the decoded aspect only, not an aspect override or a rotation; use mpv's
            // video-out-params dw/dh if those should count.
            const PlayerState& s = TheApp().player().State();
            if (!pip_ || s.videoW <= 0 || s.videoH <= 0) return false;
            RECT& r = *reinterpret_cast<RECT*>(lp);
            const double aspect = static_cast<double>(s.videoW) / static_cast<double>(s.videoH);
            if (wp == WMSZ_TOP || wp == WMSZ_BOTTOM) {
                r.right = r.left + static_cast<LONG>(std::lround((r.bottom - r.top) * aspect));
            } else {
                const LONG h = static_cast<LONG>(std::lround((r.right - r.left) / aspect));
                if (wp == WMSZ_TOPLEFT || wp == WMSZ_TOPRIGHT) r.top = r.bottom - h;
                else r.bottom = r.top + h;
            }
            *result = TRUE;
            return true;
        }
        case WM_NCRBUTTONUP:
            // In PiP the video is the caption (drag to move): a right click there would open the
            // Windows system menu; show the player's PiP menu instead.
            if (!pip_ || wp != HTCAPTION) return false;
            {
                POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ScreenToClient(Hwnd(), &pt);
                ShowPipContextMenu(this, {pt.x / Scale(), pt.y / Scale()});
            }
            *result = 0;
            return true;
        case WM_NCRBUTTONDOWN:
            if (!pip_ || wp != HTCAPTION) return false;
            *result = 0;
            return true;
        case WM_NCLBUTTONDBLCLK:
            // Double click on the PiP video returns to the full window instead of maximizing.
            if (!pip_ || wp != HTCAPTION) return false;
            Post([this] { SetPictureInPicture(false); });
            *result = 0;
            return true;
        case WM_POWERBROADCAST:
            // On battery or back on power, energy saver on or off: the picture preset may change.
            if (wp == PBT_APMPOWERSTATUSCHANGE || wp == PBT_POWERSETTINGCHANGE) TheApp().UpdatePowerSaving();
            if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) TheApp().OnResumeFromSleep();
            return false;
        case WM_SETTINGCHANGE:
            // Windows switched apps between light and dark: the System theme follows it.
            if (lp && lstrcmpW(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0 &&
                TheApp().config().GetString("general.theme") == "system")
                TheApp().ApplyTheme();
            // Transparency effects or a contrast theme: the control bar's card is solid then.
            Post([this] {
                player_->Bar()->ReadSurface();
                RequestLayout();
            });
            return false;
        case WM_KEYDOWN:
            // Tab over the hidden floating bar brings it back first, so the focus can move into it
            // (Host moves it right after this; the next layout keeps the bar, PlayerView::OnLayout).
            if (wp == VK_TAB && BarOverlays() && !FullscreenWithoutControls(this) && !HasInteractivePopup() && player_ &&
                player_->Bar() && !pip_) {
                PokeChrome();
                player_->Bar()->visible = true;
            }
            return false;
        case WM_SIZE:
            if (titleBar_) titleBar_->Refresh();
            WatchMinimized(wp == SIZE_MINIMIZED);
            Post([] { desktop::SyncScreenRate(); });  // into or out of fullscreen: after the switch is done
            return false;
        case WM_WINDOWPOSCHANGED:
            // Dragging the window only moves it (SWP_NOSIZE): nothing to lay out or repaint.
            if (titleBar_ && !(reinterpret_cast<const WINDOWPOS*>(lp)->flags & SWP_NOSIZE)) titleBar_->Refresh();
            // Another screen has its own gamut, HDR state and profile.
            if (!(reinterpret_cast<const WINDOWPOS*>(lp)->flags & SWP_NOMOVE)) ScreenColor::Get().WindowMoved();
            return false;
        case WM_DISPLAYCHANGE:
            // HDR or automatic colour management switched, a profile changed, a screen came or went.
            Log("display change: " + std::to_string(LOWORD(lp)) + "x" + std::to_string(HIWORD(lp)) + ", " + std::to_string(wp) + " bits");
            Post([] { ScreenColor::Get().Refresh(); });
            return false;
        case WM_ACTIVATEAPP:
            // HDR is often switched in Windows' settings while the player waits in the background.
            if (wp) Post([] { ScreenColor::Get().Refresh(); });
            return false;
        default:
            return false;
    }
}

}  // namespace app
