#include "audio/LoudnessBatch.h"

#include "MpvApi.h"
#include "Util.h"
#include "audio/WorkerClient.h"

#include <windows.h>

#include <chrono>

namespace audio {

LoudnessBatch::LoudnessBatch(std::vector<library::LoudnessJob> jobs, bool yield,
                             std::function<void(LoudnessJobResult)> onResult, std::function<void(bool)> onEnd,
                             bool useWorker)
    : jobs_(std::move(jobs)), onResult_(std::move(onResult)), onEnd_(std::move(onEnd)), useWorker_(useWorker),
      yield_(yield) {
    thread_ = std::thread([this] { Run(); });
}

LoudnessBatch::~LoudnessBatch() {
    Stop();
    if (thread_.joinable()) thread_.join();
}

void LoudnessBatch::Stop() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
}

void LoudnessBatch::SetYield(bool yield) {
    {
        std::lock_guard lock(mutex_);
        yield_ = yield;
    }
    wake_.notify_all();
}

void LoudnessBatch::Run() {
    // Background mode: this thread gives way to everything else, on the disk too. The decoding itself is
    // done by the worker process (audio/WorkerClient.h), which is in that mode as a whole. Where no worker
    // can start it runs here, in mpv's own threads, which do not inherit it: the rest between songs keeps
    // them to half a core.
    const bool background = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN) != 0;
    bool completed = true;
    {
        worker::Client worker;  // no process until the first song
        bool useWorker = useWorker_;
        MpvApi api;  // the player's own libmpv, loaded only if a song is measured here
        bool apiLoaded = false;
        const worker::Cancel cancelled = [this] { return stop_.load(); };
        auto measure = [&](const library::LoudnessJob& job) {
            LoudnessResult result;
            if (useWorker) {
                if (worker.Loudness(job.path, job.seconds, cancelled, &result)) return result;
                useWorker = false;  // none can run here: the rest of the run is done here too
            }
            std::wstring error;
            if (!apiLoaded) apiLoaded = api.Load(ExeDir() + L"libmpv-2.dll", &error);
            if (!apiLoaded) {
                completed = false;
                return result;
            }
            return ScanFileLoudness(api, job.path, &stop_);
        };
        for (const library::LoudnessJob& job : jobs_) {
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [this] { return !yield_ || stop_; });
            }
            if (stop_) {
                completed = false;
                break;
            }
            const auto began = std::chrono::steady_clock::now();
            LoudnessJobResult out{job, measure(job), 0};
            if (!completed) break;
            // Not every failure is the file's: the first song of a process sometimes fails to start (seen about
            // one run in three). Once more before it is kept as not measurable; not after a long wait, and not
            // after a time-out, which is not kept as a verdict on the song at all (LoudnessScan::OnResult).
            if (!out.result.ok && !out.result.transient && !stop_ &&
                std::chrono::steady_clock::now() - began < std::chrono::seconds(30))
                out.result = measure(job);
            if (!completed) break;
            const auto worked = std::chrono::steady_clock::now() - began;
            if (stop_) {  // cut short: no result
                completed = false;
                break;
            }
            out.workSeconds = std::chrono::duration<double>(worked).count();
            onResult_(std::move(out));
            std::unique_lock lock(mutex_);
            wake_.wait_for(lock, worked, [this] { return stop_.load(); });  // rest as long as it worked
        }
    }  // the worker is gone before the end is announced: the UI thread joins this thread then
    if (background) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    onEnd_(completed && !stop_);
}

}  // namespace audio
