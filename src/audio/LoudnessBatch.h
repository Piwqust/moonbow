#pragma once
// Measures a list of music files one after another on its own thread, at background priority, for the
// loudness scan of the whole library (app/LoudnessScan). Each file is measured as ScanFileLoudness
// does it, in an isolated libmpv of its own; the player's libmpv is not used and nothing in the
// files is changed.

#include "audio/LoudnessScanner.h"
#include "library/LoudnessStore.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace audio {

struct LoudnessJobResult {
    library::LoudnessJob job;
    LoudnessResult result;     // !ok: the file could not be measured
    double workSeconds = 0;    // the time the measuring took
};

class LoudnessBatch {
public:
    // onResult runs on the worker thread for every file that was measured or failed (not for one a
    // Stop cut short); onEnd runs there last, with whether the list ran to its end. `yield`: wait
    // before the first file, see SetYield.
    LoudnessBatch(std::vector<library::LoudnessJob> jobs, bool yield, std::function<void(LoudnessJobResult)> onResult,
                  std::function<void(bool completed)> onEnd);
    ~LoudnessBatch();  // stops and waits
    LoudnessBatch(const LoudnessBatch&) = delete;
    LoudnessBatch& operator=(const LoudnessBatch&) = delete;

    // At once: the file in hand is dropped. Does not wait; onEnd follows within a fraction of a second.
    void Stop();
    // A video plays: no new file is started until it is false again. Costs nothing while waiting.
    void SetYield(bool yield);

private:
    void Run();

    const std::vector<library::LoudnessJob> jobs_;
    const std::function<void(LoudnessJobResult)> onResult_;
    const std::function<void(bool)> onEnd_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::atomic<bool> stop_{false};
    bool yield_ = false;  // guarded by mutex_
    std::thread thread_;
};

}  // namespace audio
