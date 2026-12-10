#include "audio/LoudnessBatch.h"

#include "MpvApi.h"
#include "Util.h"

#include <windows.h>

#include <chrono>

namespace audio {

LoudnessBatch::LoudnessBatch(std::vector<library::LoudnessJob> jobs, bool yield,
                             std::function<void(LoudnessJobResult)> onResult, std::function<void(bool)> onEnd)
    : jobs_(std::move(jobs)), onResult_(std::move(onResult)), onEnd_(std::move(onEnd)), yield_(yield) {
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
    // Background mode: this thread gives way to everything else, on the disk too. The decoding runs in
    // mpv's own threads, which do not inherit it: the rest between songs keeps them to half a core.
    const bool background = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN) != 0;
    // Its own libmpv: the player may not have started (lazy start) and is not disturbed.
    MpvApi api;
    std::wstring error;
    bool completed = api.Load(ExeDir() + L"libmpv-2.dll", &error);
    for (const library::LoudnessJob& job : jobs_) {
        if (!completed) break;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return !yield_ || stop_; });
        }
        if (stop_) {
            completed = false;
            break;
        }
        const auto began = std::chrono::steady_clock::now();
        LoudnessJobResult out{job, ScanFileLoudness(api, job.path, &stop_), 0};
        // Not every failure is the file's: the first song of a process sometimes fails to start (seen about
        // one run in three). Once more before it is kept as not measurable; not after a long wait.
        if (!out.result.ok && !stop_ && std::chrono::steady_clock::now() - began < std::chrono::seconds(30))
            out.result = ScanFileLoudness(api, job.path, &stop_);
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
    if (background) SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    onEnd_(completed && !stop_);
}

}  // namespace audio
