#pragma once
#include "app/Signal.h"
#include "gfx/Glass.h"
#include "ui/Controls.h"
#include "ui/Host.h"

#include <optional>

namespace app {

class TitleBar;
class NavSidebar;
class LibraryPane;
class PlayerView;
class MiniPlayer;

inline constexpr wchar_t kMainWindowTitle[] = L"Moonbow";
inline constexpr ULONG_PTR kCopyDataOpen = 0x4C554D31;  // 'LUM1'
// Window property on a main window that takes files from new launches: its single-instance group
// (a hash of the data folder, never 0). --new-instance windows have none, so a launch never hands
// files to a test instance or a second window. wWinMain sets g_instanceGroup before the window.
inline constexpr wchar_t kInstanceGroupProp[] = L"Moonbow.InstanceGroup";
inline uintptr_t g_instanceGroup = 0;
// --automation only: WM_COPYDATA with a UTF-16 test command (App::AutomationCommand). The
// message returns TRUE on success; the reply text goes to %TEMP%\moonbow-cmd-<pid>.txt.
inline constexpr ULONG_PTR kCopyDataCommand = 0x4C554D;  // 'LUM'

// The main window: title bar, library (sidebar + content) or player, and the
// mini player. Owns the child HWND mpv renders into; widgets tell it where the
// video should appear (PlayerView, MiniPlayer) via SetVideoRect.
class MainWindow : public ui::Host {
public:
    MainWindow();
    ~MainWindow() override;

    bool Create();
    HWND VideoHwnd() const { return video_; }

    // Window-DIP rect for the video this frame; call during layout.
    void SetVideoRect(const ui::Rect& r);
    void HideVideo();

    // Hide UI mode (Ctrl+\): only the video and an auto-hiding control bar.
    void SetUiHidden(bool hidden);
    bool UiHidden() const { return uiHidden_ || pip_; }
    // True while the controls overlay is visible in fullscreen/hide-UI mode.
    float ChromeOpacity() const { return chrome_.Get(); }
    // The control bar floats over the video and auto-hides: fullscreen / hide-UI / PiP,
    // and in a window when Auto-hide the controls = Always or the bar is a card, over a video.
    bool BarOverlays() const;
    void PokeChrome();  // mouse moved: show controls, restart the hide timer
    // Pointer moved to (x, y): like PokeChrome, but while the controls are hidden a move of a few
    // pixels (a nudged desk, a jittery sensor) doesn't bring them back.
    void PointerMoved(float x, float y);

    // Picture in Picture: compact always-on-top video; off restores the previous placement.
    void SetPictureInPicture(bool on);
    bool PictureInPicture() const { return pip_; }

    TitleBar* titleBar() const { return titleBar_; }
    PlayerView* playerView() const { return player_; }
    LibraryPane* library() const { return library_; }
    NavSidebar* sidebar() const { return sidebar_; }

    void UpdateScreen();  // library/player switch after App::ShowPlayer
    void SyncGlobalHotkeys();

protected:
    bool HandleMessage(UINT msg, WPARAM wp, LPARAM lp, LRESULT* result) override;
    void OnLayoutDone() override;
    void OnFramePainted() override;
    void PaintSkeleton(HDC dc) override;
    void PaintBackground(ui::Painter& p) override;
    // The content shows once the first screen is complete (App::FirstScreenReady); a file given at
    // launch may take longer, until its first frame.
    bool ContentReady() override;
    bool ShowInFirstFrame() const override;
    ui::Rect FadeRect() override;
    UINT ContentCapMs() override;

private:
    void BuildUi();
    void PlaceGlass(bool video);
    std::unique_ptr<gfx::Glass> glass_;  // under the control bar's card, made when it is first needed
    bool Immersive() const;  // fullscreen or hide-UI
    // WM_SIZE: minimized for kVideoOffMs the video goes off (LiveState::SetVideoOff) until the
    // window is back. Not while another Moonbow window is up (it may need frames) or in PiP.
    void WatchMinimized(bool minimized);
    static constexpr ULONGLONG kVideoOffMs = 8000;
    UINT_PTR minimizedTimer_ = 0;
    ULONGLONG minimizedAt_ = 0;
    std::optional<uint32_t> minimizedPause_;  // playback.pauseOnMinimize paused it: Player::Touches then

    HWND video_ = nullptr;
    ui::Rect videoRect_{};
    ui::Point lastPointer_{-1000, -1000};
    bool videoWanted_ = false;
    RECT appliedVideo_{-1, -1, -1, -1};
    RECT aheadVideo_{};  // where mpv's window goes with the size a frame is drawn ahead for
    bool uiHidden_ = false;
    bool pip_ = false;
    WINDOWPLACEMENT pipRestore_{sizeof(WINDOWPLACEMENT)};
    ui::AnimFloat chrome_{1.0f};
    UINT_PTR chromeTimer_ = 0;
    ScopedConnection langConn_;

    TitleBar* titleBar_ = nullptr;
    NavSidebar* sidebar_ = nullptr;
    LibraryPane* library_ = nullptr;
    ui::Widget* libraryLayer_ = nullptr;
    PlayerView* player_ = nullptr;
    MiniPlayer* mini_ = nullptr;
};

}  // namespace app
