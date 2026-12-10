#pragma once
// Headless offline EBU R128 integrated loudness scanner using an isolated libmpv PCM pipeline
// feeding audio::LoudnessMeter. Non-destructive: nothing in the source media file is modified.

#include <atomic>
#include <string>

struct MpvApi;

namespace audio {

struct LoudnessResult {
    bool ok = false;
    double integratedLufs = -200.0;
    double rangeLu = 0.0;
    double peakDbfs = -200.0;
    double seconds = 0;  // of sound that was measured
    // Not ok, and not the file's doing: it took longer than it was given. Not kept as "cannot be measured" (the
    // song is tried again at the next scan).
    bool transient = false;
};

// `timeoutMs`: how long one song may take; 0 for no limit of its own (the background worker's client sets one).
LoudnessResult ScanFileLoudness(const MpvApi& api, const std::wstring& path,
                                const std::atomic<bool>* cancel = nullptr, unsigned timeoutMs = 180000);

}  // namespace audio
