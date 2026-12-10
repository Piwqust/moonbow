#pragma once
// Intros and end credits found by sound (playback.findIntros, on by default): for an episode
// without an intro (credits) chapter, the opening (last) minutes of it and of a neighbouring
// episode (the next one, else the one before) are decoded by a helper mpv on a worker,
// fingerprinted and compared (audio/IntroPrint.h). The stretch they share is the intro (the
// credits) of both, and "Skip intro" ("Skip credits") offers it.
//
// - Everything stays on this computer. Results are kept in <data>\intros.json (per file, with its
//   size, so a replaced file is looked at again); "none" is kept too.
// - One comparison at a time, at below-normal priority; a file's print is reused for the next
//   episode's comparison.
// - A scan starts only after two minutes of playback without a stall, or on a pause; never for
//   files on the network.
//
// UI thread only (the worker is internal).
#include <optional>
#include <string>

namespace app::intros {

struct Range {
    double start = 0, end = 0;  // seconds
};

void Init();
void Shutdown();  // at exit, while libmpv is still there: stops the worker
void Clear();     // clears cached intro fingerprints and deletes intros.json
// The intro of a local episode, or nothing (none, not known yet, or the feature is off). The
// first ask starts the work; the skip button asks again as playback goes on.
std::optional<Range> Find(const std::wstring& path);
// The same for the end credits: where they start and end in this episode.
std::optional<Range> FindCredits(const std::wstring& path);

}  // namespace app::intros
