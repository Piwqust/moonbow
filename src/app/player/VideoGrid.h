#pragma once
#include "app/Signal.h"
#include "app/player/GridMath.h"

#include <windows.h>

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ui {
class Painter;
}

namespace app {

// Several files at once: the videos and animations of the queue side by side, each in a window and an mpv of its
// own. The player itself plays the current one over its cell, so the sound, the subtitles, the control bar and the
// keys are about that one; pause, speed and seeks go to all. Every picture repeats. UI thread, but WaitClosed.
class VideoGrid {
public:
    static VideoGrid& Get();

    // The queue has another picture beside the current one.
    static bool Possible();
    bool On() const { return on_ && !leaving_; }
    void Set(bool on);
    // The next queue (App::PlayQueueItems) opens as a grid; any other new queue ends the grid.
    void OpenNext() { openNext_ = true; }
    void OnNewQueue();

    // MainWindow's layout: `area` (window DIPs) is where the pictures go, empty while the player isn't on screen.
    // Then Place, once mpv's own window has moved.
    void Arrange(const ui::Rect& area, float scale);
    void Place();
    bool Showing() const { return !cells_.empty(); }
    RECT Hole() const { return Pixels(area_); }  // all of it: black and the pictures are windows under our layer
    ui::Rect MainRect() const;                   // the current file's cell

    int CellAt(float x, float y) const;  // -1: none
    bool IsCurrent(int cell) const;
    std::wstring NameOf(int cell) const;
    // The current file from now on, going on from where the grid shows it.
    void Choose(int cell);
    // Leaves the grid once the chosen file's picture is up.
    void Leave();
    // The loaded file began in the middle because it was chosen here, not because it was left there.
    bool ChoseLoaded() const;
    bool Hover(int cell);  // true: the frames look different now
    // The frames around the cells and what is wrong with a file; `strength` fades the frames.
    void Paint(ui::Painter& p, float strength) const;

    void SetAsleep(bool asleep);  // the window is minimized: nothing moves
    void Close();                 // at quit, on the UI thread
    void WaitClosed();            // then on the closing thread: until every mpv here is gone
    std::string DebugText() const;

private:
    struct Cell;
    using CellPtr = std::shared_ptr<Cell>;

    VideoGrid();
    void Async(std::function<void()> job);
    CellPtr Make(const std::wstring& path, double start, int side);
    void Load(Cell& cell, double start);
    void Redraw();  // the animations whose cells became much larger or smaller
    void Drop(const CellPtr& cell);
    void End(const CellPtr& cell);
    void Drain(const CellPtr& cell);
    void Apply(Cell& cell);  // pause and speed
    void SeekCell(Cell& cell, double seconds, bool exact);
    void Jump(int index, const std::wstring& path, double position);
    void OnPlayer(unsigned changes);
    void SetLoop(bool on);
    void Hint();
    void FindItems();
    RECT Pixels(const ui::Rect& r) const;
    bool MainUp() const;

    bool on_ = false, leaving_ = false, openNext_ = false, asleep_ = false, paused_ = false;
    bool dirty_ = true;  // the queue changed since FindItems
    int current_ = -1;
    std::vector<int> items_;  // the queue's items shown
    std::vector<CellPtr> cells_;
    ui::Rect area_;
    float scale_ = 1;
    float aspect_ = 16.0f / 9;
    double speed_ = 1;
    uint64_t choseSerial_ = 0;  // the load of the latest Choose
    int hover_ = -1;
    HWND back_ = nullptr;  // black, under all the pictures
    bool fresh_ = false;   // new windows to put under the glass
    uintptr_t redrawTimer_ = 0;
    ScopedConnection playerConn_, queueConn_;

    std::mutex mutex_;
    std::condition_variable done_;
    int jobs_ = 0;
};

}  // namespace app
