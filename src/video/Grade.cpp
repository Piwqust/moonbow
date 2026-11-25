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

std::string ShaderOpts(const Grade& g, double split) {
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
