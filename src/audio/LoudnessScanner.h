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
};

LoudnessResult ScanFileLoudness(const MpvApi& api, const std::wstring& path,
                                const std::atomic<bool>* cancel = nullptr);

}  // namespace audio
