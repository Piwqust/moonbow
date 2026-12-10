#pragma once
// The decisions behind the hang watch (app/HangWatch.cpp) and the safe start (app/StartGuard.cpp), kept
// apart from the threads and files so tests can walk through them.

#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>

namespace app::stability {

// The watch asks the window a question and it answers or not. One miss can be a busy moment; two in a row (the
// second asked at once) are a hang. After a hang, the first answer is the recovery.
class HangDetector {
public:
    enum class Event { None, Hung, Recovered };
    static constexpr int kMissesForHang = 2;

    Event Feed(bool answered) {
        if (answered) {
            misses_ = 0;
            if (!hung_) return Event::None;
            hung_ = false;
            return Event::Recovered;
        }
        if (++misses_ >= kMissesForHang && !hung_) {
            hung_ = true;
            return Event::Hung;
        }
        return Event::None;
    }
    // After a miss the next question follows at once, so a hang is confirmed in about two probe times.
    bool Missing() const { return misses_ > 0; }

private:
    int misses_ = 0;
    bool hung_ = false;
};

// Two starts that never got as far as the window being up in a row make the next one a safe start.
constexpr int kUnfinishedStartsForSafe = 2;
enum class StartMode { Normal, Safe };

inline StartMode DecideStart(int unfinished, bool forced) {
    return forced || unfinished >= kUnfinishedStartsForSafe ? StartMode::Safe : StartMode::Normal;
}

// The count in the marker file: a small decimal; anything else (a torn write, a stray byte) is 0.
inline int ParseStartCount(std::string_view text) {
    int n = 0, digits = 0;
    for (char c : text) {
        if (c < '0' || c > '9') break;
        n = n * 10 + (c - '0');
        if (++digits > 4) return 0;
    }
    return digits ? n : 0;
}

}  // namespace app::stability
