#pragma once
// Offline 4x4 PNG thumbnail contact sheet builder and headless A-B clip exporter (the packets as they
// are, or re-encoded to MP4 / GIF).

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <string>
#include <utility>
#include <vector>

struct MpvApi;

namespace video {

struct ContactSheetPlan {
    int cols = 4;
    int rows = 4;
    int tileW = 320;
    int tileH = 180;
    int gap = 12;
    int margin = 16;
    int headerH = 44;
    int canvasW = 0;
    int canvasH = 0;
    std::vector<double> timestamps;
};

inline ContactSheetPlan PlanContactSheet(double duration, int cols = 4, int rows = 4, int tileW = 320, int tileH = 180) {
    ContactSheetPlan plan;
    plan.cols = std::max(1, cols);
    plan.rows = std::max(1, rows);
    plan.tileW = std::max(64, tileW);
    plan.tileH = std::max(36, tileH);
    plan.canvasW = plan.margin * 2 + plan.cols * plan.tileW + (plan.cols - 1) * plan.gap;
    plan.canvasH = plan.margin * 2 + plan.headerH + plan.rows * plan.tileH + (plan.rows - 1) * plan.gap;
    if (!std::isfinite(duration) || duration <= 0.0) return plan;

    const int count = plan.cols * plan.rows;
    plan.timestamps.reserve(static_cast<size_t>(count));
    const double start = duration * 0.05;
    const double span = duration * 0.90;
    for (int i = 0; i < count; ++i) {
        const double t = count == 1 ? duration * 0.5 : start + span * static_cast<double>(i) / static_cast<double>(count - 1);
        plan.timestamps.push_back(std::clamp(t, 0.0, duration));
    }
    return plan;
}

bool GenerateContactSheet(const MpvApi& api, HMODULE mpvModule, const std::wstring& videoPath, double duration,
                          const std::wstring& outPngPath, const std::atomic<bool>* cancel = nullptr);

// --- A-B clips: what the encoding instance is given for each format (pure, so a test can read it) ---

enum class ClipFormat { Copy, Mp4, Gif, Mp3, Flac };  // Copy: the packets as they are, in Matroska (no re-encoding)

// The format a save path asks for by its extension; anything unknown (.mkv) is the copy.
inline ClipFormat ClipFormatOf(const std::wstring& path) {
    const size_t dot = path.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? std::wstring() : path.substr(dot + 1);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(std::towlower(c));
    return ext == L"mp4"    ? ClipFormat::Mp4
           : ext == L"gif"  ? ClipFormat::Gif
           : ext == L"mp3"  ? ClipFormat::Mp3
           : ext == L"flac" ? ClipFormat::Flac
                            : ClipFormat::Copy;
}

struct ClipSource {  // the playing file, as the picture chain needs it
    double fps = 0;
    bool hasAudio = false;
    bool hdr = false;  // PQ or HLG: tone-mapped to SDR for MP4 and GIF
    int64_t aid = 0;   // the audio track to keep when one is encoded, 0 mpv's pick
    double duration = 0;
};

inline constexpr double kGifMaxSeconds = 60;  // a longer GIF is tens of megabytes

using ClipOptions = std::vector<std::pair<std::string, std::string>>;

// mpv options of the encoding instance. MP4: H.264 8-bit 4:2:0 at most 1080 high, BT.709 in limited range
// whatever the source was (HDR is tone-mapped first), AAC stereo. GIF: at most 480 wide and 15 fps, with a
// palette made from the clip itself. MP3 at 256 kbit/s and FLAC: the sound alone, its channels kept (MP3
// takes two). Copy: none (the exporter records the packets).
inline ClipOptions PlanClip(ClipFormat format, const ClipSource& src) {
    // HDR to SDR on the CPU: linear light, BT.709 primaries, a filmic curve, BT.709 limited range again.
    const std::string toSdr =
        "zscale=t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,tonemap=tonemap=hable:desat=0,"
        "zscale=t=bt709:m=bt709:r=tv,format=yuv420p";
    ClipOptions o;
    if (format == ClipFormat::Mp3)
        o = {{"vid", "no"}, {"oac", "libmp3lame"}, {"oacopts", "b=256k"}, {"audio-channels", "stereo"}};
    if (format == ClipFormat::Flac) o = {{"vid", "no"}, {"oac", "flac"}};
    if (format == ClipFormat::Mp4) {
        // An even height (4:2:0) and never above 1080.
        const std::string size = "scale=w=-2:h='trunc(min(1080,ih)/2)*2':flags=lanczos";
        const std::string chain =
            src.hdr ? size + "," + toSdr : size + ":out_color_matrix=bt709:out_range=tv,format=yuv420p";
        o = {{"ovc", "libx264"},
             {"ovcopts", "crf=20,preset=fast,colorspace=bt709,color_primaries=bt709,color_trc=bt709,color_range=tv"},
             {"ofopts", "movflags=+faststart"},
             {"vf", "lavfi=[" + chain + "]"}};
        if (src.hasAudio) {
            o.push_back({"oac", "aac"});
            o.push_back({"oacopts", "b=192k"});
            o.push_back({"audio-channels", "stereo"});
        } else {
            o.push_back({"aid", "no"});
        }
    } else if (format == ClipFormat::Gif) {
        char fps[16];
        snprintf(fps, sizeof fps, "%g", src.fps > 0 ? std::min(15.0, src.fps) : 15.0);
        const std::string size = "scale=w='min(480,iw)':h=-2:flags=lanczos";
        // RGB with BT.709's matrix (the frames carry it), labelled sRGB so the palette filter does not warn.
        const std::string rgb = "format=rgb24,setparams=color_primaries=bt709:color_trc=iec61966-2-1:colorspace=gbr:range=pc";
        const std::string chain = std::string("fps=") + fps + "," +
                                  (src.hdr ? size + "," + toSdr + ",scale=out_range=full," + rgb
                                           : size + ":out_range=full," + rgb);
        o = {{"ovc", "gif"},
             {"aid", "no"},
             {"lavfi-complex", "[vid1]" + chain +
                                   ",split[a][b];[a]palettegen=stats_mode=diff[p];"
                                   "[b][p]paletteuse=dither=bayer:bayer_scale=5:diff_mode=rectangle[vo]"}};
    }
    if (src.aid > 0 && format != ClipFormat::Copy && format != ClipFormat::Gif) o.push_back({"aid", std::to_string(src.aid)});
    return o;
}

// `info` says what the file is (for the picture chain of MP4 and GIF); the extension of `outPath` picks the format.
// `percent` follows the work. False, and no file left, when it fails, is cancelled or would write over its source.
bool ExportAbClip(const MpvApi& api, const std::wstring& videoPath, double startSec, double endSec,
                  const std::wstring& outPath, const ClipSource& info = {}, const std::atomic<bool>* cancel = nullptr,
                  std::atomic<int>* percent = nullptr);

}  // namespace video
