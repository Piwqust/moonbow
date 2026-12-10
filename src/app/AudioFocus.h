#pragma once
// "Pause when another app plays sound" (playback.pauseOnAudioFocus, off by default): a call, a video
// in a browser or any other app's sound pauses what Moonbow plays, and it goes on once that sound
// has stopped.
//
// - A thread of its own (COM, MTA) reads the audio sessions of the default playback devices through
//   WASAPI: a session of another process that is running and whose peak is above kPeakFloor counts
//   as sound. The thread starts the first time the setting is on and polls kPollMs only while Moonbow
//   plays or holds a pause; the rest of the time it waits on an event (no wake-ups).
// - Detector turns the readings into "started" (sound for kStartMs in a row: a notification ping is not
//   a call) and "stopped" (quiet for kQuietMs). Both are edges: sound that was going on when Moonbow
//   began to play, or that the person played over, pauses nothing.
// - Hold remembers that Moonbow paused it. Player::Touches() tells whether the person did anything
//   since (play, pause, seek, open, stop): then nothing resumes. Never a file that ended.
//
// UI thread only (the watcher thread is internal). Detector and Hold are pure and tested.

#include <cstdint>

namespace audiofocus {

inline constexpr float kPeakFloor = 0.002f;     // -54 dBFS: below it a stream is as good as silent
inline constexpr int kPollMs = 250;
inline constexpr int64_t kStartMs = 1200;       // sound this long (gaps of kGapMs inside) has started
inline constexpr int64_t kGapMs = 600;          // speech has pauses: a longer one starts the count again
inline constexpr int64_t kQuietMs = 2000;       // no sound this long: it has stopped
inline constexpr int64_t kOpenQuietMs = 6000;   // the same while an app's stream is still running (a lull in a call)

enum class Change { None, Started, Stopped };

class Detector {
public:
    // One reading of the other apps. `audible`: a session of another process is running and above
    // kPeakFloor. `open`: one is running, loud or not.
    Change Feed(int64_t nowMs, bool audible, bool open) {
        if (audible) {
            if (lastSound_ < 0 || nowMs - lastSound_ > kGapMs) runStart_ = nowMs;
            lastSound_ = nowMs;
        }
        switch (phase_) {
            case Phase::Unknown:
                // The first reading only says what is going on already.
                phase_ = audible || open ? Phase::Others : Phase::Quiet;
                if (open && !audible) lastSound_ = nowMs;
                return Change::None;
            case Phase::Quiet:
                if (!audible || nowMs - runStart_ < kStartMs) return Change::None;
                phase_ = Phase::Others;
                return Change::Started;
            case Phase::Others:
                if (audible || nowMs - lastSound_ < (open ? kOpenQuietMs : kQuietMs)) return Change::None;
                phase_ = Phase::Quiet;
                return Change::Stopped;
        }
        return Change::None;
    }
    // Moonbow stops looking (nothing plays): what is going on is read again when it looks again.
    void Reset() { *this = Detector(); }

private:
    enum class Phase { Unknown, Quiet, Others } phase_ = Phase::Unknown;
    int64_t runStart_ = 0;     // where the current run of sound began
    int64_t lastSound_ = -1;   // the latest reading with sound (or, at the start, a running stream)
};

// What Moonbow itself did about it.
struct Hold {
    bool held = false;
    uint32_t touches = 0;  // Player::Touches() right after Moonbow paused
};

// Only what plays is paused: not a paused file, not twice.
inline bool ShouldPause(const Hold& hold, bool playing) {
    return !hold.held && playing;
}

// Only what Moonbow paused, that nobody has touched since and that did not end.
inline bool ShouldResume(const Hold& hold, uint32_t touches, bool loaded, bool paused, bool ended) {
    return hold.held && touches == hold.touches && loaded && paused && !ended;
}

}  // namespace audiofocus

namespace app {

// At the start, once the window exists: follows playback.pauseOnAudioFocus and the player by itself.
void InitAudioFocus();
void ShutdownAudioFocus();  // at exit: ends the thread

}  // namespace app
