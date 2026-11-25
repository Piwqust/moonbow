#pragma once
// The picture for every view that measures it: the video scopes (app/player/ScopesView) and the
// colour picker (app/player/Colorist). One worker thread reads the frame on screen from mpv
// (Player::GrabFrame) and analyses it (video/Scopes) for all of them, so two scope windows cost
// what one does.
//
// It reads only while someone looks: a scope that is drawn (its window on screen, not minimized) or
// the picker. During playback it reads at Settings > Colorist > Updates per second, and slower when a
// reading takes long (each costs mpv a render and a copy from the graphics card), so it never takes
// more than a fifth of the time. A paused frame is read once, and again when it changes: a seek, a
// frame step, a picture setting.

#include "app/Signal.h"
#include "video/Scopes.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ui {
class Widget;
}

namespace app {

class VideoFeed {
public:
    static VideoFeed& Get();

    // What a view draws from the analysis; the feed computes the union.
    // The sizes are the scope's area in the window's pixels: the image comes at that size and is
    // drawn pixel for pixel (0: a default). Several views of a scope get the largest.
    struct Needs {
        bool waveform = false, parade = false, vector = false, cie = false;
        int waveW = 0, waveH = 0, paradeW = 0, paradeH = 0, vectorSize = 0, cieSize = 0;
        bool operator==(const Needs&) const = default;
    };
    // A view attaches while it may draw (its constructor) and detaches in its destructor; it attaches
    // again when its size changes.
    void Attach(ui::Widget* view, Needs needs);
    void Detach(ui::Widget* view);
    // From an attached view's Paint: it is on screen, so the feed reads (again).
    void Pull(const ui::Widget* view);

    // The newest analysis; null before the first frame. Belongs to the playing video while Live().
    std::shared_ptr<const scopes::Result> Latest() const;
    bool Live() const { return live_; }
    Signal<> updated;  // a new analysis arrived (UI thread)

    // The picker: keeps the pixels of the newest frame for Sample. `on` false lets them go.
    void SetPicker(bool on);
    // The average R'G'B' around (fx, fy), in 0..1 of the frame, from the newest frame; false
    // without one.
    bool Sample(double fx, double fy, int radius, scopes::Rgb* out) const;

    // Something changed what the frame looks like (a picture setting, the view over it): read it
    // again even when paused.
    void Refresh();

    // The scopes' options (Settings > Colorist), read on the UI thread.
    struct Options {
        scopes::Matrix matrix = scopes::Matrix::Bt709;
        bool matrixAuto = true;
        int units = 0;        // 0 percent, 1 8-bit video levels, 2 10-bit video levels, 3 10-bit data (0..1023)
        int rate = 15;        // readings per second during playback
        float gain = 1;       // trace brightness
        float targets = 0.75f;
        bool skinLine = true;
        scopes::WaveMode waveMode = scopes::WaveMode::Luma;
        scopes::WaveMode paradeMode = scopes::WaveMode::ParadeRgb;
        float vectorZoom = 1;
        bool vectorColor = true;
        int histMode = 1;     // 0 luma, 1 RGB over each other, 2 R, G, B apart
        bool histLog = false;
    };
    const Options& Opt() const { return opt_; }

    // For DebugInfo and the frame card.
    double GrabMs() const { return grabMs_; }
    double AnalyzeMs() const { return analyzeMs_; }
    double Rate() const { return rateNow_; }  // readings per second lately
    uint64_t Frames() const { return frames_; }
    // Readings come slower than asked during playback, so that the video keeps every frame.
    bool Slowed() const { return slowed_; }

private:
    VideoFeed();
    void Init();  // subscribes once, at the first view or the picker
    void LoadOptions();
    void OnPlayerChanged(unsigned changes);
    void UpdateWork();  // tells the worker what to do now
    void Notify();      // a new analysis: repaint the views on screen
    void Run();         // the worker
    void Stop();
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    struct View {
        ui::Widget* widget;
        Needs needs;
        bool shown = true;  // drawn lately (Pull), not found off screen since
    };
    std::vector<View> views_;
    bool picker_ = false;
    bool loaded_ = false;
    Options opt_;
    HWND notify_ = nullptr;
    bool live_ = false;
    uint64_t serial_ = 0;  // PlayerState::loadSerial of the result

    // Shared with the worker (mutex_).
    struct Frame {
        int w = 0, h = 0;
        bool deep = false;
        std::vector<uint8_t> px;  // tight rows: RGBA 16 bits a channel (deep) or BGRx
    };
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::thread worker_;
    bool quit_ = false;
    bool active_ = false;   // someone looks and a video plays
    bool playing_ = false;  // read at the rate; paused: only when due
    bool due_ = false;      // read now
    bool followUp_ = false; // with due_: read once more shortly after (a paused seek may show its frame late)
    bool hasFollow_ = false;
    std::chrono::steady_clock::time_point followAt_;
    bool keepFrame_ = false;
    bool decoded_ = false;  // Player::GrabMode::Decoded (a view paints over the picture)
    bool deepSmall_ = true; // the video is small enough to read at 16 bits during playback (paused: always)
    int intervalMs_ = 66;
    scopes::Request request_;
    std::shared_ptr<const scopes::Result> result_;
    std::shared_ptr<const Frame> frame_;
    std::atomic<double> grabMs_{0}, analyzeMs_{0}, rateNow_{0};
    std::atomic<uint64_t> frames_{0};
    std::atomic<bool> slowed_{false};
};

}  // namespace app
