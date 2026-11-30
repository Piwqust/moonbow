#pragma once
// The colorist's grade (app/player/GradeView): primary corrections as a grading suite's Color page
// has them, then custom curves. Pure computation, no Windows or UI, safe on any thread.
//
// The picture is graded on the GPU by res/shaders/moonbow-grade.glsl at mpv's MAIN hook (R'G'B' in
// the video's own transfer, after an input LUT, before scaling). Apply() here is the same math on the
// CPU: it exports the grade as a .cube LUT and keeps the shader honest in the tests. Change both
// together.
//
// Order, per pixel (values 0..1, gamma-encoded):
//   1. Offset   c += offset
//   2. Lift     c += lift * (1 - c)         blacks move, white stays
//   3. Gain     c *= 1 + gain               white moves, black stays
//   4. Gamma    c = c ^ 2^(-2 * gamma)      the middle moves, black and white stay
//   5. Contrast c = (c - pivot) * contrast + pivot
//   6. Temperature and tint: gains on R, G, B
//   7. Hue and saturation: the chroma (Cb, Cr) turned and scaled, luma kept
//   8. Curves: Y on every channel, then R, G, B on their own
//   9. Clamped to 0..1
// Each wheel has a colour part (r, g, b: a shift with no change of luma) and a master (y) added to all three.

#include <array>
#include <string>
#include <vector>

namespace grade {

struct Wheel {
    float r = 0, g = 0, b = 0, y = 0;
    bool Neutral() const { return r == 0 && g == 0 && b == 0 && y == 0; }
    float R() const { return r + y; }
    float G() const { return g + y; }
    float B() const { return b + y; }
};

struct CurvePoint {
    float x, y;
};

// A curve through its points (x sorted, 0..1); fewer than two points or the diagonal alone mean no change.
using Curve = std::vector<CurvePoint>;

inline constexpr int kCurveSamples = 17;  // the shader reads a curve as this many evenly spaced samples
using CurveSamples = std::array<float, kCurveSamples>;

enum CurveChannel { kCurveY, kCurveR, kCurveG, kCurveB, kCurveCount };

struct Grade {
    Wheel lift, gamma, gain, offset;
    float contrast = 1, pivot = 0.435f;  // pivot: the level contrast turns around (Resolve's default)
    float saturation = 1;                // 0 grey .. 2
    float hue = 0;                       // degrees the chroma turns
    float temperature = 0, tint = 0;     // -100 .. 100: blue .. orange, green .. magenta
    Curve curves[kCurveCount];
    float kr = 0.2126f, kb = 0.0722f;    // luma weights for saturation and hue (the scopes' matrix)

    bool Neutral() const;
};

// A curve's points as a smooth, monotone-preserving spline (Fritsch-Carlson), sampled at kCurveSamples.
CurveSamples SampleCurve(const Curve& curve);
bool CurveIsIdentity(const Curve& curve);
// The value of sampled curve at x (0..1): Catmull-Rom between the samples, as the shader does.
float EvalSamples(const CurveSamples& s, float x);

// Everything Apply needs, prepared once (the curves sampled).
struct Prepared {
    Grade g;
    CurveSamples curve[kCurveCount];
    bool curveOn[kCurveCount] = {};
};
Prepared Prepare(const Grade& g);
void Apply(const Prepared& p, float rgb[3]);

// White balance from a picked point, as a grading suite's picker on the gain wheel: the gain that
// makes the point neutral (R = G = B) at the luma it has after the grade. `picked` is R'G'B' there,
// on the graded picture (`graded`) or before the grade. The colour part keeps no luma of its own (the
// wheel's point shows only the tint): that luma goes to the master. False for a point too dark or
// clipped to tell its colour.
bool BalanceGain(const Grade& g, const float picked[3], bool graded, Wheel* out);

// "r,g,b,y" <-> Wheel; "x,y;x,y;..." <-> Curve (empty for the two ends on the diagonal). Bad text
// gives the neutral value.
std::string FormatWheel(const Wheel& w);
Wheel ParseWheel(const std::string& text);
std::string FormatCurve(const Curve& c);
Curve ParseCurve(const std::string& text);

// The shader's options ("name=value,..."): every parameter of moonbow-grade.glsl. `split` 0..1 shows
// the picture as it was left of that share of the width (0: graded everywhere).
std::string ShaderOpts(const Grade& g, double split, double outScale = 1.0);

// The grade as an Adobe/Resolve .cube 3D LUT of `size`^3 entries (33 is the usual size).
std::string CubeText(const Grade& g, int size, const std::string& title);

}  // namespace grade
