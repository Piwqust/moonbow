#pragma once
// Video scopes: what a colorist reads off a frame. Pure computation, no Windows or UI, safe on any
// thread: app/player/VideoFeed grabs frames from mpv and runs Analyze on its worker; the tests check
// it on synthetic frames.
//
// Input is a frame of full-range R'G'B' in the video's own transfer (gamma-encoded): 16 bits per
// channel (mpv screenshot-raw "rgba64") or 8 (BGRx, "bgr0"). 0 is video black and full scale video
// white, so a limited-range source's 16..235 (64..940) reads 0..100 %. Luma and colour difference
// follow the chosen matrix (BT.709, BT.601 or BT.2020), as a hardware scope set to that standard.
//
// Each scope comes back as an image of the size the window draws it at, pixel for pixel: every
// sample lands where its exact level falls (split between the two nearest rows or points), the
// traces glow by how many samples fall on a point, as on a phosphor screen. Work is split over
// threads (the waveform by columns, the parade by channel, the rest by scope).

#include <array>
#include <cstdint>
#include <vector>

namespace scopes {

enum class Matrix { Bt709, Bt601, Bt2020 };

struct Coeffs {
    float kr, kg, kb;
};
Coeffs CoeffsOf(Matrix m);

// Normalized Y' (0..1) and Cb, Cr (-0.5..0.5).
struct Ycc {
    float y, cb, cr;
};
Ycc ToYcc(float r, float g, float b, const Coeffs& k);
void ToRgb(const Ycc& c, const Coeffs& k, float* r, float* g, float* b);

// The colour bars' six targets on the vectorscope, at 75 % or 100 % (`level` 0.75 / 1).
struct Target {
    const char* name;  // "R", "Mg", "B", "Cy", "G", "Yl"
    float cb, cr;
};
std::array<Target, 6> BarTargets(const Coeffs& k, float level);

// The skin tone line (the I axis): where faces of every complexion fall, 123° from +Cb.
inline constexpr float kSkinLineDeg = 123.0f;

// Where a chroma pair lands in the vectorscope's square of side `size`: 0.5 of chroma reaches
// kVectorReach of the half side at zoom 1 (so the 100 % targets sit inside the circle).
inline constexpr float kVectorReach = 0.9f;
struct Point {
    float x, y;
};
Point VectorPos(float cb, float cr, float size, float zoom);

// --- the CIE 1931 chromaticity diagram ------------------------------------------------------------

enum class Primaries { Bt709, P3, Bt2020 };
enum class Transfer { Bt1886, Srgb, Pq, Hlg, Linear };
struct Xy {
    float x, y;
};
inline constexpr Xy kD65{0.3127f, 0.3290f};
// The spectral locus of the CIE 1931 2° observer, 380..700 nm; the line from its last point to its
// first is the purple line. LocusAt: the point of a wavelength it has (every 10 nm), else D65.
const std::vector<Xy>& SpectralLocus();
Xy LocusAt(int nm);
std::array<Xy, 3> PrimariesXy(Primaries p);  // R, G, B
// The diagram's area: x 0..kCieX, y 0..kCieY, drawn into a square of side `size`.
inline constexpr float kCieX = 0.8f, kCieY = 0.9f;
Point CiePos(Xy c, float size);
// The horseshoe filled with its colours, dim, for under the trace; made once per size. UI thread.
struct Image;
const Image& CieBackground(int size);

// --- the analysis ---------------------------------------------------------------------------------

// A bitmap for Direct2D: premultiplied BGRA, top row first. Traces are colour over transparent,
// drawn on the scope's dark screen.
struct Image {
    int w = 0, h = 0;
    std::vector<uint32_t> px;
};

enum class WaveMode : uint8_t {
    Luma,       // Y' alone
    Rgb,        // R, G and B over each other (white where they agree)
    Color,      // Y' in the colours of the pixels themselves
    ParadeRgb,  // R | G | B side by side
    ParadeYcc,  // Y' | Cb | Cr side by side
};

struct Frame {
    const uint8_t* data = nullptr;
    int w = 0, h = 0, stride = 0;
    bool deep = false;  // RGBA, 16 bits a channel; else BGRx, 8 bits
};

inline constexpr int kHistBins = 1024;  // the histograms: 10-bit levels

struct Request {
    Matrix matrix = Matrix::Bt709;
    bool waveform = false;
    WaveMode waveMode = WaveMode::Luma;
    int waveW = 512, waveH = 256;  // the image, in the window's pixels
    bool parade = false;
    WaveMode paradeMode = WaveMode::ParadeRgb;
    int paradeW = 512, paradeH = 256;
    bool vector = false;
    float vectorZoom = 1;     // 1, 2 or 4: low-saturation pictures fill more of the circle
    bool vectorColor = true;  // each point in its own hue; false: one neutral trace
    int vectorSize = 256;
    bool cie = false;
    int cieSize = 256;
    Primaries ciePrimaries = Primaries::Bt709;  // the video's, to place its colours on the diagram
    Transfer cieTransfer = Transfer::Bt1886;
    float gain = 1;           // trace brightness: 0.25 (faint) .. 4 (bright)
    int maxSamples = 1 << 22;  // pixels read at most, evenly spaced (all of 1080p, every 2nd of 4K)
    int threads = 0;           // 0: as many as useful
};

struct Stats {
    float yMin = 0, yAvg = 0, yMax = 0;  // luma, 0..1
    float clipped = 0;  // share of pixels with a channel at full scale
    float crushed = 0;  // share of pixels with a channel at 0
    float avgR = 0, avgG = 0, avgB = 0;
    float avgCb = 0, avgCr = 0;
    int samples = 0;
};

struct Result {
    int frameW = 0, frameH = 0;
    int stepX = 1, stepY = 1;  // every stepX-th pixel of every stepY-th row was read
    bool deep = false;         // read at 16 bits
    Image waveform, parade, vector, cie;
    std::array<std::vector<uint32_t>, 4> hist;  // Y', R, G, B: kHistBins each
    Stats stats;
};

// The big buffers a reading fills (a job each), kept for the next one: allocating and paging them in
// anew each time was real work. One per analysing thread.
struct Scratch {
    std::array<std::vector<uint16_t>, 8> counts;  // the waveform's strips, then the parade's
    std::array<std::vector<float>, 4> hue;        // the coloured waveform's strips
    std::array<std::vector<float>, 4> vector, cie;  // the vectorscope's and the diagram's bands
};

void Analyze(const Frame& frame, const Request& req, Result* out, Scratch* scratch = nullptr);
inline void Analyze(const uint8_t* bgrx, int w, int h, int stride, const Request& req, Result* out) {
    Analyze(Frame{bgrx, w, h, stride, false}, req, out);
}

// The average R'G'B' (0..1) of the square of side 2 * radius + 1 around (x, y), clipped to the frame.
struct Rgb {
    float r = 0, g = 0, b = 0;
};
Rgb PixelAverage(const Frame& frame, int x, int y, int radius);
inline Rgb PixelAverage(const uint8_t* bgrx, int w, int h, int stride, int x, int y, int radius) {
    return PixelAverage(Frame{bgrx, w, h, stride, false}, x, y, radius);
}

// Hue in degrees (0..360, red 0) and saturation (0..1) of R'G'B', as HSV.
void HueSat(const Rgb& c, float* hue, float* sat);

}  // namespace scopes
