#pragma once
// The loudness scan of the music library: Settings > Audio > Loudness > "Measure loudness of the music
// library" and "Measure Loudness" in the music pages' menu. It queues every song that has no current
// value (library/LoudnessStore), measures them one after another on a background thread
// (audio/LoudnessBatch) and keeps what it finds. UI thread only; the thread's results come back
// through App::UiPoster.

#include "app/Signal.h"
#include "audio/LoudnessBatch.h"
#include "library/LoudnessStore.h"

#include <chrono>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace app {

class LoudnessScan {
public:
    static LoudnessScan& Get();

    // Loaded on first use.
    library::LoudnessStore& Store();

    bool Running() const { return batch_ && !stopping_; }
    bool Stopping() const { return batch_ && stopping_; }  // the thread is winding down: a fraction of a second
    // Queues the songs the library has no current value for. `automatic`: started after a library scan, quietly.
    void Start(bool automatic = false);
    // At once: the song in hand is dropped, what was measured stays.
    void Stop();
    // At exit: stops the thread and waits for it.
    void Shutdown();
    // A library scan published its results: with "Measure new songs automatically" on, the new songs are queued.
    void OnLibraryScanned();
    // A video plays: the scan starts no new song until it ends.
    void SetVideoPlaying(bool playing);
    // From the stores' timer, and at exit: the values are written every 10 s, the last ones at once.
    void Flush(bool periodic);

    // The result of a single song's scan (the player menu's "Scan loudness").
    void Keep(const std::wstring& path, double lufs);
    // What levels the song that plays: its own value, or its album's (audio.loudnessFor). `force`: also
    // when the gain stays what it was (a new song), else it is applied only when it changes.
    void ApplyToPlayer(const std::wstring& path, bool force = true);

    // "1,240 of 3,880 songs measured".
    std::wstring StatusText();

    Signal<> changed;  // the scan started, moved on or ended; the library changed

private:
    LoudnessScan() = default;
    void OnResult(audio::LoudnessJobResult r);
    void OnEnd(bool completed);
    void Recount();
    std::optional<double> AlbumValue(const std::wstring& path);

    library::LoudnessStore store_;
    std::unique_ptr<audio::LoudnessBatch> batch_;
    library::LoudnessTally tally_;  // the library as a whole; valid when tallyValid_
    bool tallyValid_ = false;
    bool automatic_ = false;
    // Songs that took too long in this session (PathKey): not kept as "cannot be measured", so the automatic scan that
    // follows a scan must leave them alone or it would try them again at once, for ever. A scan the person starts
    // tries them again, and so does the next session.
    std::set<std::wstring> timedOut_;
    bool stopping_ = false;
    bool videoPlaying_ = false;
    size_t done_ = 0, total_ = 0;  // songs of this run
    double audioSeconds_ = 0, workSeconds_ = 0;
    std::chrono::steady_clock::time_point began_;
    std::optional<double> applied_;  // the loudness the gain of the playing song was last made from
};

}  // namespace app
