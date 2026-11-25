#include "app/player/VideoFeed.h"

#include "app/App.h"
#include "app/player/Colorist.h"
#include "core/Log.h"
#include "ui/Host.h"
#include "ui/Widget.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace app {

namespace {

constexpr UINT kFrameMessage = WM_APP + 1;
constexpr wchar_t kClass[] = L"MoonbowVideoFeed";
using Clock = std::chrono::steady_clock;

double Ms(Clock::duration d) {
    return std::chrono::duration<double, std::milli>(d).count();
}

// Drawn now: every widget up to the root is visible and its window is on screen.
bool OnScreen(const ui::Widget* w) {
    for (const ui::Widget* x = w; x; x = x->Parent())
        if (!x->visible) return false;
    const ui::Host* host = w->GetHost();
    return host && host->Hwnd() && IsWindowVisible(host->Hwnd()) && !IsIconic(host->Hwnd());
}

}  // namespace

VideoFeed& VideoFeed::Get() {
    // Never destroyed: its worker stops when the last view detaches, before the app ends.
    static VideoFeed* feed = new VideoFeed();
    return *feed;
}

VideoFeed::VideoFeed() {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = &VideoFeed::WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    notify_ = CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
}

LRESULT CALLBACK VideoFeed::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == kFrameMessage) {
        Get().Notify();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void VideoFeed::LoadOptions() {
    Config& c = TheApp().config();
    const std::string m = c.GetString("colorist.matrix");
    opt_.matrixAuto = m == "auto";
    opt_.matrix = Colorist::Get().ScopeMatrix();
    const std::string units = c.GetString("colorist.units");
    opt_.units = units == "8bit" ? 1 : units == "10bit" ? 2 : units == "10bitfull" ? 3 : 0;
    opt_.rate = std::clamp(std::atoi(c.GetString("colorist.rate").c_str()), 1, 60);
    // 10..100, 50 normal: each 25 doubles or halves the brightness.
    opt_.gain = static_cast<float>(std::pow(2.0, (c.GetDouble("colorist.brightness") - 50.0) / 25.0));
    opt_.targets = c.GetString("colorist.vectorTargets") == "100" ? 1.0f : 0.75f;
    opt_.skinLine = c.GetBool("colorist.skinLine");
    const std::string wave = c.GetString("colorist.waveformMode");
    opt_.waveMode = wave == "rgb" ? scopes::WaveMode::Rgb : wave == "color" ? scopes::WaveMode::Color : scopes::WaveMode::Luma;
    opt_.paradeMode = c.GetString("colorist.paradeMode") == "ycc" ? scopes::WaveMode::ParadeYcc : scopes::WaveMode::ParadeRgb;
    opt_.vectorZoom = static_cast<float>(std::clamp(std::atoi(c.GetString("colorist.vectorZoom").c_str()), 1, 4));
    opt_.vectorColor = c.GetBool("colorist.vectorColor");
    const std::string hist = c.GetString("colorist.histogramMode");
    opt_.histMode = hist == "luma" ? 0 : hist == "parade" ? 2 : 1;
    opt_.histLog = c.GetBool("colorist.histogramLog");
}

void VideoFeed::Init() {
    if (loaded_) return;
    loaded_ = true;
    LoadOptions();
    // Never unsubscribed: the feed lives as long as the settings do.
    TheApp().config().Subscribe("colorist.", [this](const std::string&) {
        LoadOptions();
        UpdateWork();
        // Playing: the next reading comes soon anyway; dragging a wheel must not force one per move.
        if (TheApp().player().State().paused) Refresh();
        for (const View& v : views_) v.widget->Invalidate();
    });
    // The picture settings change what the frame looks like.
    TheApp().config().Subscribe("video.", [this](const std::string&) {
        if (!views_.empty() || picker_) Refresh();
    });
    TheApp().playerChanged.Connect([this](unsigned m) { OnPlayerChanged(m); });
    Colorist::Get().changed.Connect([this] {
        LoadOptions();
        UpdateWork();
        Refresh();
    });
}

void VideoFeed::Attach(ui::Widget* view, Needs needs) {
    for (View& v : views_)
        if (v.widget == view) {
            if (v.needs == needs) return;
            v.needs = needs;
            UpdateWork();
            Refresh();  // the new size, also when paused
            return;
        }
    views_.push_back({view, needs});
    Init();
    UpdateWork();
}

void VideoFeed::Detach(ui::Widget* view) {
    std::erase_if(views_, [view](const View& v) { return v.widget == view; });
    UpdateWork();
}

void VideoFeed::SetPicker(bool on) {
    if (picker_ == on) return;
    picker_ = on;
    Init();
    if (on) Refresh();
    UpdateWork();
}

void VideoFeed::Pull(const ui::Widget* view) {
    for (View& v : views_)
        if (v.widget == view && !v.shown) {
            v.shown = true;
            UpdateWork();
        }
}

void VideoFeed::Refresh() {
    std::lock_guard lock(mutex_);
    due_ = true;
    followUp_ = true;
    wake_.notify_all();
}

void VideoFeed::OnPlayerChanged(unsigned m) {
    if (views_.empty() && !picker_) return;
    const PlayerState& s = TheApp().player().State();
    if (m & (kChangeFile | kChangeVideoSize)) {
        LoadOptions();  // "auto" follows the new video's matrix
        if (s.loadSerial != serial_) live_ = false;
    }
    if (m & (kChangeState | kChangeFile | kChangeVideoSize)) UpdateWork();
    // Paused: a seek or a frame step shows another frame.
    if ((m & (kChangeTime | kChangeFile | kChangeVideoSize)) && s.paused) Refresh();
    if (m & (kChangeFile | kChangeState))
        for (const View& v : views_) v.widget->Invalidate();
}

std::shared_ptr<const scopes::Result> VideoFeed::Latest() const {
    std::lock_guard lock(mutex_);
    return result_;
}

bool VideoFeed::Sample(double fx, double fy, int radius, scopes::Rgb* out) const {
    std::shared_ptr<const Frame> f;
    {
        std::lock_guard lock(mutex_);
        f = frame_;
    }
    if (!f || f->w <= 0 || f->h <= 0 || fx < 0 || fy < 0 || fx > 1 || fy > 1) return false;
    const int x = std::min(f->w - 1, static_cast<int>(fx * f->w));
    const int y = std::min(f->h - 1, static_cast<int>(fy * f->h));
    *out = scopes::PixelAverage(scopes::Frame{f->px.data(), f->w, f->h, f->w * (f->deep ? 8 : 4), f->deep}, x, y, radius);
    return true;
}

void VideoFeed::UpdateWork() {
    const PlayerState& s = TheApp().player().State();
    const bool video = s.fileLoaded && s.hasVideo && !s.idle;
    bool shown = picker_;
    Needs needs;
    for (const View& v : views_) {
        if (!v.shown) continue;
        shown = true;
        needs.waveform |= v.needs.waveform;
        needs.parade |= v.needs.parade;
        needs.vector |= v.needs.vector;
        needs.cie |= v.needs.cie;
        needs.waveW = std::max(needs.waveW, v.needs.waveW);
        needs.waveH = std::max(needs.waveH, v.needs.waveH);
        needs.paradeW = std::max(needs.paradeW, v.needs.paradeW);
        needs.paradeH = std::max(needs.paradeH, v.needs.paradeH);
        needs.vectorSize = std::max(needs.vectorSize, v.needs.vectorSize);
        needs.cieSize = std::max(needs.cieSize, v.needs.cieSize);
    }
    // Sizes within reason: a window across two 4K screens must not make the analysis crawl.
    auto size = [](int v, int def, int most) { return v > 0 ? std::clamp(v, 32, most) : def; };
    scopes::Request req;
    req.matrix = opt_.matrix;
    req.waveform = needs.waveform;
    req.waveMode = opt_.waveMode;
    req.parade = needs.parade;
    req.paradeMode = opt_.paradeMode;
    req.vector = needs.vector;
    req.vectorZoom = opt_.vectorZoom;
    req.vectorColor = opt_.vectorColor;
    req.gain = opt_.gain;
    req.waveW = size(needs.waveW, 512, 2400);
    req.waveH = size(needs.waveH, 256, 1200);
    req.paradeW = size(needs.paradeW, 512, 2400);
    req.paradeH = size(needs.paradeH, 256, 1200);
    req.vectorSize = size(needs.vectorSize, 256, 1200);
    req.cie = needs.cie;
    req.cieSize = size(needs.cieSize, 256, 1200);
    const VideoColor& vc = Colorist::Get().Video();
    req.ciePrimaries = vc.primaries == "bt.2020" ? scopes::Primaries::Bt2020
                       : vc.primaries == "display-p3" || vc.primaries == "dci-p3" ? scopes::Primaries::P3
                                                                                   : scopes::Primaries::Bt709;
    req.cieTransfer = vc.transfer == "pq"       ? scopes::Transfer::Pq
                      : vc.transfer == "hlg"    ? scopes::Transfer::Hlg
                      : vc.transfer == "srgb"   ? scopes::Transfer::Srgb
                      : vc.transfer == "linear" ? scopes::Transfer::Linear
                                                : scopes::Transfer::Bt1886;
    const bool want = video && shown;
    {
        std::lock_guard lock(mutex_);
        const bool was = active_;
        active_ = want;
        playing_ = video && !s.paused && !s.eof;
        intervalMs_ = 1000 / std::max(1, opt_.rate);
        request_ = req;
        keepFrame_ = picker_;
        decoded_ = Colorist::Get().View() != ColoristView::None;
        // 16 bits double the copy from the graphics card: during playback only up to about 720p.
        deepSmall_ = static_cast<int64_t>(s.videoW) * s.videoH <= 1'000'000;
        if (!keepFrame_) frame_.reset();
        if (want && !was) due_ = followUp_ = true;
        wake_.notify_all();
    }
    if (want && !worker_.joinable()) {
        quit_ = false;
        worker_ = std::thread([this] { Run(); });
    } else if (views_.empty() && !picker_ && worker_.joinable()) {
        Stop();
    }
}

void VideoFeed::Stop() {
    {
        std::lock_guard lock(mutex_);
        quit_ = true;
        wake_.notify_all();
    }
    // At most one reading in flight (tens of milliseconds).
    worker_.join();
    std::lock_guard lock(mutex_);
    result_.reset();
    frame_.reset();
    live_ = false;
}

void VideoFeed::Notify() {
    // The result belongs to the video playing now.
    const PlayerState& s = TheApp().player().State();
    if (!live_) {
        live_ = true;
        serial_ = s.loadSerial;
    }
    bool dropped = false;
    for (View& v : views_) {
        if (OnScreen(v.widget)) {
            v.widget->Invalidate();
        } else if (v.shown) {
            v.shown = false;  // minimized or hidden: no more readings until it paints again
            dropped = true;
        }
    }
    // Also when others still show: a hidden card's scope (the CIE diagram, off by default) must not be
    // computed for them.
    if (dropped) UpdateWork();
    updated.Emit();
}

void VideoFeed::Run() {
    Player& player = TheApp().player();
    auto next = Clock::now();
    auto lastAt = Clock::now();
    // Playback comes first: a reading makes mpv render the frame once more and copy it from the
    // graphics card, which can hold up the next frame (4K at 60 fps). When frames drop after
    // readings, they space out (up to one in 2 s); after a few clean ones they speed up again.
    int backoff = 1, clean = 0;
    int64_t drops = -1;
    std::unique_lock lock(mutex_);
    while (!quit_) {
        const auto now = Clock::now();
        bool go = false;
        if (active_) {
            if (due_ || (playing_ && now >= next)) {
                go = true;
            } else if (hasFollow_ && now >= followAt_) {
                go = true;
                hasFollow_ = false;
            }
        }
        if (!go) {
            auto until = Clock::time_point::max();
            if (active_ && playing_) until = next;
            if (active_ && hasFollow_) until = std::min(until, followAt_);
            if (until == Clock::time_point::max()) wake_.wait(lock);
            else wake_.wait_until(lock, until);
            continue;
        }
        const bool follow = due_ && followUp_;
        due_ = followUp_ = false;
        scopes::Request req = request_;
        const bool keep = keepFrame_;
        const Player::GrabMode mode = decoded_ ? Player::GrabMode::Decoded : Player::GrabMode::Signal;
        const int interval = intervalMs_;
        // 16 bits a channel while the frame is small enough to copy twice as much (up to about 1080p),
        // or paused; 4K during playback reads 8 bits.
        const bool deep = deepSmall_ || !playing_;
        // Paused: every pixel. Playing: about a million evenly spread (every 2nd of 1080p, every 3rd
        // of 4K), which keeps the analysis to a fraction of a core at 10 to 30 readings a second.
        req.maxSamples = playing_ ? 1 << 20 : 1 << 22;        lock.unlock();

        const bool playingNow = playing_;
        if (playingNow) {
            const int64_t dropped = player.DroppedFrames();
            if (drops >= 0 && dropped > drops) {
                backoff = std::min(backoff * 2, 32);
                clean = 0;
            } else if (drops >= 0 && ++clean >= 4 && backoff > 1) {
                backoff /= 2;
                clean = 0;
            }
            drops = dropped;  // what drops from here to the next reading is this reading's doing
        } else {
            drops = -1;  // a pause, a seek: start counting afresh
        }
        slowed_ = backoff > 1;
        const auto t0 = Clock::now();
        auto result = std::make_shared<scopes::Result>();
        std::shared_ptr<Frame> frame;
        Clock::time_point t1 = t0;
        const bool ok = player.GrabFrame(mode, deep, [&](const uint8_t* px, int w, int h, int stride) {
            t1 = Clock::now();
            scopes::Analyze(scopes::Frame{px, w, h, stride, deep}, req, result.get());
            if (keep) {
                const size_t bpp = deep ? 8 : 4;
                frame = std::make_shared<Frame>();
                frame->w = w;
                frame->h = h;
                frame->deep = deep;
                frame->px.resize(static_cast<size_t>(w) * h * bpp);
                for (int y = 0; y < h; ++y)
                    std::memcpy(frame->px.data() + static_cast<size_t>(y) * w * bpp, px + static_cast<size_t>(y) * stride,
                                static_cast<size_t>(w) * bpp);
            }
        });
        const auto t2 = Clock::now();

        lock.lock();
        if (ok) {
            result_ = std::move(result);
            if (keep) frame_ = std::move(frame);
            grabMs_ = Ms(t1 - t0);
            analyzeMs_ = Ms(t2 - t1);
            const double since = Ms(t0 - lastAt);
            lastAt = t0;
            if (since > 0) rateNow_ = rateNow_ * 0.8 + 0.2 * (1000.0 / since);
            ++frames_;
            if (notify_) PostMessageW(notify_, kFrameMessage, 0, 0);
        }
        // Start to start at the chosen rate. Most of a reading's time is mpv waiting for the next
        // frame; the analysis is real work and gets at most a third of a core.
        const double work = Ms(t2 - t1);
        next = t0 + std::chrono::milliseconds(std::min(2000, std::max(interval * backoff, static_cast<int>(work * 3))));
        if (!ok) next = std::max(next, Clock::now() + std::chrono::milliseconds(250));
        // Paused: once more a moment later, for a frame that came up after this reading (mpv may
        // still be decoding the frame a seek asked for).
        if (follow && !playing_) {
            hasFollow_ = true;
            followAt_ = Clock::now() + std::chrono::milliseconds(250);
        }
    }
}

}  // namespace app
