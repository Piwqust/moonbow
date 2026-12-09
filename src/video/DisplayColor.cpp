#include "video/DisplayColor.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace displaycolor {

namespace {

// --- geometry in xy ------------------------------------------------------------------------------

struct P {
    double x, y;
};

// Which side of the line a -> b the point p is on (positive: left).
double Side(P a, P b, P p) {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

double PolygonArea(const std::vector<P>& poly) {
    double s = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const P a = poly[i], b = poly[(i + 1) % poly.size()];
        s += a.x * b.y - b.x * a.y;
    }
    return std::abs(s) / 2;
}

std::array<P, 3> Triangle(const Gamut& g) {
    return {{{g.r.x, g.r.y}, {g.g.x, g.g.y}, {g.b.x, g.b.y}}};
}

// Sutherland-Hodgman: the part of `subject` inside the triangle `clip`.
std::vector<P> ClipTo(std::vector<P> subject, const std::array<P, 3>& clip) {
    const double sign = Side(clip[0], clip[1], clip[2]) > 0 ? 1 : -1;
    for (int i = 0; i < 3 && !subject.empty(); ++i) {
        const P a = clip[i], b = clip[(i + 1) % 3];
        std::vector<P> in;
        in.swap(subject);
        for (size_t j = 0; j < in.size(); ++j) {
            const P p = in[j], q = in[(j + 1) % in.size()];
            const double sp = sign * Side(a, b, p), sq = sign * Side(a, b, q);
            if ((sp >= 0) != (sq >= 0)) {
                const double t = sp / (sp - sq);
                subject.push_back({p.x + t * (q.x - p.x), p.y + t * (q.y - p.y)});
            }
            if (sq >= 0) subject.push_back(q);
        }
    }
    return subject;
}

// --- 3x3 colour matrices ---------------------------------------------------------------------------

using V3 = std::array<double, 3>;
using M3 = std::array<double, 9>;  // row-major

V3 Mul(const M3& m, const V3& v) {
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2],
            m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}

M3 Mul(const M3& a, const M3& b) {
    M3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) r[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j];
    return r;
}

M3 Inverse(const M3& m) {
    const double c0 = m[4] * m[8] - m[5] * m[7], c1 = m[5] * m[6] - m[3] * m[8], c2 = m[3] * m[7] - m[4] * m[6];
    const double det = m[0] * c0 + m[1] * c1 + m[2] * c2;
    const double d = det != 0 ? 1 / det : 0;
    return {c0 * d, (m[2] * m[7] - m[1] * m[8]) * d, (m[1] * m[5] - m[2] * m[4]) * d,
            c1 * d, (m[0] * m[8] - m[2] * m[6]) * d, (m[2] * m[3] - m[0] * m[5]) * d,
            c2 * d, (m[1] * m[6] - m[0] * m[7]) * d, (m[0] * m[4] - m[1] * m[3]) * d};
}

V3 XyzOf(Xy c) {
    return {c.x / c.y, 1.0, (1 - c.x - c.y) / c.y};
}

// Linear RGB of a display with these primaries to XYZ, scaled so that RGB (1, 1, 1) is the white point at Y = 1.
M3 RgbToXyz(const Gamut& g) {
    const V3 r = XyzOf(g.r), gr = XyzOf(g.g), b = XyzOf(g.b);
    const M3 primaries = {r[0], gr[0], b[0], r[1], gr[1], b[1], r[2], gr[2], b[2]};
    const V3 s = Mul(Inverse(primaries), XyzOf(g.w));
    return {primaries[0] * s[0], primaries[1] * s[1], primaries[2] * s[2], primaries[3] * s[0], primaries[4] * s[1],
            primaries[5] * s[2], primaries[6] * s[0], primaries[7] * s[1], primaries[8] * s[2]};
}

constexpr V3 kD50 = {0.9642, 1.0, 0.8249};

// Bradford chromatic adaptation from a white to D50, the ICC profile connection space's white.
M3 AdaptToD50(const V3& white) {
    const M3 bradford = {0.8951, 0.2664, -0.1614, -0.7502, 1.7135, 0.0367, 0.0389, -0.0685, 1.0296};
    const V3 s = Mul(bradford, white), d = Mul(bradford, kD50);
    const M3 scale = {d[0] / s[0], 0, 0, 0, d[1] / s[1], 0, 0, 0, d[2] / s[2]};
    return Mul(Inverse(bradford), Mul(scale, bradford));
}

// --- ICC bytes ------------------------------------------------------------------------------------------

void U32(std::vector<uint8_t>& o, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) o.push_back(static_cast<uint8_t>(v >> s));
}

void U16(std::vector<uint8_t>& o, uint32_t v) {
    o.push_back(static_cast<uint8_t>(v >> 8));
    o.push_back(static_cast<uint8_t>(v));
}

void S15(std::vector<uint8_t>& o, double v) {
    U32(o, static_cast<uint32_t>(static_cast<int32_t>(std::lround(v * 65536.0))));
}

void Sig(std::vector<uint8_t>& o, const char* s) {
    o.insert(o.end(), s, s + 4);
}

void Pad4(std::vector<uint8_t>& o) {
    while (o.size() % 4) o.push_back(0);
}

std::vector<uint8_t> XyzTag(const V3& v) {
    std::vector<uint8_t> t;
    Sig(t, "XYZ ");
    U32(t, 0);
    for (double c : v) S15(t, c);
    return t;
}

std::vector<uint8_t> TextTag(const std::string& s) {
    std::vector<uint8_t> t;
    Sig(t, "text");
    U32(t, 0);
    t.insert(t.end(), s.begin(), s.end());
    t.push_back(0);
    Pad4(t);
    return t;
}

// textDescriptionType: ASCII, and empty Unicode and Macintosh parts.
std::vector<uint8_t> DescTag(const std::string& s) {
    std::vector<uint8_t> t;
    Sig(t, "desc");
    U32(t, 0);
    U32(t, static_cast<uint32_t>(s.size() + 1));
    t.insert(t.end(), s.begin(), s.end());
    t.push_back(0);
    U32(t, 0);  // Unicode language code
    U32(t, 0);  // Unicode count
    U16(t, 0);  // ScriptCode code
    t.push_back(0);  // ScriptCode count
    t.insert(t.end(), 67, 0);
    Pad4(t);
    return t;
}

constexpr int kCurvePoints = 1024;

std::vector<uint8_t> CurveTag(Curve curve) {
    std::vector<uint8_t> t;
    Sig(t, "curv");
    U32(t, 0);
    U32(t, kCurvePoints);
    for (int i = 0; i < kCurvePoints; ++i) {
        const double v = CurveEotf(curve, i / static_cast<double>(kCurvePoints - 1));
        U16(t, static_cast<uint32_t>(std::lround(std::clamp(v, 0.0, 1.0) * 65535.0)));
    }
    Pad4(t);
    return t;
}

// --- EDID ---------------------------------------------------------------------------------------------

double Chroma(uint8_t high, uint8_t low, int shift) {
    return ((high << 2) | ((low >> shift) & 3)) / 1024.0;
}

// A CTA-861 extension block: the colorimetry and HDR static metadata blocks.
void ParseCta(const uint8_t* b, Edid& e) {
    const int end = std::min<int>(b[2], 127);
    for (int p = 4; p < end;) {
        const int tag = b[p] >> 5, len = b[p] & 31;
        if (p + 1 + len > 127) break;
        const uint8_t* d = b + p + 1;
        if (tag == 7 && len >= 1) {
            if (d[0] == 5 && len >= 3 && (d[1] & 0xC0)) e.bt2020 = true;  // BT.2020 YCC or RGB
            if (d[0] == 6 && len >= 3) {
                e.pq = (d[1] & 4) != 0;
                e.hlg = (d[1] & 8) != 0;
                if (len >= 4 && d[3]) e.maxNits = 50.0 * std::pow(2.0, d[3] / 32.0);
                if (len >= 5 && d[4]) e.maxAverageNits = 50.0 * std::pow(2.0, d[4] / 32.0);
                if (len >= 6 && d[5]) e.minNits = e.maxNits * std::pow(d[5] / 255.0, 2) / 100.0;
            }
        }
        p += 1 + len;
    }
}

// --- the file ---------------------------------------------------------------------------------------

bool StartsWith(const std::string& s, const char* prefix) {
    return s.rfind(prefix, 0) == 0;
}

}  // namespace

double Area(const Gamut& g) {
    const auto t = Triangle(g);
    return PolygonArea({t[0], t[1], t[2]});
}

double Coverage(const Gamut& panel, const Gamut& target) {
    const double whole = Area(target);
    if (whole <= 0 || !panel.Known()) return 0;
    const auto t = Triangle(target);
    return std::min(1.0, PolygonArea(ClipTo({t[0], t[1], t[2]}, Triangle(panel))) / whole);
}

bool IsWide(const Gamut& g) {
    return g.Known() && Area(g) >= 1.12 * Area(kSrgb);
}

Edid ParseEdid(const uint8_t* b, size_t size) {
    Edid e;
    static const uint8_t kHeader[8] = {0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0};
    if (!b || size < 128 || std::memcmp(b, kHeader, 8) != 0) return e;
    e.valid = true;
    const unsigned id = (static_cast<unsigned>(b[8]) << 8) | b[9];
    e.maker = {static_cast<char>(((id >> 10) & 31) + 64), static_cast<char>(((id >> 5) & 31) + 64),
               static_cast<char>((id & 31) + 64)};
    e.product = b[10] | (static_cast<unsigned>(b[11]) << 8);
    if (b[17]) e.year = 1990 + b[17];
    if (b[20] & 0x80) {  // digital input: bits 6..4 are the depth
        static const int kDepth[8] = {0, 6, 8, 10, 12, 14, 16, 0};
        e.bitsPerChannel = kDepth[(b[20] >> 4) & 7];
    }
    if (b[23] != 255) e.gamma = (b[23] + 100) / 100.0;
    e.gamut = {{Chroma(b[27], b[25], 6), Chroma(b[28], b[25], 4)},
               {Chroma(b[29], b[25], 2), Chroma(b[30], b[25], 0)},
               {Chroma(b[31], b[26], 6), Chroma(b[32], b[26], 4)},
               {Chroma(b[33], b[26], 2), Chroma(b[34], b[26], 0)}};
    if (!e.gamut.Known()) e.gamut = {};
    for (int off : {54, 72, 90, 108}) {
        const uint8_t* d = b + off;
        if (d[0] == 0 && d[1] == 0 && d[3] == 0xFC) {  // monitor name, ASCII, ends with a line feed
            std::string name(reinterpret_cast<const char*>(d + 5), 13);
            const size_t end = name.find('\n');
            if (end != std::string::npos) name.resize(end);
            while (!name.empty() && name.back() == ' ') name.pop_back();
            e.name = name;
        }
    }
    const size_t blocks = std::min<size_t>(b[126], size / 128 - 1);
    for (size_t i = 1; i <= blocks; ++i)
        if (b[128 * i] == 0x02) ParseCta(b + 128 * i, e);
    return e;
}

double CurveEotf(Curve curve, double v) {
    v = std::clamp(v, 0.0, 1.0);
    switch (curve) {
        case Curve::Gamma22: return std::pow(v, 2.2);
        case Curve::Gamma24: return std::pow(v, 2.4);
        case Curve::Srgb: return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    }
    return v;
}

std::vector<uint8_t> MakeProfile(const Gamut& g, Curve curve, const std::string& description) {
    const M3 rgbToXyz = RgbToXyz(g);
    const M3 pcs = Mul(AdaptToD50(Mul(rgbToXyz, V3{1, 1, 1})), rgbToXyz);  // the colorants as seen from D50
    const V3 red = {pcs[0], pcs[3], pcs[6]}, green = {pcs[1], pcs[4], pcs[7]}, blue = {pcs[2], pcs[5], pcs[8]};

    // The three curves are one block of data that the three tags share.
    const std::vector<uint8_t> trc = CurveTag(curve);
    struct Tag {
        const char* sig;
        const std::vector<uint8_t>* data;
    };
    const std::vector<uint8_t> desc = DescTag(description), cprt = TextTag("Moonbow, public domain"),
                               white = XyzTag(kD50), r = XyzTag(red), gr = XyzTag(green), b = XyzTag(blue);
    const Tag tags[] = {{"desc", &desc}, {"cprt", &cprt}, {"wtpt", &white}, {"rXYZ", &r}, {"gXYZ", &gr},
                        {"bXYZ", &b},    {"rTRC", &trc},  {"gTRC", &trc},   {"bTRC", &trc}};
    const uint32_t count = sizeof(tags) / sizeof(tags[0]);

    std::vector<uint8_t> body;  // the tag table, then the data
    U32(body, count);
    uint32_t offset = 128 + 4 + 12 * count;
    std::vector<uint8_t> data;
    uint32_t trcOffset = 0;
    for (const Tag& t : tags) {
        uint32_t at;
        if (t.data == &trc && trcOffset) {
            at = trcOffset;
        } else {
            at = offset + static_cast<uint32_t>(data.size());
            if (t.data == &trc) trcOffset = at;
            data.insert(data.end(), t.data->begin(), t.data->end());
        }
        Sig(body, t.sig);
        U32(body, at);
        U32(body, static_cast<uint32_t>(t.data->size()));
    }
    body.insert(body.end(), data.begin(), data.end());

    std::vector<uint8_t> out;
    U32(out, static_cast<uint32_t>(128 + body.size()));
    Sig(out, "lcms");
    U32(out, 0x02400000);  // version 2.4
    Sig(out, "mntr");
    Sig(out, "RGB ");
    Sig(out, "XYZ ");
    for (uint32_t v : {2026u, 12u, 10u, 0u, 0u, 0u}) U16(out, v);  // a fixed date: the same input gives the same file
    Sig(out, "acsp");
    Sig(out, "MSFT");
    U32(out, 0);  // flags
    U32(out, 0);  // manufacturer
    U32(out, 0);  // model
    U32(out, 0);  // attributes
    U32(out, 0);
    U32(out, 1);  // rendering intent: relative colorimetric
    for (double c : kD50) S15(out, c);
    out.resize(128, 0);  // creator, profile ID and the reserved rest
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::string ProfileKey(const Gamut& g, Curve curve) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "screen-%04.0f-%04.0f-%04.0f-%04.0f-%04.0f-%04.0f-%04.0f-%04.0f-%s-v1", g.r.x * 1e4,
                  g.r.y * 1e4, g.g.x * 1e4, g.g.y * 1e4, g.b.x * 1e4, g.b.y * 1e4, g.w.x * 1e4, g.w.y * 1e4,
                  curve == Curve::Srgb ? "srgb" : curve == Curve::Gamma22 ? "g22" : "g24");
    return buf;
}

std::string ProfileDescription(const uint8_t* b, size_t size) {
    auto u32 = [&](size_t at) { return (uint32_t(b[at]) << 24) | (uint32_t(b[at + 1]) << 16) | (uint32_t(b[at + 2]) << 8) | b[at + 3]; };
    if (!b || size < 132 || std::memcmp(b + 36, "acsp", 4) != 0) return {};
    const uint32_t count = u32(128);
    for (uint32_t i = 0; i < count && 132 + 12 * (i + 1) <= size; ++i) {
        const size_t e = 132 + 12 * i;
        if (std::memcmp(b + e, "desc", 4) != 0) continue;
        const size_t at = u32(e + 4), len = u32(e + 8);
        if (at > size || len > size - at || len < 12) return {};
        const uint8_t* t = b + at;
        std::string out;
        if (std::memcmp(t, "desc", 4) == 0) {  // v2: a count, then ASCII
            const size_t n = std::min<size_t>(u32(at + 8), len - 12);
            out.assign(reinterpret_cast<const char*>(t + 12), n);
        } else if (std::memcmp(t, "mluc", 4) == 0 && len >= 28) {  // v4: UTF-16BE records; the first one
            const size_t n = u32(at + 20), off = u32(at + 24);
            if (off <= len && n <= len - off)
                for (size_t k = 0; k + 1 < n; k += 2) out += t[off + k] == 0 && t[off + k + 1] < 0x80 ? static_cast<char>(t[off + k + 1]) : '?';
        }
        while (!out.empty() && out.back() == 0) out.pop_back();
        return out;
    }
    return {};
}

bool IsStockSrgbProfile(const std::string& description) {
    return StartsWith(description, "sRGB IEC61966-2.1");
}

int BitDepth(const std::string& f) {
    if (f == "nv12" || f == "nv21") return 8;
    if (f == "p010") return 10;
    if (f == "p012") return 12;
    if (f == "p016") return 16;
    if (f == "rgb24" || f == "bgr24" || f == "rgba" || f == "bgra" || f == "argb" || f == "abgr" || f == "bgr0" || f == "rgb0" ||
        f == "0rgb" || f == "0bgr")
        return 8;
    if (f == "rgb48" || f == "rgba64") return 16;
    if (!StartsWith(f, "yuv") && !StartsWith(f, "gbrp") && !StartsWith(f, "gray")) return 0;
    std::string s = f;
    if (s.size() > 2 && (s.compare(s.size() - 2, 2, "le") == 0 || s.compare(s.size() - 2, 2, "be") == 0)) s.resize(s.size() - 2);
    size_t digits = 0;
    while (digits < s.size() && std::isdigit(static_cast<unsigned char>(s[s.size() - 1 - digits]))) ++digits;
    if (digits == 0) return 8;  // yuv420p, gbrp, gray: eight bits
    const size_t at = s.size() - digits;
    // "yuv420p10": the number after the p; "gray10"; but "yuv420" alone is the subsampling, not a depth.
    if (at == 0 || (s[at - 1] != 'p' && !StartsWith(s, "gray"))) return 8;
    return std::atoi(s.c_str() + at);
}

std::string Subsampling(const std::string& f) {
    if (f == "nv12" || f == "nv21" || f == "p010" || f == "p012" || f == "p016") return "4:2:0";
    if (StartsWith(f, "yuv420") || StartsWith(f, "yuvj420")) return "4:2:0";
    if (StartsWith(f, "yuv422") || StartsWith(f, "yuvj422")) return "4:2:2";
    if (StartsWith(f, "yuv444") || StartsWith(f, "yuvj444") || StartsWith(f, "gbrp") || StartsWith(f, "rgb") ||
        StartsWith(f, "bgr"))
        return "4:4:4";
    return {};
}

Plan Decide(const Screen& s, const Clip& c, const Choice& k) {
    Plan p;
    if (!c.video) return p;
    // A link of eight bits: dither to eight, or the driver cuts the renderer's ten bits and bands the gradients.
    if (!s.hdrOn && s.bits == 8) p.ditherDepth = "8";
    // Windows HDR is on: SDR content is mixed by Windows at its brightness slider, and mpv reads the
    // screen's peak and that white from Windows by itself. Nothing is added here.
    if (s.hdrOn) {
        p.route = Route::Hdr;
        return p;
    }
    p.toneMapped = c.Hdr();

    std::string userFile;
    bool built = false;
    switch (k.mode) {
        case Choice::Mode::Srgb: break;
        case Choice::Mode::Profile: userFile = k.profile.empty() ? s.profile : k.profile; break;
        case Choice::Mode::Auto:
            // The trap: with Windows' automatic colour management on, Windows converts what the player sends,
            // so a profile on top would fix the colour twice.
            if (s.managed) break;
            if (!s.profile.empty()) userFile = s.profile;
            else built = IsWide(s.gamut);
            break;
    }

    // SDR video of the narrow gamuts (BT.709, NTSC, PAL) fits inside every screen that shows sRGB, and what fits must stay
    // exactly where it is. mpv's own fitting moves it too (on a PAL picture by 2 code values on average and up to 27, on
    // BT.709 for a wide screen by 4.7 against 0.7); clipping what does not fit leaves it alone (0.4 on average, 1.8 at most).
    const bool narrow = !c.Hdr() && (c.primaries == "bt.709" || c.primaries == "bt.601-525" || c.primaries == "bt.601-625");

    if (!userFile.empty() || built) {
        p.route = built ? Route::ScreenProfile : Route::UserProfile;
        p.profileFile = userFile;
        if (built) {
            p.built = s.gamut;
            p.builtCurve = k.gamma == Choice::Gamma::Srgb ? Curve::Srgb : k.gamma == Choice::Gamma::G22 ? Curve::Gamma22
                                                                                                        : Curve::Gamma24;
        }
        // Wider sources (BT.2020, P3, HDR) have colours the screen cannot show: those are clipped in a way that keeps
        // the hue, and what fits stays.
        p.gamutMapping = narrow ? "clip" : "relative";
        p.iccIntent = std::to_string(std::clamp(k.intent, 0, 3));
        return p;
    }

    p.route = k.mode == Choice::Mode::Auto && s.managed ? Route::WindowsManaged : Route::Plain;
    // SD primaries (NTSC, PAL) are converted to the BT.709 that the screen takes; mpv leaves them as they are.
    p.targetPrim = "bt.709";
    if (narrow) p.gamutMapping = "clip";
    switch (k.gamma) {
        case Choice::Gamma::AsVideo: break;
        case Choice::Gamma::Srgb: p.targetTrc = "srgb"; break;
        case Choice::Gamma::G22: p.targetTrc = "gamma2.2"; break;
        case Choice::Gamma::G24: p.targetTrc = "gamma2.4"; break;
    }
    return p;
}

}  // namespace displaycolor
