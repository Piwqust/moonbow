#include "video/Grade.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace grade {

namespace {

constexpr float kPi = 3.14159265358979f;

// Catmull-Rom through four neighbouring samples, t in 0..1 between b and c.
float CatmullRom(float a, float b, float c, float d, float t) {
    const float t2 = t * t, t3 = t2 * t;
    return 0.5f * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t2 + (3 * b - 3 * c + d - a) * t3);
}

std::string Num(double v) {
    char t[32];
    snprintf(t, sizeof t, "%.5g", std::fabs(v) < 1e-7 ? 0.0 : v);
    return t;
}

}  // namespace

bool Grade::Neutral() const {
    if (!lift.Neutral() || !gamma.Neutral() || !gain.Neutral() || !offset.Neutral()) return false;
    if (contrast != 1 || saturation != 1 || hue != 0 || temperature != 0 || tint != 0) return false;
    for (const Curve& c : curves)
        if (!CurveIsIdentity(c)) return false;
    return true;
}

bool CurveIsIdentity(const Curve& curve) {
    if (curve.size() < 2) return true;
    for (const CurvePoint& p : curve)
        if (std::fabs(p.x - p.y) > 1e-4f) return false;
    return true;
}

CurveSamples SampleCurve(const Curve& in) {
    CurveSamples out{};
    for (int i = 0; i < kCurveSamples; ++i) out[static_cast<size_t>(i)] = static_cast<float>(i) / (kCurveSamples - 1);
    if (CurveIsIdentity(in)) return out;
    Curve pts = in;
    std::sort(pts.begin(), pts.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
    // Points on the same x: the later one wins.
    Curve clean;
    for (const CurvePoint& p : pts) {
        const CurvePoint q{std::clamp(p.x, 0.0f, 1.0f), std::clamp(p.y, 0.0f, 1.0f)};
        if (!clean.empty() && q.x - clean.back().x < 1e-4f) clean.back() = q;
        else clean.push_back(q);
    }
    const size_t n = clean.size();
    if (n == 1) {
        out.fill(clean[0].y);
        return out;
    }
    // Fritsch-Carlson: secants, then tangents limited so the curve never overshoots its points.
    std::vector<float> d(n - 1), m(n);
    for (size_t i = 0; i + 1 < n; ++i) d[i] = (clean[i + 1].y - clean[i].y) / (clean[i + 1].x - clean[i].x);
    m[0] = d[0];
    m[n - 1] = d[n - 2];
    for (size_t i = 1; i + 1 < n; ++i) m[i] = d[i - 1] * d[i] <= 0 ? 0.0f : (d[i - 1] + d[i]) / 2;
    for (size_t i = 0; i + 1 < n; ++i) {
        if (d[i] == 0) {
            m[i] = m[i + 1] = 0;
            continue;
        }
        const float a = m[i] / d[i], b = m[i + 1] / d[i], s = a * a + b * b;
        if (s > 9) {
            const float t = 3 / std::sqrt(s);
            m[i] = t * a * d[i];
            m[i + 1] = t * b * d[i];
        }
    }
    for (int k = 0; k < kCurveSamples; ++k) {
        const float x = static_cast<float>(k) / (kCurveSamples - 1);
        float y;
        if (x <= clean.front().x) {
            y = clean.front().y;
        } else if (x >= clean.back().x) {
            y = clean.back().y;
        } else {
            size_t i = 0;
            while (i + 2 < n && x > clean[i + 1].x) ++i;
            const float h = clean[i + 1].x - clean[i].x, t = (x - clean[i].x) / h;
            const float t2 = t * t, t3 = t2 * t;
            y = (2 * t3 - 3 * t2 + 1) * clean[i].y + (t3 - 2 * t2 + t) * h * m[i] + (-2 * t3 + 3 * t2) * clean[i + 1].y +
                (t3 - t2) * h * m[i + 1];
        }
        out[static_cast<size_t>(k)] = std::clamp(y, 0.0f, 1.0f);
    }
    return out;
}

float EvalSamples(const CurveSamples& s, float x) {
    const float pos = std::clamp(x, 0.0f, 1.0f) * (kCurveSamples - 1);
    const int i = std::min(kCurveSamples - 2, static_cast<int>(pos));
    const float t = pos - static_cast<float>(i);
    auto at = [&s](int k) { return s[static_cast<size_t>(std::clamp(k, 0, kCurveSamples - 1))]; };
    return CatmullRom(at(i - 1), at(i), at(i + 1), at(i + 2), t);
}

Prepared Prepare(const Grade& g) {
    Prepared p;
    p.g = g;
    for (int c = 0; c < kCurveCount; ++c) {
        p.curveOn[c] = !CurveIsIdentity(g.curves[c]);
        p.curve[c] = SampleCurve(g.curves[c]);
    }
    return p;
}

void Apply(const Prepared& p, float rgb[3]) {
    const Grade& g = p.g;
    const float lift[3] = {g.lift.R(), g.lift.G(), g.lift.B()};
    const float gamma[3] = {g.gamma.R(), g.gamma.G(), g.gamma.B()};
    const float gain[3] = {g.gain.R(), g.gain.G(), g.gain.B()};
    const float offset[3] = {g.offset.R(), g.offset.G(), g.offset.B()};
    for (int i = 0; i < 3; ++i) {
        float c = rgb[i] + offset[i];
        c += lift[i] * (1 - c);
        c *= 1 + gain[i];
        if (c > 0) c = std::pow(c, std::exp2(-2 * gamma[i]));
        c = (c - g.pivot) * g.contrast + g.pivot;
        rgb[i] = c;
    }
    const float t = g.temperature / 100, u = g.tint / 100;
    rgb[0] *= 1 + 0.25f * t;
    rgb[2] *= 1 - 0.25f * t;
    rgb[1] *= 1 - 0.25f * u;
    if (g.saturation != 1 || g.hue != 0) {
        const float kg = 1 - g.kr - g.kb;
        const float y = g.kr * rgb[0] + kg * rgb[1] + g.kb * rgb[2];
        const float cb = (rgb[2] - y) / (2 * (1 - g.kb)), cr = (rgb[0] - y) / (2 * (1 - g.kr));
        const float a = g.hue * kPi / 180, cs = std::cos(a), sn = std::sin(a);
        const float cb2 = (cb * cs - cr * sn) * g.saturation, cr2 = (cb * sn + cr * cs) * g.saturation;
        rgb[0] = y + 2 * (1 - g.kr) * cr2;
        rgb[2] = y + 2 * (1 - g.kb) * cb2;
        rgb[1] = (y - g.kr * rgb[0] - g.kb * rgb[2]) / kg;
    }
    for (int i = 0; i < 3; ++i) {
        float c = std::clamp(rgb[i], 0.0f, 1.0f);
        if (p.curveOn[kCurveY]) c = EvalSamples(p.curve[kCurveY], c);
        if (p.curveOn[kCurveR + i]) c = EvalSamples(p.curve[kCurveR + i], c);
        rgb[i] = std::clamp(c, 0.0f, 1.0f);
    }
}

namespace {

// Newton steps for x in lo..hi with f(x) = target, the Jacobian by differences.
template <class F>
void Solve3(F f, const float target[3], float x[3], float lo, float hi) {
    auto miss = [&](const float at[3], float y[3]) {
        f(at, y);
        return std::fabs(target[0] - y[0]) + std::fabs(target[1] - y[1]) + std::fabs(target[2] - y[2]);
    };
    float y[3];
    float err = miss(x, y);
    for (int it = 0; it < 40 && err > 1e-6f; ++it) {
        float j[3][3];  // j[row][col] = d y[row] / d x[col]
        for (int c = 0; c < 3; ++c) {
            float x2[3] = {x[0], x[1], x[2]}, y2[3];
            const float h = x[c] + 1e-3f <= hi ? 1e-3f : -1e-3f;
            x2[c] += h;
            f(x2, y2);
            for (int r = 0; r < 3; ++r) j[r][c] = (y2[r] - y[r]) / h;
        }
        const float det = j[0][0] * (j[1][1] * j[2][2] - j[1][2] * j[2][1]) - j[0][1] * (j[1][0] * j[2][2] - j[1][2] * j[2][0]) +
                          j[0][2] * (j[1][0] * j[2][1] - j[1][1] * j[2][0]);
        if (std::fabs(det) < 1e-9f) return;
        float d[3];
        for (int c = 0; c < 3; ++c) {  // Cramer: column c replaced by the error
            float m[3][3];
            for (int r = 0; r < 3; ++r)
                for (int k = 0; k < 3; ++k) m[r][k] = k == c ? target[r] - y[r] : j[r][k];
            d[c] = (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                    m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0])) /
                   det;
        }
        // Shorter steps until the miss shrinks: a full one can land where the grade clips and nothing moves.
        float x2[3], y2[3], err2 = err;
        for (float k = 1; err2 >= err; k /= 2) {
            if (k < 1e-3f) return;
            for (int c = 0; c < 3; ++c) x2[c] = std::clamp(x[c] + k * d[c], lo, hi);
            err2 = miss(x2, y2);
        }
        for (int c = 0; c < 3; ++c) x[c] = x2[c], y[c] = y2[c];
        err = err2;
    }
}

}  // namespace

bool BalanceGain(const Grade& g, const float picked[3], bool graded, Wheel* out) {
    const float kg = 1 - g.kr - g.kb;
    auto luma = [&](const float c[3]) { return g.kr * c[0] + kg * c[1] + g.kb * c[2]; };
    if (luma(picked) < 0.02f || std::max({picked[0], picked[1], picked[2]}) > 0.995f) return false;
    const Prepared p = Prepare(g);
    // The picture before the grade under the point.
    float src[3] = {picked[0], picked[1], picked[2]};
    float now[3] = {src[0], src[1], src[2]};
    Apply(p, now);
    if (graded) {
        auto apply = [&p](const float x[3], float y[3]) { y[0] = x[0], y[1] = x[1], y[2] = x[2], Apply(p, y); };
        // Newton from the nearest point of a coarse grid that the grade does not clip: on a clipped
        // channel nothing moves, and the picked colour itself can start there.
        float best = 1e9f;
        for (int i = 0; i < 9 * 9 * 9; ++i) {
            const float x[3] = {(i % 9) / 8.0f, (i / 9 % 9) / 8.0f, (i / 81) / 8.0f};
            float y[3];
            apply(x, y);
            if (std::min({y[0], y[1], y[2]}) <= 0 || std::max({y[0], y[1], y[2]}) >= 1) continue;
            const float d = std::fabs(y[0] - picked[0]) + std::fabs(y[1] - picked[1]) + std::fabs(y[2] - picked[2]);
            if (d < best) best = d, src[0] = x[0], src[1] = x[1], src[2] = x[2];
        }
        Solve3(apply, picked, src, 0, 1);
        apply(src, now);
        // No colour the grade turns into this one (a stale frame of another grade).
        if (std::fabs(now[0] - picked[0]) + std::fabs(now[1] - picked[1]) + std::fabs(now[2] - picked[2]) > 0.02f) return false;
    }
    const float t = luma(now), target[3] = {t, t, t};
    // The gain of each channel (1 + gain) that lands the point on grey at that luma.
    float m[3] = {1 + g.gain.R(), 1 + g.gain.G(), 1 + g.gain.B()};
    Grade trial = g;
    Solve3(
        [&](const float x[3], float y[3]) {
            trial.gain = {x[0] - 1, x[1] - 1, x[2] - 1, 0};
            Prepared q = Prepare(trial);
            y[0] = src[0], y[1] = src[1], y[2] = src[2];
            Apply(q, y);
        },
        target, m, 0.05f, 8.0f);
    trial.gain = {m[0] - 1, m[1] - 1, m[2] - 1, 0};
    float check[3] = {src[0], src[1], src[2]};
    Apply(Prepare(trial), check);
    if (std::fabs(check[0] - check[1]) > 0.01f || std::fabs(check[2] - check[1]) > 0.01f) return false;
    // The colour part's luma (BT.709, as the wheels draw it) moved into the master.
    Wheel w;
    w.y = g.gain.y;
    w.r = m[0] - 1 - w.y, w.g = m[1] - 1 - w.y, w.b = m[2] - 1 - w.y;
    const float l = 0.2126f * w.r + 0.7152f * w.g + 0.0722f * w.b;
    w.r -= l, w.g -= l, w.b -= l, w.y += l;
    *out = w;
    return true;
}

std::string FormatWheel(const Wheel& w) {
    return Num(w.r) + "," + Num(w.g) + "," + Num(w.b) + "," + Num(w.y);
}

Wheel ParseWheel(const std::string& text) {
    float v[4] = {};
    const char* s = text.c_str();
    for (int i = 0; i < 4; ++i) {
        char* end = nullptr;
        const double d = std::strtod(s, &end);
        if (end == s || !std::isfinite(d)) return {};
        v[i] = static_cast<float>(std::clamp(d, -4.0, 4.0));
        s = end;
        if (i < 3) {
            if (*s != ',') return {};
            ++s;
        }
    }
    return {v[0], v[1], v[2], v[3]};
}

std::string FormatCurve(const Curve& c) {
    // Points on the diagonal are kept while there are more than the two ends: a point just added
    // (on the curve, so on the diagonal at first) is about to be dragged.
    if (c.size() <= 2 && CurveIsIdentity(c)) return {};
    std::string out;
    for (const CurvePoint& p : c) out += (out.empty() ? "" : ";") + Num(p.x) + "," + Num(p.y);
    return out;
}

Curve ParseCurve(const std::string& text) {
    Curve c;
    const char* s = text.c_str();
    while (*s) {
        char* end = nullptr;
        const double x = std::strtod(s, &end);
        if (end == s || *end != ',') return {};
        s = end + 1;
        const double y = std::strtod(s, &end);
        if (end == s || !std::isfinite(x) || !std::isfinite(y)) return {};
        c.push_back({static_cast<float>(std::clamp(x, 0.0, 1.0)), static_cast<float>(std::clamp(y, 0.0, 1.0))});
        s = end;
        if (*s == ';') ++s;
        else if (*s) return {};
        if (c.size() > 16) break;  // the editor never makes more
    }
    std::sort(c.begin(), c.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
    return c;
}

std::string ShaderOpts(const Grade& g, double split, double outScale) {
    std::string o;
    auto add = [&o](const std::string& name, double v) { o += (o.empty() ? "" : ",") + name + "=" + Num(v); };
    const struct {
        const char* name;
        const Wheel& w;
    } wheels[] = {{"lift", g.lift}, {"gamma", g.gamma}, {"gain", g.gain}, {"offset", g.offset}};
    for (const auto& [name, w] : wheels) {
        const std::string base = std::string("moonbow_") + name + "_";
        add(base + "r", w.R());
        add(base + "g", w.G());
        add(base + "b", w.B());
    }
    add("moonbow_contrast", g.contrast);
    add("moonbow_pivot", g.pivot);
    add("moonbow_sat", g.saturation);
    add("moonbow_hue", g.hue * kPi / 180);
    add("moonbow_temp", g.temperature / 100);
    add("moonbow_tint", g.tint / 100);
    add("moonbow_g_kr", g.kr);
    add("moonbow_g_kb", g.kb);
    add("moonbow_split", split);
    add("moonbow_g_out", outScale);
    const char* names[kCurveCount] = {"cy", "cr", "cg", "cb"};
    for (int c = 0; c < kCurveCount; ++c) {
        const bool on = !CurveIsIdentity(g.curves[c]);
        add(std::string("moonbow_") + names[c] + "_on", on ? 1 : 0);
        if (!on) continue;  // the defaults are the diagonal
        const CurveSamples s = SampleCurve(g.curves[c]);
        for (int k = 0; k < kCurveSamples; ++k)
            add(std::string("moonbow_") + names[c] + std::to_string(k), s[static_cast<size_t>(k)]);
    }
    return o;
}

std::string CubeText(const Grade& g, int size, const std::string& title) {
    size = std::clamp(size, 2, 129);
    const Prepared p = Prepare(g);
    std::string out = "TITLE \"" + title + "\"\n";
    out += "# Made by Moonbow: a grade on R'G'B' in the video's own transfer (0..1).\n";
    out += "LUT_3D_SIZE " + std::to_string(size) + "\nDOMAIN_MIN 0.0 0.0 0.0\nDOMAIN_MAX 1.0 1.0 1.0\n";
    out.reserve(out.size() + static_cast<size_t>(size) * size * size * 28);
    char line[64];
    // Red changes fastest, then green, then blue.
    for (int b = 0; b < size; ++b)
        for (int gg = 0; gg < size; ++gg)
            for (int r = 0; r < size; ++r) {
                float c[3] = {static_cast<float>(r) / (size - 1), static_cast<float>(gg) / (size - 1),
                              static_cast<float>(b) / (size - 1)};
                Apply(p, c);
                snprintf(line, sizeof line, "%.6f %.6f %.6f\n", c[0], c[1], c[2]);
                out += line;
            }
    return out;
}

}  // namespace grade
