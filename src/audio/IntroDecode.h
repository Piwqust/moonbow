#pragma once
// The sound the intro finder fingerprints (app/player/IntroFinder.h): the opening minutes of an episode,
// or its last ones for the credits, decoded by an isolated libmpv. It runs in the background worker
// (audio/WorkerMain.cpp) and, where that cannot start, in the player itself.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct MpvApi;

namespace audio::intro {

inline constexpr double kScanSeconds = 600;  // the intro is in the first 10 minutes...
inline constexpr double kScanShare = 0.45;   // ...and in the first half: shared end credits are not it
inline constexpr double kScanAtLeast = 180;  // short episodes: their first three minutes all the same

// The opening minutes (the last ones when `credits`) as mono 16-bit samples at kRate, decoded faster than
// real time (as audio/TrackWave does for songs); empty when the file could not be read or `cancelled`
// said so (it is asked every 0.2 s; it may be empty). `offset` is where those samples start in the file.
std::vector<int16_t> DecodeWindow(const MpvApi& api, const std::wstring& path, bool credits,
                                  const std::function<bool()>& cancelled, double* offset);

}  // namespace audio::intro
