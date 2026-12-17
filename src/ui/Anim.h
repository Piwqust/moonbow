#pragma once
#include <cstdint>

namespace ui {

enum class Ease : uint8_t { Out, InOut };

// A float that animates toward a target. While any AnimFloat is moving the
// host keeps rendering frames (vsync-paced); otherwise nothing ticks.
class AnimFloat {
public:
    enum class Impact : uint8_t { Layout, Paint };
    explicit AnimFloat(float v = 0, Impact impact = Impact::Layout) : value_(v), from_(v), to_(v), impact_(impact) {}
    ~AnimFloat();
    AnimFloat(const AnimFloat&) = delete;
    AnimFloat& operator=(const AnimFloat&) = delete;

    float Get() const { return value_; }
    float Target() const { return to_; }
    operator float() const { return value_; }

    void To(float target, float durationMs = 150, Ease ease = Ease::Out);
    void Set(float v);  // jump, no animation
    bool Active() const { return active_; }

    // Advance all animations, but only bump the layout generation for changes in geometry,
    // including the last step and steps taken while another window was painting.
    static uint64_t TickAll(double nowMs);
    static bool AnyActive();
    static double Now();
    // Windows "Animation effects" is off (Host reads it): every To() jumps to its target.
    static void SetReducedMotion(bool on);
    static bool ReducedMotion();

private:
    void Step(double nowMs);
    float value_, from_, to_;
    double start_ = 0;
    float duration_ = 0;
    Ease ease_ = Ease::Out;
    Impact impact_;
    bool active_ = false;
};

}  // namespace ui
