#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Colour for one screen and one video as plain code, without Windows: reading the screen's own data
// (EDID), judging its gamut, building a display profile, and choosing what mpv is told for this
// screen and this file. app/player/ScreenColor collects the facts (gfx/DisplayInfo, mpv's
// video-params) and applies the answer.
namespace displaycolor {

struct Xy {
    double x = 0, y = 0;
};

// CIE 1931 xy of a display's red, green and blue primaries and its white point; all zero when unknown.
struct Gamut {
    Xy r, g, b, w;
    bool Known() const { return r.x > 0 && r.y > 0 && g.x > 0 && g.y > 0 && b.x > 0 && b.y > 0 && w.x > 0 && w.y > 0; }
};

inline constexpr Gamut kSrgb{{0.640, 0.330}, {0.300, 0.600}, {0.150, 0.060}, {0.3127, 0.3290}};
inline constexpr Gamut kDciP3{{0.680, 0.320}, {0.265, 0.690}, {0.150, 0.060}, {0.3127, 0.3290}};  // with D65: Display P3
inline constexpr Gamut kBt2020{{0.708, 0.292}, {0.170, 0.797}, {0.131, 0.046}, {0.3127, 0.3290}};

double Area(const Gamut& g);  // of the primaries' triangle, in xy
// The part (0..1) of `target`'s area that `panel` covers. By area in xy: not colorimetry, but it
// compares screens with each other and against the standards the way spec sheets do.
double Coverage(const Gamut& panel, const Gamut& target);
// Clearly wider than sRGB (its triangle at least 12 % larger): sRGB video looks oversaturated on such a
// screen unless something converts it.
bool IsWide(const Gamut& g);

// --- the screen's EDID ---------------------------------------------------------------------------

struct Edid {
    bool valid = false;
    std::string maker;  // "GSM" (LG), "GBT" (Gigabyte)
    unsigned product = 0;
    std::string name;  // the monitor-name descriptor, "LG ULTRAGEAR"
    int year = 0;
    int bitsPerChannel = 0;  // 0 = not stated
    double gamma = 0;        // 0 = not stated
    Gamut gamut;             // from the base block; not Known() when the screen leaves it zero
    bool pq = false, hlg = false;  // the HDR static metadata block's transfer functions
    bool bt2020 = false;           // the colorimetry block lists BT.2020 RGB or YCC
    double maxNits = 0, maxAverageNits = 0, minNits = 0;  // 0 = not stated
};

// The base block and the CTA-861 extension blocks (HDR and colorimetry). A short or foreign blob gives
// valid = false.
Edid ParseEdid(const uint8_t* data, size_t size);

// --- display profile ----------------------------------------------------------------------------

enum class Curve { Gamma22, Gamma24, Srgb };

// The curve's EOTF: encoded 0..1 to linear 0..1.
double CurveEotf(Curve curve, double v);

// An ICC v2 matrix/TRC display profile: the primaries and white point of `gamut`, adapted to D50 with
// Bradford, and a 1024-point sampled curve. What mpv's icc-profile turns into a 3D LUT.
std::vector<uint8_t> MakeProfile(const Gamut& gamut, Curve curve, const std::string& description);

// A file-name stem for that profile: the same gamut and curve give the same name.
std::string ProfileKey(const Gamut& gamut, Curve curve);

// The description text of an ICC profile ("sRGB IEC61966-2.1"); empty when there is none or the bytes are
// not a profile. Windows' stock sRGB profile says nothing about a screen, so it does not count as one.
std::string ProfileDescription(const uint8_t* data, size_t size);
bool IsStockSrgbProfile(const std::string& description);

// --- screen, file, choice, plan --------------------------------------------------------------------

struct Screen {
    std::string name;
    Gamut gamut;      // what Windows reports for the screen (its EDID)
    double gamma = 0;  // the EDID's gamma, 0 = not stated
    int bits = 0;      // bits per channel on the wire now, 0 = unknown
    bool hdrOn = false;
    bool hdrSupported = false;
    bool managed = false;  // Windows converts SDR to the screen itself (automatic colour management)
    double peakNits = 0;   // the brightest white Windows says the screen shows
    double sdrWhiteNits = 0;  // the SDR brightness slider, only reported with HDR on
    std::string profile;      // a profile of the user's for this screen: not Windows' stock sRGB one
};

// The file as mpv decodes it. The names are mpv's ("bt.709", "bt.601-525", "pq", "limited").
struct Clip {
    bool video = false;
    std::string pixelFormat, matrix, primaries, gamma, levels;
    bool markedMatrix = false, markedPrimaries = false, markedGamma = false, markedLevels = false;  // set in the file itself
    int width = 0, height = 0;
    double maxLuma = 0, maxCll = 0, maxFall = 0;
    int dolbyVisionProfile = 0;  // 0 = none
    bool hdr10Plus = false;

    bool Hdr() const { return gamma == "pq" || gamma == "hlg"; }
    int Marked() const { return int(markedMatrix) + int(markedPrimaries) + int(markedGamma) + int(markedLevels); }
};

int BitDepth(const std::string& pixelFormat);        // 8, 10, 12...; 0 when the name is not known
std::string Subsampling(const std::string& pixelFormat);  // "4:2:0", "4:2:2", "4:4:4"; "" when not known

struct Choice {
    enum class Mode { Auto, Srgb, Profile } mode = Mode::Auto;
    std::string profile;  // Mode::Profile: the file
    enum class Gamma { AsVideo, Srgb, G22, G24 } gamma = Gamma::AsVideo;
    int intent = 1;  // 0 perceptual, 1 relative colorimetric, 2 saturation, 3 absolute
};

enum class Route {
    None,            // nothing is playing
    Plain,           // the player adds nothing: the screen is plain sRGB, or the user chose it
    WindowsManaged,  // Windows converts SDR to the screen: sRGB goes out as it is, or the colour would be fixed twice
    Hdr,             // Windows HDR is on: mpv reads the screen's peak and SDR white from Windows
    UserProfile,     // a measured profile (the user's own file, or the one Windows has for the screen)
    ScreenProfile,   // a profile built from the screen's own primaries
};

struct Plan {
    Route route = Route::None;
    bool toneMapped = false;  // an HDR file on a screen that is not in HDR mode
    std::string profileFile;  // UserProfile
    Gamut built;              // ScreenProfile: what the profile is built from
    Curve builtCurve = Curve::Gamma24;
    // mpv options this plan sets; nullopt leaves mpv's own default.
    std::optional<std::string> targetPrim, targetTrc, gamutMapping, ditherDepth, iccIntent;

    bool UsesProfile() const { return route == Route::UserProfile || route == Route::ScreenProfile; }
};

// What to tell mpv for this screen and this file. The rule that matters: where Windows manages colour
// itself (automatic colour management, HDR mode), the player must not convert as well.
Plan Decide(const Screen& screen, const Clip& clip, const Choice& choice);

}  // namespace displaycolor
