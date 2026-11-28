#include "video/Scopes.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>

namespace scopes {

namespace {

constexpr float k8 = 1.0f / 255.0f, k16 = 1.0f / 65535.0f;

struct Px {
    float r, g, b;
};

template <bool Deep>
inline Px Fetch(const uint8_t* row, int x) {
    if constexpr (Deep) {
        const uint16_t* q = reinterpret_cast<const uint16_t*>(row) + static_cast<size_t>(x) * 4;
        return {q[0] * k16, q[1] * k16, q[2] * k16};
    } else {
        const uint8_t* p = row + static_cast<size_t>(x) * 4;
        return {p[2] * k8, p[1] * k8, p[0] * k8};
    }
}

// Premultiplied BGRA of a colour at intensity `a` (0..1) over transparent.
uint32_t Pack(float r, float g, float b, float a) {
    auto c = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return c(b) | (c(g) << 8) | (c(r) << 16) | (c(a) << 24);
}

// Samples on one point -> trace brightness 0..1. `k` makes a typical point 1; the power lifts
// sparse points so that thin detail shows, as on a phosphor screen; `gain` is the brightness knob.
class Glow {
public:
    Glow(float k, float gain) : k_(k * kSteps) {
        for (int i = 0; i < kTable; ++i) table_[static_cast<size_t>(i)] = Curve(static_cast<float>(i) / kSteps, gain);
    }
    float operator()(float count) const { return table_[Index(count)]; }
    size_t Index(float count) const {
        return count <= 0 ? 0 : static_cast<size_t>(std::min(count * k_ + 0.5f, static_cast<float>(kTable - 1)));
    }
    // The finished pixel for every brightness, so that a one-colour trace costs a lookup a pixel.
    template <class F>
    std::vector<uint32_t> Pixels(F pixel) const {
        std::vector<uint32_t> out(table_.size());
        for (size_t i = 0; i < out.size(); ++i) out[i] = table_[i] > 0 ? pixel(table_[i]) : 0;
        return out;
    }

private:
    // The table runs to 64 typical points; past that the curve is flat at 1.
    static constexpr int kSteps = 128, kTable = 64 * kSteps;
    static float Curve(float x, float gain) { return x <= 0 ? 0.0f : 1.0f - std::exp(-gain * 1.3f * std::sqrt(x)); }
    float k_;
    std::vector<float> table_ = std::vector<float>(kTable);
};

struct Tint {
    float r, g, b;
};
constexpr Tint kWhite{0.90f, 0.94f, 1.0f};
constexpr Tint kRed{1.0f, 0.26f, 0.22f};
constexpr Tint kGreen{0.28f, 1.0f, 0.34f};
constexpr Tint kBlue{0.32f, 0.50f, 1.0f};

// Runs the jobs side by side (the first on the caller's thread) and waits for all. MSVC's async
// uses the Windows thread pool: no new threads for every reading.
void RunAll(std::vector<std::function<void()>>& jobs, bool threaded) {
    if (!threaded || jobs.size() < 2) {
        for (auto& j : jobs) j();
        return;
    }
    std::vector<std::future<void>> others;
    others.reserve(jobs.size() - 1);
    for (size_t i = 1; i < jobs.size(); ++i) others.push_back(std::async(std::launch::async, std::ref(jobs[i])));
    jobs[0]();
    for (auto& f : others) f.get();
}

// Adds `w` at level v (0 bottom .. 1 top) of column c, split between the two nearest rows.
inline void Splat(float* plane, int w, int h, int c, float v, float weight) {
    const float fy = (1.0f - std::clamp(v, 0.0f, 1.0f)) * static_cast<float>(h - 1);
    const int r0 = static_cast<int>(fy);
    const float f = fy - static_cast<float>(r0);
    plane[static_cast<size_t>(r0) * w + c] += weight * (1.0f - f);
    if (r0 + 1 < h) plane[static_cast<size_t>(r0 + 1) * w + c] += weight * f;
}

// An 8-bit value stands for the whole interval of a code (±0.5 / 255): spread over the rows it covers,
// so an image taller than 256 rows has no empty rows between codes (a comb). `half`: half the
// interval in rows; below half a row a plain Splat is the same.
inline void SpreadSplat(float* plane, int w, int h, int c, float v, float half) {
    if (half < 0.5f) {
        Splat(plane, w, h, c, v, 1);
        return;
    }
    const float fy = (1.0f - std::clamp(v, 0.0f, 1.0f)) * static_cast<float>(h - 1);
    const float y0 = fy - half, y1 = fy + half, inv = 1.0f / (y1 - y0);
    const int r0 = std::max(0, static_cast<int>(std::floor(y0 + 0.5f))), r1 = std::min(h - 1, static_cast<int>(std::floor(y1 + 0.5f)));
    for (int r = r0; r <= r1; ++r) {
        const float lo = std::max(y0, r - 0.5f), hi = std::min(y1, r + 0.5f);
        if (hi > lo) plane[static_cast<size_t>(r) * w + c] += (hi - lo) * inv;
    }
}

// The waveform and the parade count samples by level first (an increment a sample) and spread each
// level over its rows once per image column, not once per sample. Levels: the bins and where each
// lands in a column `h` rows tall, by the same Splat / SpreadSplat as a single sample. 8-bit R, G, B
// get their 256 codes, exactly; luma and colour difference, and 16-bit values, get bins of half a row
// or finer.
class Levels {
public:
    Levels(int bins, int h, float half) : n_(bins), scale_(static_cast<float>(bins - 1)) {
        std::vector<float> col(static_cast<size_t>(h), 0.0f);
        first_.reserve(static_cast<size_t>(bins) + 1);
        for (int b = 0; b < bins; ++b) {
            first_.push_back(static_cast<int>(taps_.size()));
            const float v = static_cast<float>(b) / scale_, fy = (1.0f - v) * static_cast<float>(h - 1);
            SpreadSplat(col.data(), 1, h, 0, v, half);
            const int lo = std::max(0, static_cast<int>(fy - half) - 2), hi = std::min(h - 1, static_cast<int>(fy + half) + 2);
            for (int r = lo; r <= hi; ++r)
                if (col[static_cast<size_t>(r)] != 0) {
                    taps_.push_back({r, col[static_cast<size_t>(r)]});
                    col[static_cast<size_t>(r)] = 0;
                }
        }
        first_.push_back(static_cast<int>(taps_.size()));
    }
    // 8-bit R, G, B: their codes; values made from them and 16-bit ones: twice the rows (at least
    // 1024 for 8-bit, so that the code intervals still meet), at most 4096.
    static Levels For(bool deep, bool codes, int h) {
        const float half = deep ? 0.0f : 0.5f * static_cast<float>(h - 1) / 255.0f;
        const int bins = deep ? std::clamp(2 * h, 256, 4096) : codes ? 256 : std::clamp(2 * h, 1024, 4096);
        return Levels(bins, h, half);
    }
    int Count() const { return n_; }
    int Bin(float v) const { return std::clamp(static_cast<int>(v * scale_ + 0.5f), 0, n_ - 1); }
    // fn(row, weight) for the rows bin b lands on.
    template <class F>
    void Rows(int b, F fn) const {
        for (int t = first_[static_cast<size_t>(b)]; t < first_[static_cast<size_t>(b) + 1]; ++t) fn(taps_[static_cast<size_t>(t)].row, taps_[static_cast<size_t>(t)].w);
    }

private:
    struct Tap {
        int row;
        float w;
    };
    int n_;
    float scale_;
    std::vector<int> first_;
    std::vector<Tap> taps_;
};

// The image columns each sampled frame column covers ([first, last)), for an image `w` wide.
struct Spans {
    std::vector<int> first, last;
    std::vector<float> weight;  // per image column: evens out columns that got more frame columns
};
Spans MakeSpans(int frameW, int step, int w) {
    Spans s;
    std::vector<float> hits(static_cast<size_t>(w), 0.0f);
    for (int x = 0; x < frameW; x += step) {
        const int a = static_cast<int>(static_cast<int64_t>(x) * w / frameW);
        const int b = std::max(a + 1, std::min(w, static_cast<int>(static_cast<int64_t>(x + step) * w / frameW)));
        s.first.push_back(a);
        s.last.push_back(b);
        for (int c = a; c < b; ++c) hits[static_cast<size_t>(c)] += 1;
    }
    s.weight.resize(static_cast<size_t>(w));
    float total = 0;
    for (float h : hits) total += h;
    const float avg = total / static_cast<float>(w);
    for (int c = 0; c < w; ++c) s.weight[static_cast<size_t>(c)] = hits[static_cast<size_t>(c)] > 0 ? avg / hits[static_cast<size_t>(c)] : 0;
    return s;
}

// --- CIE ---

// The CIE 1931 2-degree spectral locus (chromaticity of each wavelength), 380..700 nm every 10 nm,
// with 5 nm steps where it bends most (490..530).
std::vector<Xy> BuildLocus() {
    return {{0.1741f, 0.0050f}, {0.1738f, 0.0049f}, {0.1733f, 0.0048f}, {0.1726f, 0.0048f}, {0.1714f, 0.0051f},
            {0.1689f, 0.0069f}, {0.1644f, 0.0109f}, {0.1566f, 0.0177f}, {0.1440f, 0.0297f}, {0.1241f, 0.0578f},
            {0.0913f, 0.1327f}, {0.0454f, 0.2950f}, {0.0235f, 0.4127f}, {0.0082f, 0.5384f}, {0.0039f, 0.6548f},
            {0.0139f, 0.7502f}, {0.0389f, 0.8120f}, {0.0743f, 0.8338f}, {0.1142f, 0.8262f}, {0.1547f, 0.8059f},
            {0.2296f, 0.7543f}, {0.3016f, 0.6923f}, {0.3731f, 0.6245f}, {0.4441f, 0.5547f}, {0.5125f, 0.4866f},
            {0.5752f, 0.4242f}, {0.6270f, 0.3725f}, {0.6658f, 0.3340f}, {0.6915f, 0.3083f}, {0.7079f, 0.2920f},
            {0.7190f, 0.2809f}, {0.7260f, 0.2740f}, {0.7300f, 0.2700f}, {0.7320f, 0.2680f}, {0.7334f, 0.2666f},
            {0.7344f, 0.2656f}, {0.7347f, 0.2653f}};
}

// The wavelength of each point of BuildLocus.
const int kLocusNm[] = {380, 390, 400, 410, 420, 430, 440, 450, 460, 470, 480, 490, 495, 500, 505, 510, 515, 520, 525,
                        530, 540, 550, 560, 570, 580, 590, 600, 610, 620, 630, 640, 650, 660, 670, 680, 690, 700};

// R'G'B' -> XYZ (D65) of each set of primaries.
void RgbToXyz(Primaries p, float m[9]) {
    static const float k709[9] = {0.4124564f, 0.3575761f, 0.1804375f, 0.2126729f, 0.7151522f,
                                  0.0721750f, 0.0193339f, 0.1191920f, 0.9503041f};
    static const float kP3[9] = {0.4865709f, 0.2656677f, 0.1982173f, 0.2289746f, 0.6917385f,
                                 0.0792869f, 0.0000000f, 0.0451134f, 1.0439444f};
    static const float k2020[9] = {0.6369580f, 0.1446169f, 0.1688810f, 0.2627002f, 0.6779981f,
                                   0.0593017f, 0.0000000f, 0.0280727f, 1.0609851f};
    const float* s = p == Primaries::P3 ? kP3 : p == Primaries::Bt2020 ? k2020 : k709;
    std::copy(s, s + 9, m);
}

float Linearize(Transfer t, float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    switch (t) {
        case Transfer::Srgb: return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
        case Transfer::Pq: {
            const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
            const float p = std::pow(v, 1.0f / m2);
            return std::pow(std::max(p - c1, 0.0f) / (c2 - c3 * p), 1.0f / m1);
        }
        case Transfer::Hlg: {
            const float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f;
            return v <= 0.5f ? v * v / 3.0f : (std::exp((v - c) / a) + b) / 12.0f;
        }
        case Transfer::Linear: return v;
        case Transfer::Bt1886: break;
    }
    return std::pow(v, 2.4f);
}

}  // namespace

Coeffs CoeffsOf(Matrix m) {
    switch (m) {
        case Matrix::Bt601: return {0.299f, 0.587f, 0.114f};
        case Matrix::Bt2020: return {0.2627f, 0.6780f, 0.0593f};
        case Matrix::Bt709: break;
    }
    return {0.2126f, 0.7152f, 0.0722f};
}

Ycc ToYcc(float r, float g, float b, const Coeffs& k) {
    const float y = k.kr * r + k.kg * g + k.kb * b;
    return {y, (b - y) / (2.0f * (1.0f - k.kb)), (r - y) / (2.0f * (1.0f - k.kr))};
}

void ToRgb(const Ycc& c, const Coeffs& k, float* r, float* g, float* b) {
    *r = c.y + 2.0f * (1.0f - k.kr) * c.cr;
    *b = c.y + 2.0f * (1.0f - k.kb) * c.cb;
    *g = (c.y - k.kr * *r - k.kb * *b) / k.kg;
}

std::array<Target, 6> BarTargets(const Coeffs& k, float level) {
    const struct {
        const char* name;
        float r, g, b;
    } bars[] = {{"R", 1, 0, 0}, {"Mg", 1, 0, 1}, {"B", 0, 0, 1}, {"Cy", 0, 1, 1}, {"G", 0, 1, 0}, {"Yl", 1, 1, 0}};
    std::array<Target, 6> out{};
    for (size_t i = 0; i < out.size(); ++i) {
        const Ycc c = ToYcc(bars[i].r * level, bars[i].g * level, bars[i].b * level, k);
        out[i] = {bars[i].name, c.cb, c.cr};
    }
    return out;
}

Point VectorPos(float cb, float cr, float size, float zoom) {
    const float s = size * kVectorReach * zoom;
    return {size / 2 + cb * s, size / 2 - cr * s};
}

const std::vector<Xy>& SpectralLocus() {
    static const std::vector<Xy> locus = BuildLocus();
    return locus;
}

Xy LocusAt(int nm) {
    const std::vector<Xy>& l = SpectralLocus();
    for (size_t i = 0; i < l.size(); ++i)
        if (kLocusNm[i] == nm) return l[i];
    return kD65;
}

std::array<Xy, 3> PrimariesXy(Primaries p) {
    switch (p) {
        case Primaries::P3: return {{{0.680f, 0.320f}, {0.265f, 0.690f}, {0.150f, 0.060f}}};
        case Primaries::Bt2020: return {{{0.708f, 0.292f}, {0.170f, 0.797f}, {0.131f, 0.046f}}};
        case Primaries::Bt709: break;
    }
    return {{{0.640f, 0.330f}, {0.300f, 0.600f}, {0.150f, 0.060f}}};
}

Point CiePos(Xy c, float size) {
    const float scale = size / std::max(kCieX, kCieY);
    return {c.x * scale + (size - kCieX * scale) / 2, size - c.y * scale - (size - kCieY * scale) / 2};
}

void Analyze(const Frame& frame, const Request& req, Result* out, Scratch* scratch) {
    Scratch own;
    Scratch& buffers = scratch ? *scratch : own;
    const int w = frame.w, h = frame.h;
    out->frameW = w;
    out->frameH = h;
    out->deep = frame.deep;
    for (auto& hist : out->hist) hist.assign(kHistBins, 0);
    out->stats = {};
    out->waveform = {};
    out->parade = {};
    out->vector = {};
    out->cie = {};
    if (!frame.data || w <= 0 || h <= 0) return;

    const double total = static_cast<double>(w) * h;
    const int step = std::max(1, static_cast<int>(std::ceil(std::sqrt(total / std::max(1, req.maxSamples)))));
    out->stepX = out->stepY = step;
    std::vector<int> rows, cols;
    for (int y = 0; y < h; y += step) rows.push_back(y);
    for (int x = 0; x < w; x += step) cols.push_back(x);
    const int n = static_cast<int>(rows.size() * cols.size());
    const Coeffs k = CoeffsOf(req.matrix);
    const float cbScale = 1.0f / (2.0f * (1.0f - k.kb)), crScale = 1.0f / (2.0f * (1.0f - k.kr));
    const float gain = std::clamp(req.gain, 0.1f, 8.0f);
    const unsigned hw = std::max(2u, std::thread::hardware_concurrency());
    const bool threaded = req.threads != 1;
    // Jobs that add up whole frames work on bands of rows and are summed after; the number of bands
    // does not depend on threading, so one thread or many give the same picture.
    const int bands = std::clamp(static_cast<int>(hw) / 4, 1, 4);
    // Jobs that own columns (the waveform, each channel of the parade) work on strips of them.
    const int strips = std::clamp(static_cast<int>(hw) / 4, 1, 4);
    auto rowPtr = [&frame](int y) { return frame.data + static_cast<size_t>(y) * frame.stride; };
    auto bandRows = [&rows, bands](int b) {
        return std::pair<size_t, size_t>{rows.size() * static_cast<size_t>(b) / bands, rows.size() * static_cast<size_t>(b + 1) / bands};
    };

    // Reads rows [r0, r1) of the sample grid; `deep` picks the reader once per job. `body(i, px)` with
    // i the sampled column's index, or with `only` its place in that list.
    auto forRows = [&](size_t r0, size_t r1, const std::vector<size_t>* only, auto&& body) {
        auto run = [&](auto deepTag) {
            constexpr bool deep = decltype(deepTag)::value;
            for (size_t ri = r0; ri < r1; ++ri) {
                const uint8_t* row = rowPtr(rows[ri]);
                if (only)
                    for (size_t j = 0; j < only->size(); ++j) body(j, Fetch<deep>(row, cols[(*only)[j]]));
                else
                    for (size_t i = 0; i < cols.size(); ++i) body(i, Fetch<deep>(row, cols[i]));
            }
        };
        if (frame.deep) run(std::true_type{});
        else run(std::false_type{});
    };

    std::vector<std::function<void()>> jobs;
    std::vector<std::function<void()>> after;  // sums of the bands, drawing: once every job is done

    // Statistics and histograms: a band of rows each, summed after.
    struct StatPart {
        std::array<std::vector<uint32_t>, 4> hist;
        double sumY = 0, sumR = 0, sumG = 0, sumB = 0, sumCb = 0, sumCr = 0;
        float minY = 1, maxY = 0;
        int clipped = 0, crushed = 0;
    };
    std::vector<StatPart> statParts(static_cast<size_t>(bands));
    for (int b = 0; b < bands; ++b)
        jobs.push_back([&, b] {
            StatPart& sp = statParts[static_cast<size_t>(b)];
            for (auto& hh : sp.hist) hh.assign(kHistBins, 0);
            const float hi = 1.0f - 0.5f / 1023.0f, lo = 0.5f / 1023.0f;
            auto bin = [](float v) { return static_cast<size_t>(std::clamp(static_cast<int>(v * (kHistBins - 1) + 0.5f), 0, kHistBins - 1)); };
            const auto [r0, r1] = bandRows(b);
            forRows(r0, r1, nullptr, [&](size_t, const Px& p) {
                const float y = k.kr * p.r + k.kg * p.g + k.kb * p.b;
                ++sp.hist[0][bin(y)], ++sp.hist[1][bin(p.r)], ++sp.hist[2][bin(p.g)], ++sp.hist[3][bin(p.b)];
                sp.sumY += y, sp.sumR += p.r, sp.sumG += p.g, sp.sumB += p.b;
                sp.sumCb += (p.b - y) * cbScale;
                sp.sumCr += (p.r - y) * crScale;
                sp.minY = std::min(sp.minY, y), sp.maxY = std::max(sp.maxY, y);
                if (p.r >= hi || p.g >= hi || p.b >= hi) ++sp.clipped;
                if (p.r <= lo || p.g <= lo || p.b <= lo) ++sp.crushed;
            });
        });
    after.push_back([&] {
        Stats& st = out->stats;
        StatPart all;
        for (const StatPart& sp : statParts) {
            for (int c = 0; c < 4; ++c)
                for (int i = 0; i < kHistBins; ++i) out->hist[static_cast<size_t>(c)][static_cast<size_t>(i)] += sp.hist[static_cast<size_t>(c)][static_cast<size_t>(i)];
            all.sumY += sp.sumY, all.sumR += sp.sumR, all.sumG += sp.sumG, all.sumB += sp.sumB;
            all.sumCb += sp.sumCb, all.sumCr += sp.sumCr;
            all.minY = std::min(all.minY, sp.minY), all.maxY = std::max(all.maxY, sp.maxY);
            all.clipped += sp.clipped, all.crushed += sp.crushed;
        }
        st.samples = n;
        if (!n) return;
        st.yMin = std::max(0.0f, all.minY), st.yMax = std::min(1.0f, all.maxY);
        st.yAvg = static_cast<float>(all.sumY / n);
        st.avgR = static_cast<float>(all.sumR / n), st.avgG = static_cast<float>(all.sumG / n), st.avgB = static_cast<float>(all.sumB / n);
        st.avgCb = static_cast<float>(all.sumCb / n), st.avgCr = static_cast<float>(all.sumCr / n);
        st.clipped = static_cast<float>(all.clipped) / n;
        st.crushed = static_cast<float>(all.crushed) / n;
    });

    // The waveform and the parade: strips of image columns, each its own job (no two write the same
    // column). A job counts the samples of the frame columns under its strip by level, then draws each
    // image column from the counts of the frame columns that cover it.
    // fn(j) for the frame columns of `mine` that cover image column c; the spans grow with x, so `j0`
    // only moves on along a strip.
    auto covering = [](const Spans& s, const std::vector<size_t>& mine, size_t& j0, int c, auto&& fn) {
        while (j0 < mine.size() && s.last[mine[j0]] <= c) ++j0;
        for (size_t j = j0; j < mine.size() && s.first[mine[j]] <= c; ++j) fn(j);
    };
    // Counts are 16-bit: a frame column has at most as many samples as the frame has rows.

    Spans waveSpans;
    const int ww = std::max(8, req.waveW), wh = std::max(16, req.waveH);
    const WaveMode wmode = req.waveMode;
    if (req.waveform) {
        waveSpans = MakeSpans(w, step, ww);
        out->waveform.w = ww, out->waveform.h = wh;
        out->waveform.px.assign(static_cast<size_t>(ww) * wh, 0);
        const bool rgb = wmode == WaveMode::Rgb, color = wmode == WaveMode::Color;
        const int planes = rgb ? 3 : 1;
        auto levels = std::make_shared<const Levels>(Levels::For(frame.deep, rgb, wh));
        // A typical point: a column's samples spread over some 6 % of the height.
        const float perColumn = static_cast<float>(rows.size()) * static_cast<float>(cols.size()) / ww;
        const float kWave = 1.0f / std::max(1e-3f, perColumn / (wh * 0.06f));
        auto glowWave = std::make_shared<const Glow>(kWave, gain);
        auto white = std::make_shared<const std::vector<uint32_t>>(
            glowWave->Pixels([](float v) { return Pack(kWhite.r * v, kWhite.g * v, kWhite.b * v, v); }));
        for (int s = 0; s < strips; ++s) {
            const int c0 = ww * s / strips, c1 = ww * (s + 1) / strips;
            jobs.push_back([&, strip = static_cast<size_t>(s), c0, c1, rgb, color, planes, levels, glowWave, white] {
                const Levels& lv = *levels;
                const size_t nb = static_cast<size_t>(lv.Count());
                std::vector<size_t> mine;
                for (size_t i = 0; i < cols.size(); ++i)
                    if (waveSpans.last[i] > c0 && waveSpans.first[i] < c1) mine.push_back(i);
                std::vector<uint16_t>& counts = buffers.counts[strip];
                counts.assign(mine.size() * planes * nb, 0);
                std::vector<float>& hue = buffers.hue[strip];  // Color: the samples' R, G, B by level
                hue.assign(color ? mine.size() * nb * 3 : 0, 0.0f);
                forRows(0, rows.size(), &mine, [&](size_t j, const Px& p) {
                    uint16_t* n = &counts[j * planes * nb];
                    if (rgb) {
                        ++n[lv.Bin(p.r)], ++n[nb + lv.Bin(p.g)], ++n[2 * nb + lv.Bin(p.b)];
                        return;
                    }
                    const int b = lv.Bin(k.kr * p.r + k.kg * p.g + k.kb * p.b);
                    ++n[b];
                    if (color) {
                        float* h = &hue[(j * nb + b) * 3];
                        h[0] += p.r, h[1] += p.g, h[2] += p.b;
                    }
                });
                // Draw this strip, a column at a time.
                const Glow& glow = *glowWave;
                std::vector<float> acc(static_cast<size_t>(planes) * wh), tint(color ? 3 * static_cast<size_t>(wh) : 0);
                size_t j0 = 0;
                for (int c = c0; c < c1; ++c) {
                    std::fill(acc.begin(), acc.end(), 0.0f);
                    std::fill(tint.begin(), tint.end(), 0.0f);
                    covering(waveSpans, mine, j0, c, [&](size_t j) {
                        for (int pl = 0; pl < planes; ++pl) {
                            const uint16_t* n = &counts[(j * planes + pl) * nb];
                            float* a = &acc[static_cast<size_t>(pl) * wh];
                            for (size_t b = 0; b < nb; ++b) {
                                if (!n[b]) continue;
                                const float cnt = n[b];
                                const float* h = color ? &hue[(j * nb + b) * 3] : nullptr;
                                lv.Rows(static_cast<int>(b), [&](int r, float wt) {
                                    a[r] += cnt * wt;
                                    if (h) {
                                        float* t = &tint[static_cast<size_t>(r) * 3];
                                        t[0] += h[0] * wt, t[1] += h[1] * wt, t[2] += h[2] * wt;
                                    }
                                });
                            }
                        }
                    });
                    const float cw = waveSpans.weight[static_cast<size_t>(c)];
                    for (int r = 0; r < wh; ++r) {
                        const size_t at = static_cast<size_t>(r) * ww + c;
                        if (!rgb && !color) {
                            out->waveform.px[at] = (*white)[glow.Index(acc[static_cast<size_t>(r)] * cw)];
                            continue;
                        }
                        float cr = 0, cg = 0, cb = 0;
                        if (rgb) {
                            const float vr = glow(acc[static_cast<size_t>(r)] * cw), vg = glow(acc[static_cast<size_t>(wh + r)] * cw),
                                        vb = glow(acc[static_cast<size_t>(2 * wh + r)] * cw);
                            cr = kRed.r * vr + kGreen.r * vg + kBlue.r * vb;
                            cg = kRed.g * vr + kGreen.g * vg + kBlue.g * vb;
                            cb = kRed.b * vr + kGreen.b * vg + kBlue.b * vb;
                        } else {
                            const float v = glow(acc[static_cast<size_t>(r)] * cw);
                            if (v <= 0) continue;
                            // The pixels' own colour, at full brightness, a little toward white.
                            Tint t = kWhite;
                            const float* s = &tint[static_cast<size_t>(r) * 3];
                            const float m = std::max({s[0], s[1], s[2]});
                            if (m > 0) t = {0.25f + 0.75f * s[0] / m, 0.25f + 0.75f * s[1] / m, 0.25f + 0.75f * s[2] / m};
                            cr = t.r * v, cg = t.g * v, cb = t.b * v;
                        }
                        cr = std::min(cr, 1.0f), cg = std::min(cg, 1.0f), cb = std::min(cb, 1.0f);
                        const float a = std::max({cr, cg, cb});
                        if (a > 0) out->waveform.px[at] = Pack(cr, cg, cb, a);
                    }
                }
            });
        }
    }

    // The parade: each channel in its own third of the image; a job counts all three for its strip
    // and draws the strip in each third.
    Spans paradeSpans;
    const int pw = std::max(24, req.paradeW), ph = std::max(16, req.paradeH), band = pw / 3;
    if (req.parade) {
        paradeSpans = MakeSpans(w, step, band);
        out->parade.w = pw, out->parade.h = ph;
        out->parade.px.assign(static_cast<size_t>(pw) * ph, 0);
        const bool ycc = req.paradeMode == WaveMode::ParadeYcc;
        auto levels = std::make_shared<const Levels>(Levels::For(frame.deep, !ycc, ph));
        const float perColumn = static_cast<float>(rows.size()) * static_cast<float>(cols.size()) / band;
        const float kPar = 1.0f / std::max(1e-3f, perColumn / (ph * 0.06f));
        auto glowPar = std::make_shared<const Glow>(kPar, gain);
        const Tint tints[3] = {ycc ? kWhite : kRed, ycc ? kBlue : kGreen, ycc ? kRed : kBlue};
        auto pixels = std::make_shared<std::array<std::vector<uint32_t>, 3>>();
        for (int ch = 0; ch < 3; ++ch)
            (*pixels)[static_cast<size_t>(ch)] = glowPar->Pixels([t = tints[ch]](float v) { return Pack(t.r * v, t.g * v, t.b * v, v); });
        for (int s = 0; s < strips; ++s) {
            const int c0 = band * s / strips, c1 = band * (s + 1) / strips;
            jobs.push_back([&, strip = static_cast<size_t>(s), c0, c1, ycc, levels, pixels, glowPar] {
                const Levels& lv = *levels;
                const size_t nb = static_cast<size_t>(lv.Count());
                std::vector<size_t> mine;
                for (size_t i = 0; i < cols.size(); ++i)
                    if (paradeSpans.last[i] > c0 && paradeSpans.first[i] < c1) mine.push_back(i);
                std::vector<uint16_t>& counts = buffers.counts[4 + strip];
                counts.assign(mine.size() * 3 * nb, 0);
                forRows(0, rows.size(), &mine, [&](size_t j, const Px& p) {
                    uint16_t* n = &counts[j * 3 * nb];
                    if (!ycc) {
                        ++n[lv.Bin(p.r)], ++n[nb + lv.Bin(p.g)], ++n[2 * nb + lv.Bin(p.b)];
                        return;
                    }
                    const float y = k.kr * p.r + k.kg * p.g + k.kb * p.b;
                    ++n[lv.Bin(y)], ++n[nb + lv.Bin((p.b - y) * cbScale + 0.5f)], ++n[2 * nb + lv.Bin((p.r - y) * crScale + 0.5f)];
                });
                const Glow& glow = *glowPar;
                std::vector<float> acc(3 * static_cast<size_t>(ph));
                size_t j0 = 0;
                for (int c = c0; c < c1; ++c) {
                    std::fill(acc.begin(), acc.end(), 0.0f);
                    covering(paradeSpans, mine, j0, c, [&](size_t j) {
                        for (size_t ch = 0; ch < 3; ++ch) {
                            const uint16_t* n = &counts[(j * 3 + ch) * nb];
                            float* a = &acc[ch * ph];
                            for (size_t b = 0; b < nb; ++b)
                                if (n[b]) {
                                    const float cnt = n[b];
                                    lv.Rows(static_cast<int>(b), [&](int r, float wt) { a[r] += cnt * wt; });
                                }
                        }
                    });
                    const float cw = paradeSpans.weight[static_cast<size_t>(c)];
                    for (size_t ch = 0; ch < 3; ++ch) {
                        const std::vector<uint32_t>& look = (*pixels)[ch];
                        for (int r = 0; r < ph; ++r)
                            out->parade.px[static_cast<size_t>(r) * pw + band * ch + c] = look[glow.Index(acc[ch * ph + r] * cw)];
                    }
                }
            });
        }
    }

    // The vectorscope: every sample split between the four nearest points (bands of rows, summed),
    // then a slight glow.
    const int vs = std::max(32, req.vectorSize);
    const float vScale = vs * kVectorReach * std::max(0.25f, req.vectorZoom), vHalf = vs / 2.0f;
    auto& vecParts = buffers.vector;
    if (req.vector) {
        for (int b = 0; b < bands; ++b)
            jobs.push_back([&, b] {
                std::vector<float>& vec = vecParts[static_cast<size_t>(b)];
                vec.assign(static_cast<size_t>(vs) * vs, 0.0f);
                const auto [r0, r1] = bandRows(b);
                forRows(r0, r1, nullptr, [&](size_t, const Px& p) {
                    const float y = k.kr * p.r + k.kg * p.g + k.kb * p.b;
                    const float fx = vHalf + (p.b - y) * cbScale * vScale - 0.5f, fy = vHalf - (p.r - y) * crScale * vScale - 0.5f;
                    const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
                    if (x0 < 0 || y0 < 0 || x0 + 1 >= vs || y0 + 1 >= vs) return;
                    const float ax = fx - x0, ay = fy - y0;
                    float* q = &vec[static_cast<size_t>(y0) * vs + x0];
                    q[0] += (1 - ax) * (1 - ay), q[1] += ax * (1 - ay), q[vs] += (1 - ax) * ay, q[vs + 1] += ax * ay;
                });
            });
        after.push_back([&] {
            std::vector<float>& vec = vecParts[0];
            for (size_t b = 1; b < static_cast<size_t>(bands); ++b)
                for (size_t i = 0; i < vec.size(); ++i) vec[i] += vecParts[b][i];
            // Glow: the sharp trace plus a halo some 2 px wide (two 1-2-1 blurs each way), so a flat
            // colour such as a bar shows as a spot, as on a phosphor screen.
            std::vector<float> blur = vec, tmp(vec.size(), 0.0f);
            for (int pass = 0; pass < 2; ++pass) {
                std::fill(tmp.begin(), tmp.end(), 0.0f);
                for (int y = 0; y < vs; ++y)
                    for (int x = 1; x < vs - 1; ++x) {
                        const size_t i = static_cast<size_t>(y) * vs + x;
                        tmp[i] = 0.25f * blur[i - 1] + 0.5f * blur[i] + 0.25f * blur[i + 1];
                    }
                std::fill(blur.begin(), blur.end(), 0.0f);
                for (int y = 1; y < vs - 1; ++y)
                    for (int x = 0; x < vs; ++x) {
                        const size_t i = static_cast<size_t>(y) * vs + x;
                        blur[i] = 0.25f * tmp[i - vs] + 0.5f * tmp[i] + 0.25f * tmp[i + vs];
                    }
            }
            std::vector<float> soft(vec.size());
            for (size_t i = 0; i < soft.size(); ++i) soft[i] = 0.4f * vec[i] + 0.6f * blur[i] * 2.0f;
            // A typical point: the samples spread over some 2 % of the square.
            const Glow glow(static_cast<float>(vs) * vs * 0.02f / std::max(1, n), gain);
            Image& img = out->vector;
            img.w = img.h = vs;
            img.px.assign(static_cast<size_t>(vs) * vs, 0);
            for (int y = 0; y < vs; ++y)
                for (int x = 0; x < vs; ++x) {
                    const size_t i = static_cast<size_t>(y) * vs + x;
                    const float v = glow(soft[i]);
                    if (v <= 0) continue;
                    Tint t = kWhite;
                    if (req.vectorColor) {
                        // The hue of the point's place, at full brightness, fading to white in the middle.
                        const float cb = (x + 0.5f - vHalf) / vScale, cr = (vHalf - y - 0.5f) / vScale;
                        float r, g, b;
                        ToRgb({0.5f, cb, cr}, k, &r, &g, &b);
                        const float lo = std::min({r, g, b}), hi = std::max({r, g, b}), span = std::max(1e-4f, hi - lo);
                        const float sat = std::min(1.0f, std::sqrt(cb * cb + cr * cr) * 5.0f);
                        t = {1 - sat + sat * (r - lo) / span, 1 - sat + sat * (g - lo) / span, 1 - sat + sat * (b - lo) / span};
                        t = {0.3f + 0.7f * t.r, 0.3f + 0.7f * t.g, 0.3f + 0.7f * t.b};
                    }
                    img.px[i] = Pack(t.r * v, t.g * v, t.b * v, v);
                }
        });
    }

    // The CIE 1931 diagram: each sample's chromaticity, from its linear light in the video's primaries.
    const int cs = std::max(32, req.cieSize);
    auto& ciePlanes = buffers.cie;
    std::vector<int> cieCounted;
    if (req.cie) {
        cieCounted.assign(static_cast<size_t>(bands), 0);
        for (int b = 0; b < bands; ++b)
            jobs.push_back([&, b] {
                std::vector<float>& plane = ciePlanes[static_cast<size_t>(b)];
                plane.assign(static_cast<size_t>(cs) * cs, 0.0f);
                float lut[1025];
                for (int i = 0; i <= 1024; ++i) lut[i] = Linearize(req.cieTransfer, i / 1024.0f);
                auto lin = [&lut](float v) {
                    const float f = std::clamp(v, 0.0f, 1.0f) * 1024.0f;
                    const int i = std::min(1023, static_cast<int>(f));
                    return lut[i] + (lut[i + 1] - lut[i]) * (f - i);
                };
                float m[9];
                RgbToXyz(req.ciePrimaries, m);
                const float scale = cs / std::max(kCieX, kCieY), ox = (cs - kCieX * scale) / 2, oy = (cs - kCieY * scale) / 2;
                int counted = 0;
                const auto [r0, r1] = bandRows(b);
                forRows(r0, r1, nullptr, [&](size_t, const Px& p) {
                    const float r = lin(p.r), g = lin(p.g), bb = lin(p.b);
                    const float X = m[0] * r + m[1] * g + m[2] * bb, Y = m[3] * r + m[4] * g + m[5] * bb, Z = m[6] * r + m[7] * g + m[8] * bb;
                    const float s = X + Y + Z;
                    if (s < 1e-5f) return;  // black has no colour
                    const float fx = X / s * scale + ox - 0.5f, fy = cs - (Y / s * scale + oy) - 0.5f;
                    const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
                    if (x0 < 0 || y0 < 0 || x0 + 1 >= cs || y0 + 1 >= cs) return;
                    const float ax = fx - x0, ay = fy - y0;
                    float* q = &plane[static_cast<size_t>(y0) * cs + x0];
                    q[0] += (1 - ax) * (1 - ay), q[1] += ax * (1 - ay), q[cs] += (1 - ax) * ay, q[cs + 1] += ax * ay;
                    ++counted;
                });
                cieCounted[static_cast<size_t>(b)] = counted;
            });
        after.push_back([&] {
            std::vector<float>& plane = ciePlanes[0];
            int counted = cieCounted[0];
            for (size_t b = 1; b < static_cast<size_t>(bands); ++b) {
                for (size_t i = 0; i < plane.size(); ++i) plane[i] += ciePlanes[b][i];
                counted += cieCounted[b];
            }
            const Glow glow(static_cast<float>(cs) * cs * 0.005f / std::max(1, counted), gain);
            Image& img = out->cie;
            img.w = img.h = cs;
            img.px.assign(static_cast<size_t>(cs) * cs, 0);
            for (size_t i = 0; i < plane.size(); ++i) {
                const float v = glow(plane[i]);
                if (v > 0) img.px[i] = Pack(kWhite.r * v, kWhite.g * v, kWhite.b * v, v);
            }
        });
    }

    RunAll(jobs, threaded);
    RunAll(after, threaded);
}

const Image& CieBackground(int size) {
    static std::mutex lock;
    static Image cached;
    std::lock_guard guard(lock);
    size = std::max(32, size);
    if (cached.w == size) return cached;
    const std::vector<Xy>& locus = SpectralLocus();
    // XYZ -> linear BT.709 R, G, B.
    const float inv[9] = {3.2404542f, -1.5371385f, -0.4985314f, -0.9692660f, 1.8760108f,
                          0.0415560f, 0.0556434f, -0.2040259f, 1.0572252f};
    cached.w = cached.h = size;
    cached.px.assign(static_cast<size_t>(size) * size, 0);
    const float scale = size / std::max(kCieX, kCieY), ox = (size - kCieX * scale) / 2, oy = (size - kCieY * scale) / 2;
    for (int py = 0; py < size; ++py)
        for (int px = 0; px < size; ++px) {
            const float x = (px + 0.5f - ox) / scale, y = (size - py - 0.5f - oy) / scale;
            if (y <= 0.001f) continue;
            // Inside the locus and the purple line: crossings of a ray to the right.
            bool inside = false;
            for (size_t i = 0, j = locus.size() - 1; i < locus.size(); j = i++) {
                const Xy a = locus[i], b = locus[j];
                if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) inside = !inside;
            }
            if (!inside) continue;
            const float X = x / y, Y = 1, Z = (1 - x - y) / y;
            float c[3];
            for (int i = 0; i < 3; ++i) c[i] = std::max(0.0f, inv[i * 3] * X + inv[i * 3 + 1] * Y + inv[i * 3 + 2] * Z);
            const float m = std::max({c[0], c[1], c[2], 1e-6f});
            for (float& v : c) v = std::pow(v / m, 1 / 2.2f) * 0.42f;  // dim: the trace goes on top
            cached.px[static_cast<size_t>(py) * size + px] = Pack(c[0], c[1], c[2], 1.0f);
        }
    return cached;
}

Rgb PixelAverage(const Frame& f, int x, int y, int radius) {
    Rgb out;
    if (!f.data || f.w <= 0 || f.h <= 0) return out;
    const int x0 = std::clamp(x - radius, 0, f.w - 1), x1 = std::clamp(x + radius, 0, f.w - 1);
    const int y0 = std::clamp(y - radius, 0, f.h - 1), y1 = std::clamp(y + radius, 0, f.h - 1);
    double r = 0, g = 0, b = 0;
    int n = 0;
    for (int yy = y0; yy <= y1; ++yy) {
        const uint8_t* row = f.data + static_cast<size_t>(yy) * f.stride;
        for (int xx = x0; xx <= x1; ++xx) {
            const Px p = f.deep ? Fetch<true>(row, xx) : Fetch<false>(row, xx);
            r += p.r, g += p.g, b += p.b;
            ++n;
        }
    }
    if (!n) return out;
    out.r = static_cast<float>(r / n);
    out.g = static_cast<float>(g / n);
    out.b = static_cast<float>(b / n);
    return out;
}

void HueSat(const Rgb& c, float* hue, float* sat) {
    const float hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b}), d = hi - lo;
    *sat = hi > 0 ? d / hi : 0;
    float hh = 0;
    if (d > 1e-6f) {
        if (hi == c.r) hh = std::fmod((c.g - c.b) / d, 6.0f);
        else if (hi == c.g) hh = (c.b - c.r) / d + 2;
        else hh = (c.r - c.g) / d + 4;
        hh *= 60;
        if (hh < 0) hh += 360;
    }
    *hue = hh;
}

}  // namespace scopes
