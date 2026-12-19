#include "app/player/VideoGrid.h"

#include "Util.h"
#include "anim/AnimStream.h"
#include "anim/Animation.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/player/LiveState.h"
#include "core/Paths.h"
#include "core/Log.h"
#include "library/MediaTypes.h"
#include "torrent/TorrentSource.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

namespace app {

namespace {

// shortcut: more pictures than this go to the next page (the one with the current file shows). Every picture is an
// mpv with a Direct3D device and a decoder of its own; raise it when a PC is known to take more.
constexpr int kMost = 16;
constexpr float kGap = 4;  // the frame around the current picture fits in it
constexpr uint64_t kAspect = 1, kDuration = 2, kWhere = 3, kRedraw = 4;

// shortcut: torrents stay out, a grid of them would share one line between sixteen films.
bool Suits(const std::wstring& path) {
    return (library::KindOf(path) == library::MediaKind::Video || library::IsAnimationPath(path)) && !torrent::IsStreamUrl(path);
}

const PlayerState& PS() {
    return TheApp().player().State();
}

const MpvApi& Api() {
    return TheApp().player().Api();
}

// The short side an animation is drawn at: that of its cell, in steps so that a small change keeps the drawing.
int SideOf(const RECT& r) {
    return std::clamp((static_cast<int>(std::min(r.right - r.left, r.bottom - r.top)) + 59) / 60 * 60, 120, anim::kFullSide);
}

bool GetAsync(mpv_handle* h, uint64_t what, const char* name) {
    static const auto get = reinterpret_cast<decltype(&::mpv_get_property_async)>(GetProcAddress(Api().module, "mpv_get_property_async"));
    return h && get && get(h, what, name, MPV_FORMAT_DOUBLE) >= 0;
}

}  // namespace

struct VideoGrid::Cell {
    int index = -1;
    std::wstring path;
    ui::Rect rect;
    HWND hwnd = nullptr;
    RECT placed{};
    bool shown = false;
    bool ready = false, failed = false;  // its first frame is up; mpv can't play it
    bool began = false;                  // the file loaded last plays
    int side = 0;                        // SideOf its cell when it was loaded
    bool choosing = false;               // a click waits for its position
    double aspect = 0, duration = 0;
    std::function<void(std::function<void()>)> post;  // to the UI thread
    std::function<void()> wake;
    std::atomic<bool> woken{false};
    // Made and ended off the UI thread, as both take a while: `mutex` settles who ends it when it is dropped early.
    std::mutex mutex;
    std::atomic<mpv_handle*> mpv{nullptr};
    bool made = false, dropped = false;
};

VideoGrid& VideoGrid::Get() {
    static VideoGrid* grid = new VideoGrid;  // never destroyed: its threads may outlive main()
    return *grid;
}

VideoGrid::VideoGrid() {
    playerConn_ = Connect(TheApp().playerChanged, [this](unsigned m) { OnPlayer(m); });
    queueConn_ = Connect(TheApp().queue().changed, [this] {
        dirty_ = true;
        if (on_ && TheApp().main()) TheApp().main()->RequestLayout();
    });
}

bool VideoGrid::Possible() {
    const QueueItem* now = TheApp().queue().CurrentItem();
    if (!now || !Suits(now->path)) return false;
    int n = 0;
    for (const QueueItem& i : TheApp().queue().Items())
        if (Suits(i.path) && ++n > 1) return true;
    return false;
}

// The current file goes on from its first frame, as the others do, instead of ending the queue.
void VideoGrid::SetLoop(bool on) {
    Player& p = TheApp().player();
    p.loopFiles = on;
    std::string loop = "inf";
    if (!on && !library::IsAnimationPath(p.LoadedPath()))
        for (const auto& [name, value] : MpvOptionFor(TheApp().config(), "playback.repeat"))
            if (name == "loop-file") loop = Live().afterFile.empty() ? value : "no";
    if (PS().fileLoaded) p.ApplySetting("file-local-options/loop-file", loop);
    if (on)
        p.onSeek = [this](double seconds, bool exact) {
            for (const CellPtr& c : cells_) SeekCell(*c, seconds, exact);
        };
    else
        p.onSeek = nullptr;
    TheApp().SyncNextInPlayer();
}

void VideoGrid::Set(bool on) {
    MainWindow* w = TheApp().main();
    if (!w || (on == on_ && !leaving_) || (on && !Possible())) return;
    on_ = on;
    leaving_ = false;
    hover_ = -1;
    if (on) {
        if (w->PictureInPicture()) w->SetPictureInPicture(false);
        if (!TheApp().PlayerShown()) TheApp().ShowPlayer(true);
        if (PS().videoW > 0 && PS().videoH > 0) aspect_ = static_cast<float>(PS().videoW) / static_cast<float>(PS().videoH);
    }
    SetLoop(on);
    if (on) Hint();
    w->RequestLayout();
}

// What a click does here, the first time.
void VideoGrid::Hint() {
    App& app = TheApp();
    if (app.UiValue("hint.grid") == "1") return;
    app.SetUiValue("hint.grid", "1");
    app.main()->StartTimer(1500, [this] {  // after the file's own messages
        if (Showing())
            ShowToast(TheApp().main(), Tr(L"Click a picture to hear it, double-click to keep only it"), "grid", 8000);
    });
}

void VideoGrid::OnNewQueue() {
    dirty_ = true;
    const bool want = std::exchange(openNext_, false) && Possible();
    if (want == on_ && !leaving_) return;
    on_ = want;
    leaving_ = false;
    SetLoop(want);
    if (want) Hint();
}

void VideoGrid::Leave() {
    leaving_ = true;
    if (MainWindow* w = TheApp().main()) w->RequestLayout();
}

// The pictures of the queue, of them the page with the current one.
void VideoGrid::FindItems() {
    const PlayQueue& queue = TheApp().queue();
    if (!dirty_ && current_ == queue.Current()) return;
    dirty_ = false;
    current_ = queue.Current();
    items_.clear();
    bool here = false;
    for (int i = 0; i < static_cast<int>(queue.Items().size()); ++i) {
        if (!Suits(queue.Items()[static_cast<size_t>(i)].path)) continue;
        if (items_.size() == kMost) {
            if (here) return;
            items_.clear();
        }
        items_.push_back(i);
        here |= i == current_;
    }
    if (!here) items_.clear();
}

bool VideoGrid::MainUp() const {
    const PlayerState& s = PS();
    return s.fileLoaded && s.hasVideo && s.shownSerial == s.loadSerial && TheApp().OpeningSince() < 0;
}

void VideoGrid::Arrange(const ui::Rect& area, float scale) {
    const PlayerState& s = PS();
    const bool opening = TheApp().OpeningSince() >= 0;
    if (leaving_ && !opening && std::none_of(cells_.begin(), cells_.end(), [](const CellPtr& c) { return c->choosing; })) Set(false);
    std::vector<int> want;
    if (on_ && !area.Empty() && s.ready && (s.fileLoaded || opening || !TheApp().FailedPath().empty())) {
        FindItems();
        if (items_.size() > 1) want = items_;
    }
    if (want.empty() && cells_.empty()) return;
    area_ = area;
    scale_ = scale;

    // The shape of the pictures is known once they are all up: until then that of the file that plays.
    if (!cells_.empty() && std::all_of(cells_.begin(), cells_.end(), [](const CellPtr& c) { return c->failed || (c->ready && c->aspect > 0); })) {
        double sum = 0;
        int known = 0;
        for (const CellPtr& c : cells_)
            if (!c->failed) sum += std::log(c->aspect), ++known;
        if (known) aspect_ = static_cast<float>(std::exp(sum / known));
    }
    const int n = static_cast<int>(want.size());
    const ui::Rect inner = area.Inset(kGap);
    const grid::Shape shape = grid::Fit(n, inner, aspect_, kGap);

    std::vector<CellPtr> old = std::move(cells_);
    cells_.clear();
    for (int i = 0; i < n; ++i) {
        const int index = want[static_cast<size_t>(i)];
        const std::wstring& path = TheApp().queue().Items()[static_cast<size_t>(index)].path;
        // On whole pixels: the hole in our own layer and the window under it are the same then.
        const ui::Rect r = grid::Cell(i, n, shape, inner, aspect_, kGap);
        const float l = std::round(r.x * scale) / scale, t = std::round(r.y * scale) / scale;
        const ui::Rect rect{l, t, std::round(r.Right() * scale) / scale - l, std::round(r.Bottom() * scale) / scale - t};
        // The same file twice in the queue: each has its own picture.
        auto it = std::find_if(old.begin(), old.end(), [&](const CellPtr& c) { return c && c->path == path && c->index == index; });
        if (it == old.end()) it = std::find_if(old.begin(), old.end(), [&](const CellPtr& c) { return c && c->path == path; });
        CellPtr cell = it != old.end() ? std::exchange(*it, nullptr) : Make(path, index == current_ && !opening ? s.position : 0, SideOf(Pixels(rect)));
        cell->index = index;
        cell->rect = rect;
        cells_.push_back(std::move(cell));
    }
    for (const CellPtr& c : old)
        if (c) Drop(c);
    MainWindow* w = TheApp().main();
    if (redrawTimer_) w->CancelTimer(redrawTimer_);
    redrawTimer_ = cells_.empty() ? 0 : w->StartTimer(300, [this] { redrawTimer_ = 0, Redraw(); });  // after a drag of the border
}

void VideoGrid::Redraw() {
    for (const CellPtr& c : cells_) {
        const int side = SideOf(Pixels(c->rect));
        // An SVG is drawn once for all who show it, in the full size.
        if (!c->began || c->failed || !library::IsAnimationPath(c->path) || c->path.ends_with(L"svg") || (side * 4 <= c->side * 5 && side * 2 >= c->side)) continue;
        if (GetAsync(c->mpv, kRedraw, "time-pos")) c->side = side;
    }
}

RECT VideoGrid::Pixels(const ui::Rect& r) const {
    return {std::lround(r.x * scale_), std::lround(r.y * scale_), std::lround(r.Right() * scale_), std::lround(r.Bottom() * scale_)};
}

// Disabled like mpv's window in MainWindow, so the mouse reaches the widgets.
static HWND VideoChild() {
    return CreateWindowExW(WS_EX_NOPARENTNOTIFY, L"MoonbowVideo", L"", WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_DISABLED, 0, 0, 1, 1,
                           TheApp().main()->Hwnd(), nullptr, GetModuleHandleW(nullptr), nullptr);
}

void VideoGrid::Place() {
    if (cells_.empty()) {
        if (back_) ShowWindow(back_, SW_HIDE);
        return;
    }
    const bool mainUp = MainUp();
    for (const CellPtr& c : cells_) {
        const RECT r = Pixels(c->rect);
        const bool show = !(mainUp && c->index == current_);
        const bool moved = !EqualRect(&r, &c->placed);
        if (moved || fresh_ || show != c->shown)
            SetWindowPos(c->hwnd, HWND_BOTTOM, r.left, r.top, std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top),
                         (fresh_ ? 0u : SWP_NOZORDER) | SWP_NOACTIVATE | SWP_NOCOPYBITS | (show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
        c->placed = r;
        c->shown = show;
    }
    // mpv's own window under them: a cell keeps its picture until the player's is there too. The glass of the
    // control bar's card stays above all.
    if (std::exchange(fresh_, false)) SetWindowPos(TheApp().main()->VideoHwnd(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (!back_) back_ = VideoChild();
    const RECT all = Pixels(area_);
    SetWindowPos(back_, HWND_BOTTOM, all.left, all.top, all.right - all.left, all.bottom - all.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

ui::Rect VideoGrid::MainRect() const {
    for (const CellPtr& c : cells_)
        if (c->index == current_) return c->rect;
    return {};
}

int VideoGrid::CellAt(float x, float y) const {
    for (size_t i = 0; i < cells_.size(); ++i)
        if (cells_[i]->rect.Contains(x, y)) return static_cast<int>(i);
    return -1;
}

bool VideoGrid::IsCurrent(int cell) const {
    return cell >= 0 && cell < static_cast<int>(cells_.size()) && cells_[static_cast<size_t>(cell)]->index == current_;
}

std::wstring VideoGrid::NameOf(int cell) const {
    return cell >= 0 && cell < static_cast<int>(cells_.size()) ? FileNameOf(cells_[static_cast<size_t>(cell)]->path) : std::wstring();
}

void VideoGrid::Choose(int cell) {
    if (cell < 0 || cell >= static_cast<int>(cells_.size()) || IsCurrent(cell)) return;
    Cell& c = *cells_[static_cast<size_t>(cell)];
    for (const CellPtr& other : cells_) other->choosing = false;  // the latest click counts
    // Asked for and not waited for: its mpv may be busy with its window, which needs this thread.
    if (c.ready && GetAsync(c.mpv, kWhere, "time-pos")) c.choosing = true;
    else Jump(c.index, c.path, 0);
}

void VideoGrid::Jump(int index, const std::wstring& path, double position) {
    App& app = TheApp();
    if (index >= static_cast<int>(app.queue().Items().size()) || app.queue().Items()[static_cast<size_t>(index)].path != path) return;
    const bool paused = PS().paused;
    // The picture that gives up the sound goes on from where the player is.
    for (const CellPtr& c : cells_)
        if (c->index == current_ && MainUp()) SeekCell(*c, PS().position, true);
    app.player().startNextAt = position;
    choseSerial_ = PS().loadSerial + 1;
    app.PlayIndex(index, false);
    if (paused) app.player().SetPause(true);
}

bool VideoGrid::Hover(int cell) {
    if (IsCurrent(cell)) cell = -1;
    return std::exchange(hover_, cell) != cell;
}

void VideoGrid::Paint(ui::Painter& p, float strength) const {
    for (size_t i = 0; i < cells_.size(); ++i) {
        const Cell& c = *cells_[i];
        const bool current = c.index == current_;
        if (current || static_cast<int>(i) == hover_)
            p.Stroke(c.rect.Inset(-3), ui::Color::Hex(0xFFFFFF, current ? 0.95f : 0.45f).Fade(strength), 3, 2);  // on black in every theme
        if (!c.failed || (current && MainUp())) continue;
        const ui::Rect line{c.rect.x + 12, c.rect.Cy() + 4, c.rect.w - 24, 20};
        p.Icon("warning", {c.rect.Cx() - 12, c.rect.Cy() - 24, 24, 24}, ui::P().danger);
        p.Text(Fmt(Tr(L"Can't open “{0}”"), {FileNameOf(c.path)}), line, ui::TextStyle::Small, ui::Color::Hex(0xFFFFFF, 0.8f), ui::HAlign::Center);
    }
}

void VideoGrid::SetAsleep(bool asleep) {
    if (std::exchange(asleep_, asleep) == asleep) return;
    for (const CellPtr& c : cells_) Apply(*c);
}

void VideoGrid::OnPlayer(unsigned changes) {
    const PlayerState& s = PS();
    // mpv repeats a file from its "start", and a chosen one started in the middle.
    if ((changes & kChangeSettled) && ChoseLoaded()) TheApp().player().ApplySetting("file-local-options/start", "none");
    if (s.paused != paused_ || s.speed != speed_) {
        paused_ = s.paused, speed_ = s.speed;
        for (const CellPtr& c : cells_) Apply(*c);
    }
}

bool VideoGrid::ChoseLoaded() const {
    return choseSerial_ != 0 && choseSerial_ == PS().loadSerial;
}

void VideoGrid::Apply(Cell& cell) {
    mpv_handle* h = cell.mpv;
    if (!h) return;
    int pause = paused_ || asleep_;
    double speed = speed_;
    Api().mpv_set_property_async(h, 0, "pause", MPV_FORMAT_FLAG, &pause);
    Api().mpv_set_property_async(h, 0, "speed", MPV_FORMAT_DOUBLE, &speed);
}

void VideoGrid::SeekCell(Cell& cell, double seconds, bool exact) {
    mpv_handle* h = cell.mpv;
    if (!h || !cell.ready) return;
    if (cell.duration > 0 && seconds >= cell.duration) seconds = std::fmod(seconds, cell.duration);  // it repeats
    const std::string at = std::to_string(std::max(0.0, seconds));
    const char* args[] = {"seek", at.c_str(), exact ? "absolute+exact" : "absolute+keyframes", nullptr};
    Api().mpv_command_async(h, 0, args);
}

void VideoGrid::Async(std::function<void()> job) {
    {
        std::lock_guard lock(mutex_);
        ++jobs_;
    }
    std::thread([this, job = std::move(job)] {
        job();
        std::lock_guard lock(mutex_);
        if (--jobs_ == 0) done_.notify_all();
    }).detach();
}

VideoGrid::CellPtr VideoGrid::Make(const std::wstring& path, double start, int side) {
    auto cell = std::make_shared<Cell>();
    cell->path = path;
    cell->side = side;
    cell->post = TheApp().UiPoster();
    cell->hwnd = VideoChild();
    fresh_ = true;
    cell->wake = [this, weak = std::weak_ptr(cell)] {
        if (const CellPtr c = weak.lock(); c && !c->woken.exchange(true)) c->post([this, c] { Drain(c); });
    };
    Async([this, cell, start, options = MpvOptions(TheApp().config())] {
        const MpvApi& api = Api();
        mpv_handle* h = api.mpv_create();
        if (h) {
            auto opt = [&](const char* name, const std::string& value) { api.mpv_set_option_string(h, name, value.c_str()); };
            opt("hwdec", settings::kAutoHwdec);
            // The colours, the decoder and the scaling as set for the player; not its shaders and CPU filters, which
            // are made for one large picture.
            for (const auto& [name, value] : options)
                if (name != "vf" && name != "log-file" && name.rfind("glsl-shader", 0) != 0 && name.rfind("user-data/", 0) != 0)
                    opt(name.c_str(), name == "scale" && value.rfind("ewa_", 0) == 0 ? "lanczos" : value);  // sixteen of the dear ones are too many
            SetQuietMpvOptions(api, h);
            anim::RegisterMpvProtocol(api.module, h);
            opt("config-dir", WideToUtf8(DataDir()));  // its shader cache, the player's own
            const char* fixed[][2] = {
                {"vo", "gpu-next"}, {"aid", "no"}, {"sid", "no"}, {"secondary-sid", "no"}, {"loop-file", "inf"}, {"keep-open", "yes"},
                {"idle", "yes"}, {"force-window", "no"}, {"osd-level", "0"}, {"input-cursor", "no"}, {"cursor-autohide", "no"},
                {"interpolation", "no"}, {"video-sync", "audio"}, {"vd-lavc-threads", "4"},
                {"cache", "auto"}, {"demuxer-max-bytes", "32MiB"}, {"demuxer-max-back-bytes", "0"},
                {"background-color", "#000000"}, {"background", "tiles"}, {"background-tile-color-0", "#8E8E8E"}, {"background-tile-color-1", "#9A9A9A"},
            };
            for (const auto& kv : fixed) opt(kv[0], kv[1]);
            int64_t wid = static_cast<int64_t>(reinterpret_cast<intptr_t>(cell->hwnd));
            api.mpv_set_option(h, "wid", MPV_FORMAT_INT64, &wid);
            if (api.mpv_initialize(h) < 0) {
                api.mpv_terminate_destroy(h);
                h = nullptr;
            }
        }
        if (h) {
            api.mpv_observe_property(h, kAspect, "video-params/aspect", MPV_FORMAT_DOUBLE);
            api.mpv_observe_property(h, kDuration, "duration", MPV_FORMAT_DOUBLE);
            api.mpv_set_wakeup_callback(h, [](void* c) { static_cast<Cell*>(c)->wake(); }, cell.get());
        } else {
            Log("grid: no mpv for a picture");
        }
        bool dropped;
        {
            std::lock_guard lock(cell->mutex);
            cell->mpv = h;
            cell->made = true;
            dropped = cell->dropped;
        }
        if (dropped) return End(cell);
        if (h) Load(*cell, start);
        cell->post([this, cell, h] {
            if (!h) cell->failed = true;
            Apply(*cell);
            Drain(cell);
        });
    });
    return cell;
}

void VideoGrid::Load(Cell& cell, double start) {
    const std::string file = WideToUtf8(anim::MpvPath(cell.path, false, cell.side)), from = "start=" + std::to_string(start);
    const char* load[] = {"loadfile", file.c_str(), "replace", "-1", from.c_str(), nullptr};
    Api().mpv_command_async(cell.mpv, 0, load);
}

void VideoGrid::Drop(const CellPtr& cell) {
    ShowWindow(cell->hwnd, SW_HIDE);
    bool made;
    {
        std::lock_guard lock(cell->mutex);
        cell->dropped = true;
        made = cell->made;
    }
    if (made) Async([this, cell] { End(cell); });
}

// Any thread but the UI's: mpv waits for its own window to go, which needs that thread.
void VideoGrid::End(const CellPtr& cell) {
    if (mpv_handle* h = cell->mpv.exchange(nullptr)) Api().mpv_terminate_destroy(h);
    cell->post([hwnd = cell->hwnd] { DestroyWindow(hwnd); });
}

void VideoGrid::Drain(const CellPtr& cell) {
    cell->woken = false;
    mpv_handle* h = cell->mpv;
    if (cell->dropped || (!h && !cell->failed)) return;
    bool changed = cell->failed;
    while (h) {
        const mpv_event* ev = Api().mpv_wait_event(h, 0);
        if (ev->event_id == MPV_EVENT_NONE) break;
        if (ev->event_id == MPV_EVENT_START_FILE) {
            cell->began = false;
        } else if (ev->event_id == MPV_EVENT_PLAYBACK_RESTART && !cell->began) {
            changed |= !std::exchange(cell->ready, true);
            cell->began = true;
            const char* none = "none";  // repeats from the top (OnPlayer)
            Api().mpv_set_property_async(h, 0, "file-local-options/start", MPV_FORMAT_STRING, &none);
        } else if (ev->event_id == MPV_EVENT_END_FILE) {
            if (static_cast<const mpv_event_end_file*>(ev->data)->reason == MPV_END_FILE_REASON_ERROR) cell->failed = changed = true;
        } else if (ev->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            const auto* prop = static_cast<const mpv_event_property*>(ev->data);
            const double v = prop->format == MPV_FORMAT_DOUBLE ? *static_cast<const double*>(prop->data) : 0;
            (ev->reply_userdata == kAspect ? cell->aspect : cell->duration) = v;
            changed |= ev->reply_userdata == kAspect;
        } else if (ev->event_id == MPV_EVENT_GET_PROPERTY_REPLY) {
            const auto* prop = static_cast<const mpv_event_property*>(ev->data);
            const double at = ev->error >= 0 && prop->format == MPV_FORMAT_DOUBLE ? *static_cast<const double*>(prop->data) : 0;
            if (ev->reply_userdata == kRedraw) Load(*cell, at);
            else if (std::exchange(cell->choosing, false)) Jump(cell->index, cell->path, at);
        }
    }
    if (MainWindow* w = TheApp().main(); changed && w) {
        w->RequestLayout();
        w->RequestRender();
    }
}

void VideoGrid::Close() {
    on_ = false;
    if (MainWindow* w = TheApp().main(); redrawTimer_ && w) w->CancelTimer(std::exchange(redrawTimer_, 0));
    for (const CellPtr& c : std::exchange(cells_, {})) Drop(c);
}

void VideoGrid::WaitClosed() {
    std::unique_lock lock(mutex_);
    done_.wait_for(lock, std::chrono::seconds(5), [this] { return jobs_ == 0; });
}

std::string VideoGrid::DebugText() const {
    std::string t = std::string("on=") + (on_ ? "1" : "0") + "\ncells=" + std::to_string(cells_.size()) + "\nmainUp=" + (MainUp() ? "1" : "0") + "\n";
    for (const CellPtr& c : cells_) {
        double at = -1;
        int64_t drops = -1;
        if (mpv_handle* h = c->mpv; h && c->ready) {
            Api().mpv_get_property(h, "time-pos", MPV_FORMAT_DOUBLE, &at);
            Api().mpv_get_property(h, "frame-drop-count", MPV_FORMAT_INT64, &drops);
        }
        char line[200];
        snprintf(line, sizeof line, "%d%s ready=%d failed=%d shown=%d at=%.2f of=%.2f drops=%lld aspect=%.2f side=%d rect=%.0f,%.0f,%.0f,%.0f\n", c->index,
                 c->index == current_ ? "*" : "", c->ready, c->failed, c->shown, at, c->duration, static_cast<long long>(drops), c->aspect, c->side, c->rect.x,
                 c->rect.y, c->rect.w, c->rect.h);
        t += line;
    }
    return t;
}

}  // namespace app
