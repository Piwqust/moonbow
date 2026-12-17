#pragma once
#include <algorithm>
#include <cmath>

// How the picture follows the pointer while the seek bar is dragged (Player::SeekTimeline): exact
// frames while the hand is slow, keyframes while it outruns the decoder. Everything is in seconds.
struct ScrubPlan {
    static constexpr double kRest = 0.05;  // no move for this long: the hand has stopped

    double speed = 0;                 // of the pointer, seconds of video per second
    double cost[2] = {0.015, 0.060};  // what a keyframe seek [0] and an exact one [1] take in this file
    double keyGap = 2.5;              // between its keyframes: the furthest one lay before its target

    void Press(double now, double pos) {
        speed = 0;
        at_ = now;
        pos_ = pos;
    }
    void Move(double now, double pos) {
        if (pos == pos_) return;
        const double dt = std::max(now - at_, 1e-4);
        speed += (std::abs(pos - pos_) / dt - speed) * std::min(1.0, dt / 0.05);
        at_ = now;
        pos_ = pos;
    }
    bool Resting(double now) const { return now - at_ >= kRest; }
    // Keyframes only once the pointer passes a whole interval between them while one exact frame
    // decodes. Any slower, and the keyframe could lie behind the picture that is up already: it
    // would jump against the hand.
    bool Exact(double now) const { return Resting(now) || speed * (cost[1] - cost[0]) <= keyGap; }

    void Took(bool exact, double seconds) { cost[exact] += (seconds - cost[exact]) * 0.3; }
    void Landed(double before) { keyGap = std::max(keyGap, before); }

private:
    double at_ = 0, pos_ = 0;
};
