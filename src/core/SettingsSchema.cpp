#include "SettingsSchema.h"

#include "Config.h"
#include "Log.h"
#include "Paths.h"
#include "../audio/LoopbackSupport.h"
#include "../audio/Loudness.h"
#include "../library/MediaTypes.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <thread>
#include <tuple>
#include <unordered_map>

// Source of truth: design/ref/Settings-*.png (19 frames) and design/ref/components/*.png.
// English labels follow the design word for word, except for obvious typos and VLC branding:
//   "Only allow one VLC window"   -> "Only allow one Moonbow window"
//   "Give VLC real-time priority" -> "Give Moonbow real-time priority"
//   second "Last.fm username"     -> "Last.fm password" (copy-paste slip in the frame)
//   "include subtitles"           -> "Include subtitles"
//   "Full base"                   -> "Full bass" (EQ presets), "1 KHz" -> "1 kHz"
//   "FM5 / Peak"                  -> "RMS / Peak" (compressor)
//   accent color: 9 hues          -> 5 grey tones (monochrome redesign, DESIGN.md §1)
// Rows marked Inferred() sit below the visible part of a frame (or behind a collapsed
// "Advanced Options") and were chosen to complete the section sensibly.

namespace settings {

namespace {

using W = std::wstring;

// --- mpv value builders -------------------------------------------------------------------

std::string Num(double d) {
    return json::FormatNumber(d);
}

double DbToLinear(double db) {
    return std::pow(10.0, db / 20.0);
}

struct LangInfo {
    const char* id;
    const wchar_t* en;
    const wchar_t* ru;
    const char* mpv;  // alang / slang list
};

const LangInfo kLanguages[] = {
    {"ru", L"Russian", L"Русский", "ru,rus"},
    {"en", L"English", L"Английский", "en,eng"},
    {"uk", L"Ukrainian", L"Украинский", "uk,ukr"},
    {"kk", L"Kazakh", L"Казахский", "kk,kaz"},
    {"de", L"German", L"Немецкий", "de,ger,deu"},
    {"fr", L"French", L"Французский", "fr,fre,fra"},
    {"es", L"Spanish", L"Испанский", "es,spa"},
    {"it", L"Italian", L"Итальянский", "it,ita"},
    {"pt", L"Portuguese", L"Португальский", "pt,por"},
    {"pl", L"Polish", L"Польский", "pl,pol"},
    {"tr", L"Turkish", L"Турецкий", "tr,tur"},
    {"ar", L"Arabic", L"Арабский", "ar,ara"},
    {"id", L"Indonesian", L"Индонезийский", "id,ind"},
    {"ja", L"Japanese", L"Японский", "ja,jpn"},
    {"zh", L"Chinese", L"Китайский", "zh,chi,zho"},
    {"ko", L"Korean", L"Корейский", "ko,kor"},
};

const char* LangMpv(std::string_view id) {
    for (const LangInfo& l : kLanguages)
        if (id == l.id) return l.mpv;
    return nullptr;
}

// "app" -> Moonbow's interface language (what the user reads, whatever Windows is in); "system" ->
// the Windows UI language; "original" -> nothing (mpv picks the default track).
std::optional<std::string> LanguageList(const Config& c, const char* key) {
    std::string id = c.GetString(key);
    if (id == "app") {  // the interface's language, also one from a translation file ("uk", "pt-BR")
        id = c.GetString("general.language");
        id = id.substr(0, id.find('-'));
    }
    if (id == "original" || id.empty()) return std::nullopt;
    if (id != "system") {
        const char* mpv = LangMpv(id);
        return std::string(mpv ? mpv : id);
    }
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    if (LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), name, LOCALE_NAME_MAX_LENGTH, 0) <= 0)
        return std::nullopt;
    std::string code = json::ToUtf8(name);
    code = code.substr(0, code.find('-'));
    if (code.empty()) return std::nullopt;
    const char* mpv = LangMpv(code);
    return std::string(mpv ? mpv : code.c_str());
}

std::optional<std::string> BuildAlang(const Config& c) {
    return LanguageList(c, "audio.language");
}

std::optional<std::string> BuildSlang(const Config& c) {
    return LanguageList(c, "subtitles.language");
}

std::optional<std::string> BuildVid(const Config& c) {
    if (!c.GetBool("video.enabled")) return "no";
    return std::nullopt;
}

std::optional<std::string> BuildAid(const Config& c) {
    if (!c.GetBool("audio.enabled")) return "no";
    int track = c.GetInt("playback.audioTrack");
    if (track > 0) return std::to_string(track);
    return std::nullopt;
}

std::optional<std::string> BuildSid(const Config& c) {
    if (!c.GetBool("subtitles.enabled")) return "no";
    int track = c.GetInt("playback.subtitleTrack");
    if (track > 0) return std::to_string(track);
    return std::nullopt;
}

std::optional<std::string> BuildLoopFile(const Config& c) {
    return c.GetString("playback.repeat") == "one" ? "inf" : "no";
}

std::optional<std::string> BuildLogFile(const Config& c) {
    if (!c.GetBool("general.saveLog")) return std::nullopt;
    std::string file = c.GetString("general.logFile");
    if (file.empty()) {
        const std::wstring dir = LogDir();
        if (dir.empty()) return std::nullopt;
        file = json::ToUtf8(dir + L"\\mpv.log");
    }
    return file;
}

// 0 = automatic. FFmpeg's own choice (cores + 1, up to 16) keeps a few full frames per thread:
// about 1 GB for 4K software decoding on a 32-thread CPU. Six threads still decode 4K H.264
// several times faster than real time.
std::optional<std::string> BuildDecodeThreads(const Config& c) {
    const double n = c.GetDouble("performance.decodeThreads");
    if (n >= 1) return Num(n);
    return std::to_string(AutoDecodeThreads());
}

std::optional<std::string> BuildStartupVolume(const Config& c) {
    double v = c.GetString("audio.startupVolumeMode") == "fixed" ? c.GetDouble("audio.startupVolume")
                                                                   : c.GetDouble("audio.lastVolume");
    return Num(std::clamp(v, 0.0, c.GetDouble("audio.maxVolume")));
}

std::optional<std::string> BuildPriority(const Config& c) {
    if (c.GetBool("performance.realtimePriority")) return "realtime";
    switch (c.GetInt("performance.processPriority")) {
        case -2: return "idle";
        case -1: return "belownormal";
        case 1: return "abovenormal";
        case 2: return "high";
        default: return std::nullopt;
    }
}

// "#RRGGBB" (validated) + opacity in percent -> mpv's "#AARRGGBB".
std::string ArgbColor(std::string rgb, double opacity, const char* fallback) {
    if (rgb.size() != 7) rgb = fallback;
    int alpha = static_cast<int>(std::lround(std::clamp(opacity, 0.0, 100.0) * 255.0 / 100.0));
    static const char kHex[] = "0123456789ABCDEF";
    std::string out = "#";
    out += kHex[alpha >> 4];
    out += kHex[alpha & 15];
    out += rgb.substr(1);
    return out;
}

std::optional<std::string> BuildSubColor(const Config& c) {
    return ArgbColor(c.GetString("subtitles.color"), c.GetDouble("subtitles.opacity"), "#FFFFFF");
}

// Box color for sub-border-style=background-box (and the shadow color in mpv's other styles).
std::optional<std::string> BuildSubBackColor(const Config& c) {
    return ArgbColor(c.GetString("subtitles.backColor"), c.GetDouble("subtitles.backOpacity"), "#000000");
}

std::optional<std::string> BuildSpdif(const Config& c) {
    if (!c.GetBool("audio.passthrough")) return std::nullopt;
    std::string codecs;
    for (auto [key, codec] : {std::pair{"audio.spdifAc3", "ac3"}, std::pair{"audio.spdifEac3", "eac3"},
                              std::pair{"audio.spdifDts", "dts"}, std::pair{"audio.spdifDtsHd", "dts-hd"},
                              std::pair{"audio.spdifTrueHd", "truehd"}})
        if (c.GetBool(key)) codecs += (codecs.empty() ? "" : ",") + std::string(codec);
    if (codecs.empty()) return std::nullopt;
    return codecs;
}

// "yes" keeps mpv's audio output from file to file; "weak" opens it again when the next file's
// sound has another format (sample rate, channels). Opening it again drops the last ~40 ms the
// device still held of the previous file (mpv's WASAPI output closes without playing them out).
// Through the Windows mixer the output has the mixer's format whatever the file has, so keeping it
// changes nothing else. Exclusive mode and passthrough give the device the file's own format: there
// it must follow the file.
std::optional<std::string> BuildGapless(const Config& c) {
    if (!c.GetBool("audio.gapless")) return "no";
    return c.GetBool("audio.exclusive") || c.GetBool("audio.passthrough") ? "weak" : "yes";
}

// Player reads this pseudo option itself (audio/Crossfader.h): seconds of crossfade, 0 = off.
std::optional<std::string> BuildCrossfade(const Config& c) {
    return c.GetBool("audio.crossfade") ? Num(c.GetDouble("audio.crossfadeSeconds")) : std::string("0");
}

std::optional<std::string> BuildSubAuto(const Config& c) {
    if (!c.GetBool("subtitles.autoLoad")) return "no";
    std::string m = c.GetString("subtitles.matching");
    return m.empty() ? std::string("fuzzy") : m;
}

std::optional<std::string> BuildScreenshotDir(const Config& c) {
    std::string dir = c.GetString("video.screenshotDir");
    if (!dir.empty()) return dir;
    PWSTR base = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Pictures, KF_FLAG_CREATE, nullptr, &base))) return std::nullopt;
    std::wstring path = base;
    CoTaskMemFree(base);
    return json::ToUtf8(path + L"\\Moonbow");
}

// Buffering presets: {cache-secs, demuxer-max-bytes in MiB}.
std::optional<std::string> BuildCacheSecs(const Config& c) {
    std::string mode = c.GetString("network.buffering");
    if (mode == "low") return "10";
    if (mode == "high") return "300";
    if (mode == "custom") return Num(std::max(1.0, c.GetDouble("network.cacheNetworkSecs")));
    return "60";
}

std::optional<std::string> BuildDemuxerMaxBytes(const Config& c) {
    std::string mode = c.GetString("network.buffering");
    double mib = 150;
    if (mode == "low") mib = 50;
    if (mode == "high") mib = 500;
    if (mode == "custom") mib = c.GetDouble("network.cacheSize");
    return Num(mib) + "MiB";
}

std::optional<std::string> BuildHttpProxy(const Config& c) {
    std::string proxy = c.GetString("network.httpProxy");
    if (proxy.empty()) return std::nullopt;
    // FFmpeg ignores a proxy without "http://", and the logs find a password by it (RedactSecrets).
    if (proxy.find("://") == std::string::npos) proxy.insert(0, "http://");
    std::string password = c.GetString("network.httpProxyPassword");
    if (password.empty()) return proxy;
    // "http://user@host:port" + password -> "http://user:password@host:port"
    size_t scheme = proxy.find("://");
    size_t hostStart = scheme == std::string::npos ? 0 : scheme + 3;
    size_t at = proxy.find('@', hostStart);
    if (at == std::string::npos) return proxy;  // no user name to attach the password to
    std::string user = proxy.substr(hostStart, at - hostStart);
    if (user.find(':') != std::string::npos) return proxy;
    // Percent-encoded: "@", ":" or "/" in a password would otherwise end the user part early.
    std::string encoded;
    for (unsigned char ch : password) {
        if (std::isalnum(ch) || ch == '-' || ch == '.' || ch == '_' || ch == '~') {
            encoded += static_cast<char>(ch);
        } else {
            static const char kHex[] = "0123456789ABCDEF";
            encoded += '%';
            encoded += kHex[ch >> 4];
            encoded += kHex[ch & 15];
        }
    }
    return proxy.substr(0, hostStart) + user + ":" + encoded + proxy.substr(at);
}

// Read-ahead of files mpv does not cache (local files and discs); streams use cache-secs.
std::optional<std::string> BuildReadahead(const Config& c) {
    if (c.GetString("network.buffering") != "custom") return std::nullopt;
    return Num(std::max(0.05, c.GetDouble("network.cacheLocalSecs")));
}

std::optional<std::string> BuildYtdl(const Config& c) {
    return c.GetBool("network.ytdl") && !YtDlpPath().empty() ? "yes" : "no";
}

// mpv keeps one script-opts list: the yt-dlp Moonbow found, then the user's own options (so they
// win). "%n%" quotes the path, which may contain commas.
std::optional<std::string> BuildScriptOpts(const Config& c) {
    std::string out;
    if (c.GetBool("network.ytdl") && !YtDlpPath().empty()) {
        const std::string path = json::ToUtf8(YtDlpPath());
        out = "ytdl_hook-ytdl_path=%" + std::to_string(path.size()) + "%" + path;
    }
    const std::string user = c.GetString("extensions.scriptOpts");
    if (!user.empty()) out += (out.empty() ? "" : ",") + user;
    if (out.empty()) return std::nullopt;
    return out;
}

std::optional<std::string> BuildDeinterlace(const Config& c) {
    std::string mode = c.GetString("video.deinterlace");
    if (mode == "off") return "no";
    // A specific method is inserted as a video filter (see BuildVf); mpv's own switch stays off.
    if (c.GetString("video.deinterlaceMethod") != "auto") return "no";
    return mode == "on" ? "yes" : "auto";
}

std::optional<std::string> BuildDeband(const Config& c) {
    return c.GetBool("video.deband") ? "yes" : "no";
}

std::optional<std::string> BuildDebandRange(const Config& c) {
    return c.GetBool("video.deband") ? std::optional<std::string>(Num(c.GetDouble("video.debandRange"))) : std::nullopt;
}

// --- image quality (video.quality presets, upscaler, tone mapping) ---
// "balanced" keeps mpv's defaults; "fast" and "high" follow mpv's [fast] and [high-quality]
// profiles, written as single options so that switching back restores each one (the `reset`
// values below are mpv 0.41's defaults).

std::atomic<bool> g_powerSaving{false};

bool QualityIs(const Config& c, const char* preset) {
    return (g_powerSaving ? std::string("fast") : c.GetString("video.quality")) == preset;
}

std::optional<std::string> BuildScale(const Config& c) {
    const std::string up = c.GetString("video.upscaler");
    if (!up.empty() && up != "auto") return up;
    if (QualityIs(c, "fast")) return "bilinear";
    if (QualityIs(c, "high")) return "ewa_lanczossharp";
    return std::nullopt;
}

// libplacebo writes the sizes of a round (ewa) scaler into its shader, so each new window or video size waited up to a
// second for a shader of its own. With this the sizes go in steps of eight pixels: a handful of shaders for all.
std::optional<std::string> BuildPlacebo(const Config& c) {
    return BuildScale(c).value_or("").rfind("ewa_", 0) == 0 ? std::optional<std::string>("dynamic_constants=yes") : std::nullopt;
}

std::optional<std::string> BuildFastScaler(const Config& c) {  // dscale, cscale
    return QualityIs(c, "fast") ? std::optional<std::string>("bilinear") : std::nullopt;
}

std::optional<std::string> BuildFastOff(const Config& c) {  // dither, *-downscaling, sigmoid-upscaling
    return QualityIs(c, "fast") ? std::optional<std::string>("no") : std::nullopt;
}

std::optional<std::string> BuildAntiring(const Config& c) {
    return QualityIs(c, "high") ? std::optional<std::string>("0.6") : std::nullopt;
}

std::optional<std::string> BuildPeakPercentile(const Config& c) {
    return QualityIs(c, "high") ? std::optional<std::string>("99.995") : std::nullopt;
}

std::optional<std::string> BuildContrastRecovery(const Config& c) {
    return QualityIs(c, "high") ? std::optional<std::string>("0.3") : std::nullopt;
}

std::optional<std::string> BuildComputePeak(const Config& c) {
    const std::string v = c.GetString("video.hdrComputePeak");
    if (v == "yes" || v == "no") return v;
    return QualityIs(c, "fast") ? std::optional<std::string>("no") : std::nullopt;
}

std::optional<std::string> BuildTargetPeak(const Config& c) {
    const double nits = c.GetDouble("video.targetPeak");
    return nits > 0 ? std::optional<std::string>(Num(nits)) : std::nullopt;
}

// The value at start; live changes are LiveState's (it also follows the D key and per-file
// deinterlacing).
std::optional<std::string> BuildExtraFrames(const Config& c) {
    const std::string frames = HwdecExtraFrames(c, BuildDeinterlace(c).value_or("no") != "no");
    return frames == "auto" ? std::nullopt : std::optional<std::string>(frames);
}

// --- motion ---

std::optional<std::string> BuildVideoSync(const Config& c) {
    if (c.GetBool("video.smoothMotion")) return "display-resample";
    const std::string s = c.GetString("performance.clockSync");
    if (s == "resample") return "display-resample";
    if (s == "vdrop") return "display-vdrop";
    return std::nullopt;
}

std::optional<std::string> BuildTscale(const Config& c) {
    if (!c.GetBool("video.smoothMotion")) return std::nullopt;
    const std::string blend = c.GetString("video.motionBlend");
    return blend.empty() ? std::nullopt : std::optional<std::string>(blend);
}

// --- GPU shaders: built-in sharpening and the user's own (<data>\shaders) ---

constexpr const char* kCasParam = "moonbow_cas_sharpness";

// vo=gpu (legacy) has no shader parameters; there sharpening stays a CPU filter (BuildVf).
bool GpuSharpen(const Config& c) {
    return c.GetDouble("video.sharpen") > 0 && c.GetString("performance.vo") != "gpu";
}

// "a.glsl|b.hook" -> enabled file names in <data>\shaders (plain names only, no paths).
std::vector<std::string> EnabledShaders(const Config& c) {
    std::vector<std::string> out;
    const std::string list = c.GetString("video.shaders");
    size_t start = 0;
    while (start <= list.size()) {
        size_t bar = list.find('|', start);
        if (bar == std::string::npos) bar = list.size();
        std::string name = list.substr(start, bar - start);
        if (!name.empty() && name.find_first_of("\\/:;") == std::string::npos && name != "." && name != "..")
            out.push_back(std::move(name));
        start = bar + 1;
    }
    return out;
}

// The colorist's view (SetColoristView); UI thread, like every builder.
std::string g_coloristView;
std::string g_coloristAuto;  // the playing video's matrix for colorist.matrix "auto"
double g_coloristOut = 1.0;
double g_gradeSplit = 0;  // SetGradeSplit
std::optional<video::Look> g_look;  // SetLook
std::optional<double> g_measuredLoudnessLufs;
std::optional<double> g_albumLoudnessLufs;
ColorPlan g_colorPlan;  // SetColorPlan

// The colorist's shaders need libplacebo's shader parameters: not on vo=gpu (legacy).
bool ColoristShaders(const Config& c) {
    return c.GetBool("colorist.enabled") && c.GetString("performance.vo") != "gpu";
}

// The grade runs while the tools and the grade are on and it changes something.
bool GradeActive(const Config& c) {
    return ColoristShaders(c) && c.GetBool("colorist.gradeOn") && !GradeOf(c).Neutral();
}

// Its angles are shader parameters too.
bool LookActive(const Config& c) {
    return g_look && c.GetString("performance.vo") != "gpu";
}

// The view's shader goes after every other one: it shows the picture as the others left it.
std::optional<std::string> BuildGlslShaders(const Config& c) {
    std::string list;
    auto add = [&list](const std::wstring& path) { list += (list.empty() ? "" : ";") + json::ToUtf8(path); };
    if (LookActive(c)) add(DataDir() + L"\\cache\\shaders\\moonbow-360.glsl");
    if (GpuSharpen(c)) add(DataDir() + L"\\cache\\shaders\\moonbow-cas.glsl");
    const std::wstring folder = DataDir() + L"\\shaders\\";
    for (const std::string& name : EnabledShaders(c)) {
        const std::wstring path = folder + json::ToWide(name);
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) add(path);  // skip deleted files
    }
    if (GradeActive(c)) add(DataDir() + L"\\cache\\shaders\\moonbow-grade.glsl");
    if (!g_coloristView.empty() && ColoristShaders(c))
        add(DataDir() + L"\\cache\\shaders\\moonbow-view-" + json::ToWide(g_coloristView) + L".glsl");
    return list.empty() ? std::nullopt : std::optional<std::string>(list);
}

std::optional<std::string> BuildShaderOpts(const Config& c) {
    std::string opts;
    auto add = [&opts](const char* name, double v) {
        opts += (opts.empty() ? "" : ",") + std::string(name) + "=" + Num(v);
    };
    if (LookActive(c)) {
        add("moonbow_yaw", g_look->yaw);
        add("moonbow_pitch", g_look->pitch);
        add("moonbow_fov", g_look->fov);
    }
    if (GpuSharpen(c)) add(kCasParam, std::min(1.0, c.GetDouble("video.sharpen") / 10.0));
    if (GradeActive(c)) opts += (opts.empty() ? "" : ",") + grade::ShaderOpts(GradeOf(c), g_gradeSplit, g_coloristOut);
    if (!g_coloristView.empty() && ColoristShaders(c)) {
        add("moonbow_zebra_hi", c.GetDouble("colorist.zebraHigh") / 100.0);
        add("moonbow_zebra_lo", c.GetDouble("colorist.zebraLow") / 100.0);
        add("moonbow_clip_hi", c.GetDouble("colorist.clipHigh") / 100.0);
        add("moonbow_clip_lo", c.GetDouble("colorist.clipLow") / 100.0);
        add("moonbow_fc_scheme", c.GetString("colorist.falseColor") == "spectrum" ? 1 : 0);
        const ColoristWeights k = ColoristLuma(c);
        add("moonbow_kr", k.kr);
        add("moonbow_kb", k.kb);
        add("moonbow_out", g_coloristOut);
    }
    return opts.empty() ? std::nullopt : std::optional<std::string>(opts);
}

// An input LUT (Settings > Colorist), applied by mpv before the grade.
std::optional<std::string> BuildLut(const Config& c) {
    const std::string path = c.GetString("colorist.lut");
    if (path.empty() || !c.GetBool("colorist.enabled") || !c.GetBool("colorist.gradeOn")) return std::nullopt;
    return path;
}

std::optional<std::string> BuildLutType(const Config& c) {
    if (!BuildLut(c)) return std::nullopt;
    const std::string t = c.GetString("colorist.lutType");
    return t == "auto" ? std::nullopt : std::optional<std::string>(t);
}

std::optional<std::string> BuildHdrHint(const Config& c) {
    return c.GetString("video.hdr") == "off" ? "no" : "yes";
}

// Forced HDR output is the user's; otherwise the colour plan of the screen and file (app/player/ScreenColor).
std::optional<std::string> BuildHdrTrc(const Config& c) {
    std::string m = c.GetString("video.hdr");
    if (m == "hdr10") return "pq";
    if (m == "hlg") return "hlg";
    return g_colorPlan.targetTrc;
}

std::optional<std::string> BuildHdrPrim(const Config& c) {
    std::string m = c.GetString("video.hdr");
    if (m == "auto" || m == "off" || m.empty()) return g_colorPlan.targetPrim;
    return "bt.2020";
}

std::optional<std::string> BuildIccProfile(const Config&) {
    return g_colorPlan.iccProfile;
}

std::optional<std::string> BuildIccIntent(const Config&) {
    return g_colorPlan.iccIntent;
}

std::optional<std::string> BuildDitherDepth(const Config&) {
    return g_colorPlan.ditherDepth;
}

// The user's own pick wins over the plan's.
std::optional<std::string> BuildGamutMapping(const Config& c) {
    const std::string v = c.GetString("video.gamutMapping");
    if (!v.empty() && v != "auto") return v;
    return g_colorPlan.gamutMapping;
}

// 0 follows the SDR brightness slider of Windows, which mpv reads itself.
std::optional<std::string> BuildSdrWhite(const Config& c) {
    const double nits = c.GetDouble("video.sdrWhite");
    if (nits <= 0) return std::nullopt;
    return Num(std::max(nits, 10.0));
}

// One lavfi graph for the CPU video filters the user explicitly picked: a deinterlacing method,
// deblocking, and sharpening on the legacy renderer. Any of them makes hardware decoding copy
// frames back to RAM, so everything that can run on the GPU stays out of here: crop is mpv's
// video-crop (app/player/LiveState), sharpening a GLSL shader, deinterlacing mpv's own switch.
std::optional<std::string> BuildVf(const Config& c) {
    std::vector<std::string> f;
    std::string method = c.GetString("video.deinterlaceMethod");
    if (c.GetString("video.deinterlace") != "off" && method != "auto") {
        std::string deint = c.GetString("video.deinterlace") == "on" ? "all" : "interlaced";
        f.push_back(method + "=deint=" + deint);
    }
    std::string pp = c.GetString("performance.postprocessing");
    if (pp == "low") f.push_back("deblock=filter=weak:block=4");
    if (pp == "medium") f.push_back("deblock=filter=weak:block=8");
    if (pp == "high") f.push_back("deblock=filter=strong:block=8");

    double sharpen = c.GetDouble("video.sharpen");
    if (sharpen > 0 && !GpuSharpen(c)) f.push_back("cas=strength=" + Num(std::min(1.0, sharpen / 10.0)));

    if (f.empty()) return std::nullopt;
    std::string graph;
    for (const std::string& s : f) graph += (graph.empty() ? "" : ",") + s;
    return "@moonbow:lavfi=[" + graph + "]";
}

// One lavfi graph for every audio filter Moonbow manages. Order: equalizer, compressor
// (night mode), loudness normalization, stereo widening, spatial audio.
std::optional<std::string> BuildAf(const Config& c) {
    std::vector<std::string> f;
    if (c.GetBool("audio.eq")) {
        double preamp = c.GetDouble(kEqPreampKey);
        std::vector<std::string> bands;
        for (int i = 0; i < kEqBands; ++i) {
            double g = c.GetDouble(kEqBandKeys[i]);
            if (g != 0)
                bands.push_back("equalizer=f=" + Num(kEqFrequencies[i]) + ":t=o:w=1:g=" + Num(g));
        }
        if (preamp != 0) f.push_back("volume=" + Num(preamp) + "dB");
        int passes = c.GetBool("audio.eqTwoPass") ? 2 : 1;
        for (int p = 0; p < passes; ++p) f.insert(f.end(), bands.begin(), bands.end());
    }
    if (c.GetBool("audio.nightMode")) {
        double knee = std::clamp(DbToLinear(c.GetDouble("audio.compKnee")), 1.0, 8.0);
        double makeup = std::clamp(DbToLinear(c.GetDouble("audio.compMakeup")), 1.0, 64.0);
        double threshold = std::clamp(DbToLinear(c.GetDouble("audio.compThreshold")), 0.000976563, 1.0);
        f.push_back("acompressor=threshold=" + Num(threshold) + ":ratio=" + Num(c.GetDouble("audio.compRatio")) +
                    ":attack=" + Num(c.GetDouble("audio.compAttack")) +
                    ":release=" + Num(c.GetDouble("audio.compRelease")) + ":makeup=" + Num(makeup) +
                    ":knee=" + Num(knee) + ":detection=" + (c.GetDouble("audio.compRmsPeak") >= 0.5 ? "peak" : "rms"));
    }
    if (c.GetBool("audio.dialogueBoost")) {
        f.push_back("highpass=f=85,equalizer=f=1200:t=q:w=1.0:g=2.5,equalizer=f=2800:t=q:w=1.2:g=4.5");
    }
    // After the equalizer, so normalization evens out the level the EQ changed but keeps its tone.
    if (c.GetBool("audio.normalize")) {
        if (c.GetString("audio.normalizeMode") == "dynamic")
            f.push_back("dynaudnorm=f=150:g=15:p=0.95:m=10");  // ~1 s look-ahead: short frames, small window
        else
            f.push_back("loudnorm=I=" + Num(c.GetDouble("audio.targetLevel")) + ":TP=-1.5:LRA=11");
    }
    // Album: the gain of the whole album, once every song of it is measured; else the song's own.
    const std::optional<double>& measured =
        g_albumLoudnessLufs && c.GetString("audio.loudnessFor") == "album" ? g_albumLoudnessLufs : g_measuredLoudnessLufs;
    if (c.GetBool("audio.loudnessAutoGain") && measured) {
        const double gain = audio::LoudnessGainDb(*measured, c.GetDouble("audio.loudnessTarget"));
        const double rounded = std::round(gain * 100.0) / 100.0;
        if (std::abs(rounded) >= 0.05) f.push_back("volume=" + Num(rounded) + "dB");
    }
    if (c.GetBool("audio.stereoWiden")) {
        f.push_back("stereowiden=delay=" + Num(c.GetDouble("audio.widenDelay")) +
                    ":feedback=" + Num(c.GetDouble("audio.widenFeedback")) +
                    ":crossfeed=" + Num(c.GetDouble("audio.widenCrossfeed")) +
                    ":drymix=" + Num(c.GetDouble("audio.widenDryMix")));
    }
    if (c.GetBool("audio.spatial")) {
        if (c.GetString("audio.spatialMode") == "room") {
            // VLC's spatializer (Freeverb) has no libavfilter twin; approximate the room with a
            // two-tap echo: size -> delay, damp -> decay, dry/wet -> gains, width -> extrastereo.
            double size = c.GetDouble("audio.spatialSize"), damp = c.GetDouble("audio.spatialDamp");
            double dry = std::clamp(c.GetDouble("audio.spatialDry") / 10.0, 0.05, 1.0);
            double wet = std::clamp(c.GetDouble("audio.spatialWet") / 10.0, 0.05, 1.0);
            double decay = std::clamp(0.6 * (1.0 - damp / 10.0), 0.05, 0.9);
            f.push_back("aecho=in_gain=" + Num(dry) + ":out_gain=" + Num(wet) + ":delays=" +
                        Num(std::round(10 + size * 6)) + "|" + Num(std::round(17 + size * 11)) +
                        ":decays=" + Num(decay) + "|" + Num(std::round(decay * 60) / 100));
            double width = c.GetDouble("audio.spatialWidth");
            if (width > 0) f.push_back("extrastereo=m=" + Num(1.0 + width / 20.0));
        } else {
            f.push_back("crossfeed=strength=0.3:range=0.5");
        }
    }
    if (f.empty()) return std::nullopt;
    std::string graph;
    for (const std::string& s : f) graph += (graph.empty() ? "" : ",") + s;
    return "@moonbow:lavfi=[" + graph + "]";
}

// --- Schema builder -----------------------------------------------------------------------

struct ItemRef {
    Item& it;

    ItemRef& Desc(W en, W ru) {
        it.description = std::move(en);
        it.descriptionRu = std::move(ru);
        return *this;
    }
    ItemRef& Unit(W en, W ru) {
        it.unit = std::move(en);
        it.unitRu = std::move(ru);
        return *this;
    }
    ItemRef& Hint(W en, W ru) {
        it.placeholder = std::move(en);
        it.placeholderRu = std::move(ru);
        return *this;
    }
    ItemRef& Secret() {
        it.secret = true;
        return *this;
    }
    ItemRef& Basic(std::string icon, W en, W ru) {
        it.basic = true;
        it.icon = std::move(icon);
        it.summary = std::move(en);
        it.summaryRu = std::move(ru);
        return *this;
    }
    ItemRef& Hidden() {
        it.hidden = true;
        return *this;
    }
    ItemRef& Inferred() {
        it.inferred = true;
        return *this;
    }
    ItemRef& Group(std::string g) {
        it.group = std::move(g);
        return *this;
    }
    ItemRef& Dynamic() {
        it.dynamicChoices = true;
        return *this;
    }
    ItemRef& Kind(PathKind k) {
        it.pathKind = k;
        return *this;
    }
    ItemRef& When(std::string key, std::string value, bool negate = false) {
        it.enabledWhen = Condition{std::move(key), std::move(value), negate};
        return *this;
    }
    ItemRef& Parts(std::vector<std::string> keys) {
        it.parts = std::move(keys);
        return *this;
    }
    ItemRef& Browse() {  // Path rows: caption of the button next to the field
        it.actionLabel = L"Browse";
        it.actionLabelRu = L"Обзор";
        return *this;
    }
    // Direct mapping for values, Choice mapping for items with choices.
    ItemRef& Mpv(std::string option) {
        MpvMap m;
        m.option = std::move(option);
        m.conv = it.HasChoices() ? MpvConv::Choice : MpvConv::Direct;
        it.mpv.push_back(std::move(m));
        return *this;
    }
    ItemRef& MpvBool(std::string option, std::string on = "yes", std::string off = "no") {
        MpvMap m;
        m.option = std::move(option);
        m.conv = MpvConv::Bool;
        m.on = std::move(on);
        m.off = std::move(off);
        it.mpv.push_back(std::move(m));
        return *this;
    }
    ItemRef& MpvBuild(std::string option, MpvBuilder build, std::string reset = {}) {
        MpvMap m;
        m.option = std::move(option);
        m.conv = MpvConv::Builder;
        m.build = build;
        m.reset = std::move(reset);
        it.mpv.push_back(std::move(m));
        return *this;
    }
    ItemRef& MpvArgs() {
        MpvMap m;
        m.option = "options";  // placeholder name; the value expands into many options
        m.conv = MpvConv::ExtraArgs;
        m.startupOnly = true;
        it.mpv.push_back(std::move(m));
        return *this;
    }
    ItemRef& Reset(std::string value) {  // applies to the last mapping
        if (!it.mpv.empty()) it.mpv.back().reset = std::move(value);
        return *this;
    }
    ItemRef& Startup() {  // applies to the last mapping
        if (!it.mpv.empty()) it.mpv.back().startupOnly = true;
        return *this;
    }
};

class Builder {
public:
    std::vector<Group> groups;
    std::vector<Category> cats;
    bool advanced = false;  // rows added now are for experts (inline in the All mode)
    bool inferred = false;  // rows added now are not visible in the design
    std::vector<std::string> parts;  // Item::parts of the rows added now

    void Cat(std::string id, std::string group, std::string icon, W label, W labelRu) {
        Category c;
        c.id = std::move(id);
        c.group = std::move(group);
        c.icon = std::move(icon);
        c.label = std::move(label);
        c.labelRu = std::move(labelRu);
        cats.push_back(std::move(c));
        advanced = false;
        inferred = false;
        parts.clear();
    }

    void Sec(std::string id, W title, W titleRu) {
        Section s;
        s.id = std::move(id);
        s.title = std::move(title);
        s.titleRu = std::move(titleRu);
        cats.back().sections.push_back(std::move(s));
    }

    ItemRef Add(std::string key, ItemType type, W label, W labelRu, json::Value def) {
        Item it;
        it.key = std::move(key);
        it.type = type;
        it.label = std::move(label);
        it.labelRu = std::move(labelRu);
        it.def = std::move(def);
        it.advanced = advanced;
        it.inferred = inferred;
        it.parts = parts;
        auto& items = cats.back().sections.back().items;
        items.push_back(std::move(it));
        return ItemRef{items.back()};
    }

    ItemRef Toggle(std::string key, W en, W ru, bool def) {
        return Add(std::move(key), ItemType::Toggle, std::move(en), std::move(ru), json::Value(def));
    }

    ItemRef Pick(std::string key, W en, W ru, std::vector<Choice> choices, std::string def,
                 ItemType type = ItemType::Choice) {
        ItemRef r = Add(std::move(key), type, std::move(en), std::move(ru), json::Value(std::move(def)));
        r.it.choices = std::move(choices);
        return r;
    }

    ItemRef Seg(std::string key, W en, W ru, std::vector<Choice> choices, std::string def) {
        return Pick(std::move(key), std::move(en), std::move(ru), std::move(choices), std::move(def),
                    ItemType::Segmented);
    }

    ItemRef Slider(std::string key, W en, W ru, double mn, double mx, double step, double def) {
        ItemRef r = Add(std::move(key), ItemType::Slider, std::move(en), std::move(ru), json::Value(def));
        r.it.min = mn;
        r.it.max = mx;
        r.it.step = step;
        return r;
    }

    ItemRef Number(std::string key, W en, W ru, double mn, double mx, double step, double def) {
        ItemRef r = Slider(std::move(key), std::move(en), std::move(ru), mn, mx, step, def);
        r.it.type = ItemType::Number;
        return r;
    }

    ItemRef Text(std::string key, W en, W ru, std::string def = {}) {
        return Add(std::move(key), ItemType::Text, std::move(en), std::move(ru), json::Value(std::move(def)));
    }

    ItemRef Path(std::string key, W en, W ru, PathKind kind) {
        ItemRef r = Add(std::move(key), ItemType::Path, std::move(en), std::move(ru), json::Value(""));
        r.it.pathKind = kind;
        r.Browse();
        return r;
    }

    ItemRef Color(std::string key, W en, W ru, std::string def) {
        return Add(std::move(key), ItemType::Color, std::move(en), std::move(ru), json::Value(std::move(def)));
    }

    ItemRef Button(std::string key, W en, W ru, std::string action, W capEn, W capRu) {
        ItemRef r = Add(std::move(key), ItemType::Button, std::move(en), std::move(ru), json::Value());
        r.it.action = std::move(action);
        r.it.actionLabel = std::move(capEn);
        r.it.actionLabelRu = std::move(capRu);
        return r;
    }

    ItemRef Info(std::string key, W en, W ru, std::string widget) {
        ItemRef r = Add(std::move(key), ItemType::Info, std::move(en), std::move(ru), json::Value());
        r.it.action = std::move(widget);
        return r;
    }
};

std::vector<Choice> LanguageChoices(bool withOriginal) {
    std::vector<Choice> out;
    out.push_back({"app", L"Interface language", L"Язык интерфейса"});
    out.push_back({"system", L"System language", L"Язык системы"});
    if (withOriginal) out.push_back({"original", L"Original language", L"Язык оригинала"});
    for (const LangInfo& l : kLanguages) out.push_back({l.id, l.en, l.ru});
    return out;
}

// --- The schema ----------------------------------------------------------------------------

void BuildApp(Builder& b) {
    // ===== General =====
    b.Cat("general", "app", "preferences", L"General", L"Общие");

    b.Sec("language", L"Language", L"Язык");
    b.Pick("general.language", L"Interface language", L"Язык интерфейса",
           {{"ru", L"Русский", L"Русский"}, {"en", L"English", L"English"}}, "ru")
        .Basic("subtitle", L"The language of menus and buttons.",
               L"На каком языке написаны меню и кнопки.");

    // core/Parts.h: what the first run asks about.
    b.Sec("parts", L"What's in Moonbow", L"Что есть в Moonbow");
    b.Toggle("general.partVideos", L"Films and series", L"Фильмы и сериалы", true)
        .Desc(L"The Videos section, Continue Watching, posters, and the search for videos in your folders. Off, all of "
              L"it goes away and nothing is scanned; videos still open and play.",
              L"Раздел «Видео», «Продолжить просмотр», постеры и поиск видео в ваших папках. Если выключить, всё это "
              L"пропадёт и папки не сканируются, а сами видео по-прежнему открываются и играют.")
        .Basic("videos", L"Folders, seasons, Continue Watching.", L"Папки, сезоны, «Продолжить просмотр».");
    b.Toggle("general.partMusic", L"Music", L"Музыка", true)
        .Desc(L"The Music section with albums, artists and genres, and tag editing. Off, songs still open and play.",
              L"Раздел «Музыка» с альбомами, исполнителями и жанрами, правка тегов. Если выключить, песни по-прежнему "
              L"открываются и играют.")
        .Basic("songs", L"Albums, artists, tag editing.", L"Альбомы, исполнители, правка тегов.");
    b.Toggle("general.partPlaylists", L"Playlists", L"Плейлисты", true)
        .Desc(L"The Playlists section and favorites. The queue of the player stays either way.",
              L"Раздел «Плейлисты» и избранное. Очередь в плеере остаётся в любом случае.")
        .Basic("playlist", L"Your own lists and favorites.", L"Свои подборки и избранное.");
    b.Toggle("general.partTv", L"Play on TV", L"На телевизор", true)
        .Desc(L"Sends what plays to a TV or a speaker: the row in the player and the search for devices.",
              L"Показ на телевизоре или колонке: строка в плеере и поиск устройств.")
        .Basic("tv", L"Chromecast and DLNA in your network.", L"Chromecast и DLNA в вашей сети.");
    b.Toggle("general.partOnline", L"Radio and podcasts", L"Радио и подкасты", true)
        .Desc(L"The Network section: stations, podcasts and saved links. A single link still opens with Ctrl+N.",
              L"Раздел «Сеть»: станции, подкасты и сохранённые ссылки. Отдельная ссылка по-прежнему открывается по Ctrl+N.")
        .Basic("streaming", L"Stations, episodes, saved links.", L"Станции, выпуски, сохранённые ссылки.");
    b.Toggle("general.partTorrents", L"Torrents", L"Торренты", true)
        .Desc(L"The Torrents section, magnet links and .torrent files. Off, the torrent engine does not start.",
              L"Раздел «Торренты», magnet-ссылки и файлы .torrent. Если выключить, торрент-движок не запускается.")
        .Basic("torrent", L"Watch without downloading first.", L"Смотреть сразу, без скачивания.");
    ItemRef partMeters = b.Toggle("general.partMeters", L"Audio meters", L"Индикаторы звука", true)
        .Desc(L"Windows with the VU meters, loudness, levels, stereo image and spectrum.",
              L"Окна с VU-индикаторами, громкостью, уровнями, стереокартиной и спектром.")
        .Basic("vu_twotone", L"Loudness, spectrum, VU needles.", L"Громкость, спектр, VU-стрелки.");
    if (!audio::ProcessLoopbackSupported()) partMeters.Hidden();
    b.Toggle("colorist.enabled", L"Colorist tools", L"Инструменты колориста", false)
        .Desc(L"Video scopes (waveform, RGB parade, vectorscope, histogram), false colour, zebras, clipping, single "
              L"channels, frame guides and a colour picker, for checking exposure and colour the way a grading suite "
              L"does. They appear in the player's right-click menu under Colorist and on the shortcuts in Settings › "
              L"Controls.",
              L"Видеоскопы (вейвформ, RGB-парад, вектороскоп, гистограмма), ложный цвет, зебра, клиппинг, отдельные "
              L"каналы, разметка кадра и пипетка — чтобы проверять экспозицию и цвет, как в программе для "
              L"цветокоррекции. Появляются в меню плеера по правой кнопке, в пункте «Колорист», и на клавишах из "
              L"Настройки › Управление.")
        .Basic("colorist", L"Video scopes and color grading.", L"Видеоскопы и цветокоррекция.")
        .MpvBuild("glsl-shaders", BuildGlslShaders, "")
        .MpvBuild("glsl-shader-opts", BuildShaderOpts, "")
        .MpvBuild("lut", BuildLut, "")
        .MpvBuild("lut-type", BuildLutType, "auto");

    // app/Updater.h: the signed feed on GitHub, a background download, the setup on exit or on "Restart now".
    b.Sec("updates", L"Updates", L"Обновления");
    b.Info("general.updateStatus", L"Moonbow version", L"Версия Moonbow", "update-status")
        .Basic("refresh", L"Whether a new version is out.", L"Вышла ли новая версия.");
    b.Toggle("general.checkUpdates", L"Check for updates automatically", L"Проверять обновления автоматически", true)
        .Desc(L"Once a day Moonbow asks GitHub whether a new version is out. Nothing else is sent: no id, "
              L"no settings, no list of files.",
              L"Раз в день Moonbow спрашивает у GitHub, вышла ли новая версия. Больше ничего не отправляется: "
              L"ни идентификатора, ни настроек, ни списка файлов.");
    b.Toggle("general.installUpdates", L"Install updates when Moonbow closes", L"Устанавливать обновления при закрытии",
             true)
        .Desc(L"A new version downloads in the background and installs the next time you close Moonbow. "
              L"The previous version stays on the computer: About Moonbow takes you back to it.",
              L"Новая версия скачивается в фоне и устанавливается, когда вы закроете Moonbow. Прежняя версия "
              L"остаётся на компьютере: вернуться к ней можно в окне «О программе».")
        .When("general.checkUpdates", "true");

    b.Sec("windows", L"Windows integration", L"Интеграция с Windows");
    // Short: with the longer name the full phrase no longer fit the narrowest Settings window.
    b.Button("general.fileAssociations", L"Open videos in Moonbow", L"Открывать видео в Moonbow",
             "file-associations", L"Set up", L"Настроить")
        .Inferred()
        .Desc(L"Videos open in Moonbow; music stays with your music app. If Windows doesn't allow it, its Default apps page opens.",
              L"Видео будут открываться в Moonbow, музыка останется в прежней программе. Если Windows не разрешит, откроются «Приложения по умолчанию».")
        .Basic("play", L"Videos from File Explorer open in Moonbow.",
               L"Видео из Проводника будут открываться в Moonbow.");

    b.Sec("diagnostics", L"Diagnostics", L"Диагностика");
    b.Toggle("general.developerMode", L"Playback statistics", L"Статистика воспроизведения", false)
        .Desc(L"Show technical details over the video: decoder, zero-copy, frame drops, bitrate, cache and A/V sync (Ctrl+Shift+I).",
              L"Показывать технические подробности поверх видео: декодер, работа без копирования, пропуски кадров, битрейт, кэш и синхронизацию (Ctrl+Shift+I).");
    b.Button("general.openLogs", L"Logs and crash reports", L"Журналы и отчёты о сбоях", "open-logs-folder",
             L"Open folder", L"Открыть папку")
        .Inferred()
        .Desc(L"Moonbow keeps a short log and, after a crash, a report on this computer. Nothing is sent. "
              L"To report a problem, send the files from this folder.",
              L"Moonbow ведёт короткий журнал, а после сбоя сохраняет отчёт. Всё остаётся на этом компьютере "
              L"и никуда не отправляется. Чтобы сообщить о проблеме, пришлите файлы из этой папки.");
    b.Toggle("general.saveLog", L"Detailed playback log", L"Подробный журнал воспроизведения", false)
        .Desc(L"Also write everything mpv reports to mpv.log. Useful when a file plays wrong; costs a little CPU.",
              L"Дополнительно записывать всё, что сообщает mpv, в mpv.log. Пригодится, если файл играет "
              L"неправильно; немного нагружает процессор.")
        .MpvBuild("log-file", BuildLogFile);
    b.Path("general.logFile", L"Log file", L"Файл журнала", PathKind::SaveFile)
        .Desc(L"Where the detailed log is written. Leave empty to use mpv.log in the logs folder.",
              L"Куда записывать подробный журнал. Если пусто — mpv.log в папке журналов.")
        .Hint(DataFileDisplayPath(L"logs\\mpv.log"), DataFileDisplayPath(L"logs\\mpv.log"))
        .When("general.saveLog", "true")
        .MpvBuild("log-file", BuildLogFile);
    b.Pick("general.logLevel", L"Log details", L"Подробность журнала",
           {{"errors", L"Errors only", L"Только ошибки", "all=error"},
            {"warnings", L"Errors and warnings", L"Ошибки и предупреждения", "all=warn"},
            {"info", L"Information", L"Информация", "all=info"},
            {"debug", L"Everything (debug)", L"Всё (отладка)", "all=debug"}},
           "errors")
        .Desc(L"How much detail goes into the log. More detail makes the file grow faster.",
              L"Сколько подробностей писать в журнал. Чем больше, тем быстрее растёт файл.")
        .When("general.saveLog", "true")
        .Mpv("msg-level")
        .Reset("all=status");

    b.advanced = true;
    b.Toggle("general.minorWarnings", L"Show minor warnings", L"Показывать мелкие предупреждения", false)
        .Desc(L"Also report harmless problems, such as a damaged frame that playback recovered from.",
              L"Сообщать и о безобидных проблемах — например, о повреждённом кадре, после которого "
              L"воспроизведение восстановилось.")
        .Hidden();  // not implemented yet
    b.Text("general.extraOptions", L"Additional command line options", L"Дополнительные параметры mpv")
        .Desc(L"Extra mpv options, for example --deband=yes --sub-ass-override=force. Applied at the next start.",
              L"Дополнительные параметры mpv, например --deband=yes --sub-ass-override=force. "
              L"Применяются при следующем запуске.")
        .MpvArgs();
    b.Pick("general.logFormat", L"Log format", L"Формат журнала",
           {{"text", L"Plain text", L"Обычный текст"}, {"timestamps", L"Text with timestamps", L"Текст с метками времени"}},
           "text")
        .Desc(L"Layout of the lines in the log file.", L"Как оформлять строки в файле журнала.")
        .Hidden();  // not implemented yet
    b.Toggle("general.collectStats", L"Collect playback statistics", L"Собирать статистику воспроизведения", true)
        .Desc(L"Count plays and watch time on this computer to fill \"Frequent\" lists. Nothing leaves your device.",
              L"Считать запуски и время просмотра на этом компьютере для списка «Часто открываемые». "
              L"Данные никуда не отправляются.")
        .Hidden();  // not implemented yet

    b.advanced = false;
    b.Sec("backup", L"Settings backup", L"Резервная копия настроек");
    b.Button("general.exportProfile", L"Export settings", L"Экспорт настроек", "export-profile", L"Export…", L"Экспорт…")
        .Desc(L"Save your non-default settings and toolbar layout to a JSON file. API keys and passwords are excluded.",
              L"Сохранить изменённые настройки и панель управления в файл JSON. Ключи API и пароли не включаются.");
    b.Button("general.importProfile", L"Import settings", L"Импорт настроек", "import-profile", L"Import…", L"Импорт…")
        .Desc(L"Restore settings and toolbar layout from an exported JSON profile.",
              L"Восстановить настройки и панель управления из файла профиля JSON.");

    // ===== Interface =====
    b.Cat("interface", "app", "interface", L"Interface", L"Интерфейс");

    // Everything about the look in one place; theme and accent keep their general.* keys (saved values).
    b.Sec("appearance", L"Appearance", L"Оформление");
    b.Seg("general.theme", L"Theme", L"Тема",
          {{"dark", L"Dark", L"Тёмная"}, {"light", L"Light", L"Светлая"}, {"system", L"System", L"Системная"}},
          "system")  // follows Windows, like onboarding suggests; WM_SETTINGCHANGE re-themes live
        .Desc(L"Light, dark or the same as Windows. The OLED black skin is always dark.",
              L"Светлая, тёмная или как в Windows. Скин «Чёрный OLED» всегда тёмный.")
        .Basic("paint", L"A light or dark look.",
               L"Светлое или тёмное оформление.");
    b.Pick("general.accent", L"Accent color", L"Цвет акцента",
           {{"white", L"White", L"Белый", "", "#EDEDED"},
            {"pearl", L"Pearl", L"Жемчуг", "", "#D4D4D4"},
            {"silver", L"Silver", L"Серебро", "", "#B5B5B5"},
            {"steel", L"Steel", L"Сталь", "", "#8F8F8F"},
            {"graphite", L"Graphite", L"Графит", "", "#6B6B6B"}},
           "white", ItemType::AccentPicker);
    // One widget (app/settings/SettingsSkins.cpp): the built-in skins with swatches, then "Custom file".
    b.Pick("interface.skin", L"Skin", L"Скин",
           {{"moonbow", L"Moonbow", L"Moonbow"},
            {"oled", L"OLED black", L"Чёрный OLED"},
            {"contrast", L"High contrast", L"Высокий контраст"},
            {"sepia", L"Sepia", L"Сепия"}},
           "moonbow")
        .Desc(L"Colors and corner sizes of the whole app. Applies to every window at once.",
              L"Цвета и скругления всего приложения. Меняются сразу во всех окнах.")
        .Group("skin");
    b.Toggle("interface.customSkin", L"Use a custom skin", L"Использовать свой скин", false)
        .Desc(L"Replace the built-in look with colors and sizes from a skin file.",
              L"Заменить встроенное оформление цветами и размерами из файла скина.")
        .Group("skin");
    b.Path("interface.skinFile", L"Skin file", L"Файл скина", PathKind::File)
        .Desc(L"A Moonbow skin (.json) that overrides design tokens. Moonbow reloads it when the file changes.",
              L"Скин Moonbow (.json), переопределяющий токены оформления. Moonbow перечитывает его при каждом "
              L"изменении файла.")
        .When("interface.customSkin", "true")
        .Group("skin");

    b.Sec("window", L"Window", L"Окно");
    b.Toggle("interface.embedVideo", L"Play video inside main window", L"Показывать видео в главном окне", true)
        .Desc(L"Show video in the library window instead of opening a separate player window.",
              L"Показывать видео в окне медиатеки, а не в отдельном окне плеера.")
        .Hidden();  // not implemented yet
    b.Pick("interface.autoResize", L"Resize window to fit video", L"Подгонять окно под видео",
           {{"never", L"Never", L"Никогда"},
            {"first", L"Only for the first video", L"Только для первого видео"},
            {"always", L"Always", L"Всегда"}},
           "never")  // a window that jumps on every file change annoys more than it helps
        .Desc(L"Change the window size to match the video when a file opens (up to 80% of the screen).",
              L"Менять размер окна под видео при открытии файла (не больше 80% экрана).");
    b.Toggle("interface.rememberWindow", L"Remember window size and position", L"Запоминать размер и положение окна", true)
        .Basic("window", L"The window opens where and as big as you left it.",
               L"Окно откроется там же и того же размера.");
    b.Seg("interface.settingsMode", L"Settings shown", L"Какие настройки показывать",
          {{"basic", L"Basic", L"Основные"}, {"all", L"All", L"Все"}}, "basic")
        .Hidden();  // the switch in the Settings window's header
    b.Toggle("interface.alwaysOnTop", L"Keep window above other windows", L"Поверх других окон", false)
        .Desc(L"Keep the player in front even when another app is active.",
              L"Плеер остаётся впереди, даже когда активно другое приложение.")
        .Basic("pip", L"The player never hides behind other windows.",
               L"Плеер не прячется за другими окнами.");
    b.Toggle("interface.decorations", L"Show window decorations", L"Показывать рамку окна", true)
        .Desc(L"Show the title bar and window buttons. When off, only the video and controls remain.",
              L"Показывать заголовок и кнопки окна. Если выключить, останутся только видео и панель.");
    b.Toggle("interface.titleFileName", L"Show the file name in the title bar", L"Имя файла в заголовке", true)
        .Desc(L"Show the name of the playing file in the title bar and on the taskbar.",
              L"Показывать имя текущего файла в заголовке окна и на панели задач.");
    b.Pick("interface.fullscreenScreen", L"Open fullscreen on", L"Полный экран на",
           {{"current", L"Current screen", L"Текущем экране"}, {"primary", L"Primary screen", L"Основном экране"}},
           "current")
        .Desc(L"Which monitor to use for fullscreen when you have several.",
              L"Какой монитор использовать для полного экрана, если их несколько.");
    // Moved from Library; the keys stay so saved values (and main.cpp's raw lookup) still apply.
    b.Toggle("library.singleInstance", L"Only allow one Moonbow window", L"Только одно окно Moonbow", true)
        .Desc(L"Open new files in the window that is already running.",
              L"Открывать новые файлы в уже запущенном окне.");
    b.Toggle("library.singleInstanceFileManager", L"Apply to files opened from the file manager",
             L"Для файлов из Проводника", true)
        .Desc(L"Also reuse the window for files opened from Explorer.",
              L"Использовать то же окно и для файлов, открытых из Проводника.")
        .When("library.singleInstance", "true")
        .Hidden();  // not implemented yet: Explorer launches look like any other
    b.Toggle("library.enqueue", L"Add to the queue instead of replacing it", L"Добавлять в очередь, а не заменять",
             false)
        .Desc(L"Files opened in a running window are appended to the queue.",
              L"Файлы, открытые в запущенном окне, добавляются в конец очереди.")
        .When("library.singleInstance", "true");

    b.Sec("controls", L"Playback controls", L"Панель управления");
    b.Pick("interface.autoHide", L"Auto-hide the controls", L"Скрывать панель управления",
           {{"never", L"Never", L"Никогда"},
            {"fullscreen", L"In fullscreen only", L"Только в полноэкранном режиме"},
            {"always", L"Always", L"Всегда"}},
           "fullscreen")
        .Desc(L"Hide the control bar and the mouse pointer when the mouse stops moving during playback.",
              L"Скрывать панель и указатель мыши, когда мышь не двигается во время воспроизведения.")
        .Basic("view", L"When the buttons hide so they don't cover the picture.",
               L"Когда прятать кнопки, чтобы не мешали смотреть.");
    b.Pick("interface.barStyle", L"Control bar style", L"Вид панели управления",
           {{"floating", L"Floating", L"Плавающая"},
            {"classic", L"Full width", L"Во всю ширину"},
            {"minimal", L"Minimal", L"Минимальная"},
            {"card", L"Card, as on a Mac", L"Плашка, как на Mac"}},
           "floating")
        .Desc(L"Floating: a rounded bar over the video in fullscreen. Minimal: play, time and a slim seek bar. Card: a "
              L"small panel over the picture that you can drag anywhere; it hides in a window too.",
              L"Плавающая — скруглённая панель над видео в полноэкранном режиме. Минимальная — пауза, время и тонкая "
              L"полоса перемотки. Плашка — маленькая панель поверх картинки: её можно перетащить куда угодно, прячется "
              L"она и в окне.")
        .Basic("interface", L"A bar under the picture, or a small card over it that you can move.",
               L"Полоса под картинкой или маленькая плашка поверх неё, которую можно двигать.");
    // The card: read by app/player/ControlBar.cpp. Its place and width are in ui.json (player.card).
    b.Seg("interface.cardShape", L"Card shape", L"Форма плашки",
          {{"rows", L"Two rows", L"Две строки"},
           {"row", L"One row", L"Одна строка"},
           {"line", L"Timeline", L"Таймлайн"}},
          "rows")
        .When("interface.barStyle", "card")
        .Desc(L"Two rows: the buttons over the timeline, as in QuickTime. One row: pause, timeline and volume. Timeline: "
              L"nothing else. Pull the card's edge to make it wider: more buttons fit on it.",
              L"Две строки — кнопки над таймлайном, как в QuickTime. Одна строка — пауза, таймлайн и громкость. Таймлайн — "
              L"больше ничего. Потяните плашку за край, чтобы расширить: поместится больше кнопок.");
    b.Seg("interface.cardSurface", L"Card background", L"Фон плашки",
          {{"glass", L"Blur", L"Размытие"},
           {"clear", L"See-through", L"Прозрачный"},
           {"solid", L"Solid", L"Сплошной"}},
          "glass")
        .When("interface.barStyle", "card")
        .Desc(L"Blur: frosted glass over the picture. Solid when transparency effects are off in Windows.",
              L"Размытие — матовое стекло поверх картинки. Если в Windows выключены эффекты прозрачности, фон сплошной.");
    b.Slider("interface.cardDensity", L"Background density", L"Плотность фона", 30, 95, 5, 60)
        .Unit(L"%", L"%")
        .When("interface.barStyle", "card")
        .Desc(L"Lower shows more of the picture, higher makes the buttons easier to read. Not for the solid background.",
              L"Меньше — лучше видно картинку, больше — легче читать кнопки. На сплошной фон не действует.");
    b.Toggle("interface.cardLocked", L"Keep the card in place", L"Не двигать плашку", false)
        .When("interface.barStyle", "card")
        .Desc(L"The card can't be dragged or resized by accident.",
              L"Плашку нельзя случайно сдвинуть или растянуть.");
    b.Slider("interface.hideDelay", L"Hide after", L"Скрывать через", 0, 10, 0.5, 2)
        .Unit(L"s", L"с")
        .When("interface.autoHide", "never", true);
    b.Toggle("interface.controlsInFullscreen", L"Show controls in fullscreen", L"Панель в полноэкранном режиме", true)
        .Desc(L"Show the control bar when you move the mouse in fullscreen. When off, use the keyboard only.",
              L"Показывать панель при движении мыши в полноэкранном режиме. Если выключить — только клавиатура.");
    b.Pick("interface.thinProgress", L"Thin progress line", L"Тонкая полоска прогресса",
           {{"never", L"Never", L"Никогда"},
            {"fullscreen", L"In fullscreen", L"В полноэкранном режиме"},
            {"always", L"Always", L"Всегда"}},
           "never")
        .Desc(L"Show a thin progress line along the bottom of the video while the controls are hidden.",
              L"Показывать тонкую полоску прогресса внизу видео, пока панель управления скрыта.");
    // Read by app/player/ControlBar.cpp (SeekBar::Paint).
    b.Toggle("interface.musicWave", L"Song's wave on the seek bar", L"Волна песни на полосе перемотки", true)
        .Desc(L"For music, draw the seek bar as the song's loudness. When off, it is a plain bar, as for video.",
              L"Для музыки рисовать полосу перемотки как громкость песни. Если выключить — обычная полоса, как у видео.");

    // Read by app/player/MusicView.cpp; a right click on each part hides it, the player menu's
    // "Bring back hidden" shows it again.
    b.Sec("musicView", L"Music view", L"Экран музыки");
    b.Toggle("interface.musicBackdrop", L"Blurred cover in the background", L"Размытая обложка на фоне", true)
        .Desc(L"Fill the view behind the cover with a blurred copy of it. When off, the background is plain black.",
              L"Заполнять экран за обложкой её размытой копией. Если выключить — фон просто чёрный.");
    b.Toggle("interface.musicTitle", L"Title and artist", L"Название и исполнитель", true);
    b.Toggle("interface.musicButtons", L"Lyrics and Queue buttons", L"Кнопки «Текст» и «Очередь»", true)
        .Desc(L"The two buttons under the title. Lyrics and the queue are also in the right-click menu.",
              L"Две кнопки под названием. Текст и очередь есть и в меню правого щелчка.");
    b.Toggle("interface.musicLyricsSource", L"The \"LRCLIB · Save .lrc\" line", L"Строка «LRCLIB · Сохранить .lrc»", true)
        .Desc(L"Under lyrics found online: where they came from, and a button that saves them next to the song.",
              L"Под текстом, найденным в интернете: откуда он взят, и кнопка, которая сохраняет его рядом с песней.");
    b.Toggle("interface.musicVuScale", L"Numbers on the VU meters", L"Цифры на VU-индикаторах", true);
    b.Toggle("interface.musicVuCaption", L"Channel and reading under the VU meters",
             L"Канал и показание под VU-индикаторами", true)
        .Desc(L"\"L\", \"R\" and the level in VU under the ends of each scale.",
              L"«L», «R» и уровень в VU под концами каждой шкалы.");
    b.Toggle("interface.musicVuPeak", L"Held peak on the VU meters", L"Удержанный пик на VU-индикаторах", true);

    // Read by app/player/DetachedWindows.cpp; closing a window with X turns its row off.
    b.Sec("windows", L"Separate windows", L"Отдельные окна");
    b.advanced = true;
    b.Toggle("interface.controlsWindow", L"Player controls in a separate window", L"Управление плеером в отдельном окне",
             false)
        .Desc(L"A small window with what plays, the seek bar (the song's wave for music), the buttons and the volume. "
              L"Put it anywhere, on another screen too.",
              L"Маленькое окно: что играет, полоса перемотки (для музыки — волна песни), кнопки и громкость. Его можно "
              L"поставить куда угодно, хоть на другой экран.");
    ItemRef meters = b.Toggle("interface.metersWindow", L"Audio meters in a separate window",
                              L"Индикаторы звука в отдельном окне", false)
        .Desc(L"VU meters, loudness in LUFS (EBU R128), RMS and peak levels, the stereo image and the spectrum of "
              L"Moonbow's own sound. Right-click the window to choose what it shows.",
              L"VU-индикаторы, громкость в LUFS (EBU R128), уровни RMS и пиков, стереокартина и спектр звука самого "
              L"Moonbow. Щелчок правой кнопкой по окну — выбрать, что в нём показывать.");
    meters.Parts({"general.partMeters"});
    if (!audio::ProcessLoopbackSupported()) meters.Hidden();
    // The meters window's own options, set from its right-click menu (app/player/MetersView.cpp);
    // the menu shows these labels.
    b.Toggle("interface.metersVu", L"VU meters", L"VU-индикаторы", true).Hidden();
    b.Toggle("interface.metersLoudness", L"Loudness", L"Громкость", true).Hidden();
    b.Toggle("interface.metersLevels", L"Levels", L"Уровни", true).Hidden();
    b.Toggle("interface.metersStereo", L"Stereo", L"Стерео", true).Hidden();
    b.Toggle("interface.metersSpectrum", L"Spectrum", L"Спектр", true).Hidden();
    // Read once by app/player/DetachedWindows.cpp: the meters window's place before windows.json.
    b.Toggle("interface.metersOnTop", L"Keep above other windows", L"Поверх других окон", false).Hidden();
    b.Toggle("interface.metersVuPeak", L"Show the held peak", L"Показывать удержанный пик", true).Hidden();
    b.Pick("interface.metersTarget", L"Loudness target", L"Целевая громкость",
           {{"off", L"None", L"Нет"},
            {"-14", L"−14 LUFS (Spotify, YouTube)", L"−14 LUFS (Spotify, YouTube)"},
            {"-16", L"−16 LUFS (Apple Music)", L"−16 LUFS (Apple Music)"},
            {"-23", L"−23 LUFS (EBU R128 broadcast)", L"−23 LUFS (вещание EBU R128)"}},
           "off")
        .Hidden();
    b.Pick("interface.metersHistory", L"Graph length", L"Длина графика",
           {{"30", L"30 seconds", L"30 секунд"},
            {"60", L"1 minute", L"1 минута"},
            {"180", L"3 minutes", L"3 минуты"},
            {"300", L"5 minutes", L"5 минут"}},
           "60")
        .Hidden();
    b.Pick("interface.metersFloor", L"Scale range", L"Диапазон шкалы",
           {{"-90", L"−90…0 dBFS", L"−90…0 dBFS"}, {"-60", L"−60…0 dBFS", L"−60…0 dBFS"}, {"-40", L"−40…0 dBFS", L"−40…0 dBFS"}},
           "-60")
        .Hidden();
    b.Pick("interface.metersPeakHold", L"Peak hold", L"Удержание пика",
           {{"off", L"Off", L"Нет"},
            {"1500", L"1.5 seconds", L"1,5 секунды"},
            {"3000", L"3 seconds", L"3 секунды"},
            {"hold", L"Until reset", L"До сброса"}},
           "1500")
        .Hidden();
    b.Pick("interface.metersGonio", L"Goniometer", L"Гониометр",
           {{"lines", L"Lines", L"Линии"}, {"dots", L"Dots", L"Точки"}}, "lines")
        .Hidden();
    b.Toggle("interface.metersBalance", L"Show the balance", L"Показывать баланс", true).Hidden();
    b.Pick("interface.metersSpectrumStyle", L"Spectrum style", L"Вид спектра",
           {{"bars", L"Bars", L"Столбики"}, {"line", L"Line", L"Линия"}}, "bars")
        .Hidden();
    b.Toggle("interface.metersSpectrumPeaks", L"Show the peaks", L"Показывать пики", true).Hidden();
    b.advanced = false;

    b.Sec("notifications", L"Notifications and system tray", L"Уведомления и системный трей");
    b.inferred = true;
    b.Toggle("interface.osdMessages", L"Show on-screen messages", L"Сообщения поверх видео", true)
        .Desc(L"Briefly show volume, speed and track changes over the video.",
              L"Ненадолго показывать громкость, скорость и смену дорожек поверх видео.");
    b.Toggle("interface.notifyTrackChange", L"Notify when the track changes", L"Уведомлять о смене трека", false)
        .Desc(L"Show a Windows notification with the title when the next song starts.",
              L"Показывать уведомление Windows с названием, когда начинается следующая песня.");
    b.Toggle("interface.trayIcon", L"Show an icon in the system tray", L"Значок в области уведомлений", false);
    b.Toggle("interface.minimizeToTray", L"Minimize to the system tray", L"Сворачивать в область уведомлений", false)
        .When("interface.trayIcon", "true");
    b.Toggle("interface.mediaControls", L"Use Windows media controls", L"Медиаклавиши и плашка Windows", true)
        .Desc(L"Respond to media keys and show the playing item in the Windows volume flyout.",
              L"Реагировать на медиаклавиши и показывать текущий файл в плашке громкости Windows.");
    b.Toggle("interface.taskbarProgress", L"Show progress on the taskbar button", L"Прогресс на кнопке в панели задач", true);

    // ===== Privacy =====
    b.Cat("privacy", "app", "privacy", L"Privacy", L"Конфиденциальность");

    b.Sec("history", L"History", L"История");
    b.Toggle("privacy.saveHistory", L"Save history", L"Сохранять историю", true)
        .Desc(L"Keep a list of played files for History, Continue watching and Listen again.",
              L"Вести список открытых файлов для разделов «История», «Продолжить просмотр» и «Слушать снова».")
        .Basic("recent", L"Needed for Continue watching and Listen again.",
               L"Нужно для «Продолжить просмотр» и «Слушать снова».");
    b.Text("privacy.excludePatterns", L"Never remember items matching", L"Не запоминать файлы по маске")
        .Desc(L"Files matching these patterns stay out of the history. Separate patterns with ';', "
              L"for example *\\Private\\*;*.tmp.mkv",
              L"Файлы, подходящие под эти маски, не попадают в историю. Маски разделяются «;», "
              L"например *\\Private\\*;*.tmp.mkv")
        .When("privacy.saveHistory", "true");
    b.Button("privacy.clearHistory", L"Clear history now", L"Очистить историю", "clear-history", L"Clear", L"Очистить")
        .Desc(L"Forget all recently played items, saved positions, per-file settings and online data (posters, descriptions, lyrics). "
              L"This cannot be undone.",
              L"Забыть все недавние файлы, сохранённые позиции, настройки отдельных файлов и данные онлайн-сервисов "
              L"(постеры, описания, тексты песен). Отменить нельзя.")
        .Basic("close", L"Forget everything you watched and listened to.",
               L"Забыть всё, что вы смотрели и слушали.");

    b.Sec("online", L"Online services", L"Онлайн-сервисы");
    // Online services (src/net/Online.cpp). Each is off until the user turns it on; the services
    // that need a key use the user's own, stored DPAPI-encrypted (Config.cpp, `secret` items).
    b.Toggle("privacy.fetchLyrics", L"Search for song lyrics online (LRCLIB)",
             L"Искать тексты песен в интернете (LRCLIB)", false)
        .Desc(L"When a song has no lyrics of its own (no .lrc file, no lyrics tag), its artist, title, album and "
              L"length are sent to lrclib.net. Found lyrics are kept on this computer; saving them as .lrc is up to you.",
              L"Если у песни нет своего текста (ни файла .lrc, ни тега), её исполнитель, название, альбом и "
              L"длительность отправляются на lrclib.net. Найденный текст хранится на этом компьютере, сохранить его "
              L"как .lrc можно вручную.")
        .Basic("music", L"Show a song's lyrics even when the file has none.",
               L"Показывать текст песни, даже если его нет в файле.");
    b.Toggle("privacy.onlineSubtitles", L"Search for subtitles online (OpenSubtitles)",
             L"Искать субтитры в интернете (OpenSubtitles)", false)
        .Desc(L"Adds \"Find online\" to Add Subtitles and the subtitle panel. Only when you search: the video's hash "
              L"(from its first and last 64 KB), its name, season, episode and your subtitle languages are sent to "
              L"opensubtitles.com.",
              L"Добавляет «Найти в интернете» в окно «Добавить субтитры» и в панель субтитров. Только когда вы ищете: "
              L"хеш видео (по первым и последним 64 КБ), его имя, сезон, серия и ваши языки субтитров отправляются на "
              L"opensubtitles.com.");
    b.Text("privacy.opensubtitlesKey", L"OpenSubtitles API key", L"Ключ API OpenSubtitles")
        .Hint(L"Paste your key", L"Вставьте свой ключ")
        .Desc(L"Free: sign in at opensubtitles.com, open your profile, then API Consumers, and create one. Tick \"Allow "
              L"anonymous downloads\" there, or sign in below. The key is stored encrypted for your Windows account.",
              L"Бесплатно: войдите на opensubtitles.com, откройте профиль, затем API Consumers, и создайте ключ. "
              L"Отметьте там «Allow anonymous downloads» или войдите ниже. Ключ хранится зашифрованным для вашей "
              L"учётной записи Windows.")
        .Secret()
        .When("privacy.onlineSubtitles", "true");
    b.Text("privacy.opensubtitlesUser", L"OpenSubtitles user name", L"Имя пользователя OpenSubtitles")
        .Hint(L"Optional", L"Необязательно")
        .Desc(L"With your account the daily download limit is higher: 20 with a free one, 1000 with VIP. Without it, "
              L"downloads count against the key (5 a day when it allows anonymous downloads).",
              L"С вашей учётной записью дневной лимит загрузок выше: 20 с бесплатной, 1000 с VIP. Без неё загрузки "
              L"считаются по ключу (5 в день, если он разрешает анонимные загрузки).")
        .When("privacy.onlineSubtitles", "true");
    b.Text("privacy.opensubtitlesPassword", L"OpenSubtitles password", L"Пароль OpenSubtitles")
        .Desc(L"Sent only to opensubtitles.com to sign in, stored encrypted.",
              L"Передаётся только на opensubtitles.com для входа, хранится зашифрованным.")
        .Secret()
        .When("privacy.onlineSubtitles", "true");
    b.parts = {"general.partVideos", "general.partTorrents"};
    b.Toggle("privacy.fetchMetadata", L"Fetch posters and descriptions of movies and series (TMDB, TVmaze)",
             L"Загружать постеры и описания фильмов и сериалов (TMDB, TVmaze)", false)
        .Desc(L"For videos named like a movie with its year or like an episode (S01E02), the title, year, season and "
              L"episode are sent to themoviedb.org; posters come from image.tmdb.org. Without a TMDB key, series are "
              L"looked up on tvmaze.com (in English, no key needed). This product uses the TMDB API but is not "
              L"endorsed or certified by TMDB.",
              L"Для видео, названных как фильм с годом или как серия (S01E02), название, год, сезон и серия "
              L"отправляются на themoviedb.org, постеры загружаются с image.tmdb.org. Без ключа TMDB сериалы ищутся "
              L"на tvmaze.com (на английском, ключ не нужен). This product uses the TMDB API "
              L"but is not endorsed or certified by TMDB (Moonbow использует API TMDB, но не одобрен и не "
              L"сертифицирован TMDB).")
        .Basic("tv", L"Posters and descriptions of films in the library.",
               L"Постеры и описания фильмов в медиатеке.");
    b.Text("privacy.tmdbKey", L"TMDB API key", L"Ключ API TMDB")
        .Hint(L"Paste your key", L"Вставьте свой ключ")
        .Desc(L"Free: create an account at themoviedb.org, then Settings, API, and request a key. Either the API key or "
              L"the API Read Access Token works. Stored encrypted for your Windows account.",
              L"Бесплатно: зарегистрируйтесь на themoviedb.org, откройте Settings, затем API, и запросите ключ. "
              L"Подойдёт и API Key, и API Read Access Token. Хранится зашифрованным для вашей учётной записи Windows.")
        .Secret()
        .When("privacy.fetchMetadata", "true");
    // app/library/LibRadio.cpp (net/RadioDirectory.cpp).
    b.parts = {"general.partOnline"};
    b.Toggle("privacy.radioDirectory", L"Find internet radio stations (radio-browser.info)",
             L"Искать интернет-радиостанции (radio-browser.info)", false)
        .Desc(L"Adds a directory to Network › Radio: the most voted stations, and a search by name, country and genre. "
              L"Only when you open it: what you type and the country and genre you pick are sent to radio-browser.info "
              L"(the list of its servers is read from all.api.radio-browser.info first). A station you play is reached "
              L"at its own address, as any stream is.",
              L"Добавляет в «Сеть › Радио» каталог: самые популярные станции и поиск по названию, стране и жанру. "
              L"Только когда вы открываете каталог: введённый текст, выбранные страна и жанр отправляются на "
              L"radio-browser.info (сначала список его серверов читается с all.api.radio-browser.info). Станция, "
              L"которую вы включаете, открывается по собственному адресу, как любая трансляция.");
    // app/library/LibPodcasts.cpp (net/Podcasts.cpp).
    b.Toggle("privacy.podcastSearch", L"Find podcasts by name (Apple Podcasts)", L"Искать подкасты по названию (Apple Podcasts)", false)
        .Desc(L"For the box in Network › Podcasts: what you type there and the country set in Windows are sent to "
              L"itunes.apple.com, and the covers it answers with come from Apple's servers. The podcasts you follow are "
              L"asked for new episodes at their own addresses, when you open the page.",
              L"Для строки поиска в «Сеть › Подкасты»: введённый текст и страна из настроек Windows отправляются на "
              L"itunes.apple.com, а обложки найденного берутся с серверов Apple. О новых выпусках подкасты, на которые вы "
              L"подписаны, спрашиваются по их собственным адресам, когда вы открываете страницу.");
    b.parts.clear();
    // app/Scrobbler.cpp.
    b.Toggle("privacy.lastfmSubmit", L"Scrobble songs to Last.fm", L"Скробблить песни в Last.fm", false)
        .Desc(L"After half a song or 4 minutes, its artist, title, album and length are sent to last.fm under your "
              L"account, and the song you start shows as playing there. Songs heard offline go later.",
              L"После половины песни или 4 минут её исполнитель, название, альбом и длительность отправляются на "
              L"last.fm в вашу учётную запись, а начатая песня видна там как играющая. Прослушанное без сети "
              L"отправляется позже.");
    b.Text("privacy.lastfmApiKey", L"Last.fm API key", L"Ключ API Last.fm")
        .Hint(L"Paste your key", L"Вставьте свой ключ")
        .Desc(L"Free: at last.fm/api/account/create make an API account (any name, such as Moonbow) and paste its API "
              L"key here and its shared secret below. Both are stored encrypted for your Windows account.",
              L"Бесплатно: на last.fm/api/account/create заведите API-аккаунт (любое имя, например Moonbow) и вставьте "
              L"сюда его API key, а ниже shared secret. Оба хранятся зашифрованными для вашей учётной записи Windows.")
        .Secret()
        .When("privacy.lastfmSubmit", "true");
    b.Text("privacy.lastfmApiSecret", L"Last.fm shared secret", L"Shared secret Last.fm")
        .Hint(L"Paste the secret", L"Вставьте секрет")
        .Secret()
        .When("privacy.lastfmSubmit", "true");
    b.Text("privacy.lastfmUser", L"Last.fm user name", L"Имя пользователя Last.fm")
        .When("privacy.lastfmSubmit", "true");
    b.Text("privacy.lastfmPassword", L"Last.fm password", L"Пароль Last.fm")
        .Desc(L"Used once to sign in: Moonbow keeps the session Last.fm gives, not the password.",
              L"Нужен один раз для входа: Moonbow хранит сессию, которую выдаёт Last.fm, а не пароль.")
        .Secret()
        .When("privacy.lastfmSubmit", "true");
    b.Text("privacy.lastfmSession", L"Last.fm session", L"Сессия Last.fm").Secret().Hidden();
    b.Toggle("privacy.listenbrainzSubmit", L"Submit listens to ListenBrainz", L"Отправлять прослушанное в ListenBrainz",
             false)
        .Desc(L"The same for listenbrainz.org, the open music history of the MetaBrainz Foundation.",
              L"То же для listenbrainz.org, открытой истории прослушиваний от MetaBrainz Foundation.");
    b.Text("privacy.listenbrainzToken", L"ListenBrainz user token", L"Токен пользователя ListenBrainz")
        .Hint(L"Paste your token", L"Вставьте свой токен")
        .Desc(L"Your user token from listenbrainz.org › Settings. Stored encrypted for your Windows account.",
              L"Ваш токен пользователя из listenbrainz.org › Settings. Хранится зашифрованным для вашей учётной "
              L"записи Windows.")
        .Secret()
        .When("privacy.listenbrainzSubmit", "true");
    // app/DiscordPresence.cpp.
    b.Pick("privacy.discordStatus", L"Show what plays in Discord", L"Показывать в Discord, что играет",
           {{"off", L"Off", L"Выкл."}, {"music", L"Music", L"Музыку"}, {"all", L"Music and videos", L"Музыку и видео"}},
           "off")
        .Desc(L"Your Discord profile shows the song or video Moonbow plays, while the Discord app runs on this "
              L"computer. Moonbow only tells the Discord app; Discord shares it with the people who see your profile.",
              L"В вашем профиле Discord видно песню или видео, которые играют в Moonbow, пока на этом компьютере "
              L"запущен Discord. Moonbow сообщает это только приложению Discord, а оно показывает тем, кто видит ваш "
              L"профиль.");
    b.Text("privacy.discordAppId", L"Discord application ID", L"ID приложения Discord")
        .Hint(L"Paste the ID", L"Вставьте ID")
        .Desc(L"Free: at discord.com/developers/applications make an application named as the status should read "
              L"(\"Listening to Moonbow\"), and paste its Application ID here. An image named \"moonbow\" under its Rich "
              L"Presence art assets shows next to the status.",
              L"Бесплатно: на discord.com/developers/applications создайте приложение с тем именем, которое должно быть "
              L"в статусе («Слушает Moonbow»), и вставьте сюда его Application ID. Картинка с именем «moonbow» в его "
              L"Rich Presence art assets появится рядом со статусом.")
        .When("privacy.discordStatus", "off", true);
    b.Button("privacy.clearOnline", L"Downloaded lyrics, posters and search results", L"Загруженные тексты, постеры и "
             L"результаты поиска", "clear-online-data", L"Clear", L"Очистить")
        .Desc(L"Delete what the online services sent. Subtitle files you downloaded stay. Clearing the history does "
              L"this too.",
              L"Удалить всё, что прислали онлайн-сервисы. Скачанные вами субтитры остаются. Очистка истории делает "
              L"то же самое.");
    // --automation only: point the services at local mock servers (src/net/Online.cpp, Server()).
    b.Text("privacy.lrclibServer", L"LRCLIB server", L"Сервер LRCLIB").Hidden();
    b.Text("privacy.opensubtitlesServer", L"OpenSubtitles server", L"Сервер OpenSubtitles").Hidden();
    b.Text("privacy.tmdbServer", L"TMDB server", L"Сервер TMDB").Hidden();
    b.Text("privacy.tmdbImageServer", L"TMDB image server", L"Сервер изображений TMDB").Hidden();
    b.Text("privacy.tvmazeServer", L"TVmaze server", L"Сервер TVmaze").Hidden();
    b.Text("privacy.lastfmServer", L"Last.fm server", L"Сервер Last.fm").Hidden();  // app/Scrobbler.cpp
    b.Text("privacy.listenbrainzServer", L"ListenBrainz server", L"Сервер ListenBrainz").Hidden();
    b.Text("privacy.podcastServer", L"Podcast directory server", L"Сервер каталога подкастов").Hidden();  // net/Podcasts.cpp
    b.Text("privacy.radioServer", L"Station directory server", L"Сервер каталога станций").Hidden();  // net/RadioDirectory.cpp

    // ===== Controls =====
    b.Cat("controls", "app", "hotkeys", L"Controls", L"Управление");

    b.Sec("shortcuts", L"Keyboard shortcuts", L"Сочетания клавиш");
    b.Button("controls.editShortcuts", L"Shortcut list", L"Список сочетаний", "edit-shortcuts", L"Edit keyboard shortcuts",
             L"Изменить сочетания клавиш")
        .Basic("hotkeys", L"Which key does what.",
               L"Какие клавиши что делают.");
    b.Button("controls.resetShortcuts", L"Reset all shortcuts", L"Сбросить все сочетания", "reset-shortcuts", L"Reset",
             L"Сбросить");
    b.Add("controls.keyBindings", ItemType::KeyBindings, L"Keyboard shortcuts", L"Сочетания клавиш",
          json::Value::MakeObject())
        .Hidden()
        .Desc(L"Overrides of the default shortcuts, edited in the Keyboard Shortcuts dialog.",
              L"Изменённые сочетания клавиш; редактируются в окне «Сочетания клавиш».");
    b.Toggle("controls.globalHotkeys", L"Global media hotkeys (Ctrl+Alt+Space/Arrows)",
             L"Глобальные клавиши управления (Ctrl+Alt+Пробел/Стрелки)", false)
        .Desc(L"Control play/pause, previous/next track, and volume with Ctrl+Alt shortcuts even while Moonbow is in the background.",
              L"Управляйте паузой, переключением треков и громкостью сочетаниями Ctrl+Alt, даже когда Moonbow в фоне.");

    // Every mouse gesture on the video, in one place where it can be switched off.
    b.Sec("mouse", L"Mouse over the video", L"Мышь над видео");
    b.Pick("controls.singleClick", L"Single click on the video", L"Одиночный щелчок по видео",
           {{"playPause", L"Play / Pause", L"Пауза / продолжить"},
            {"showControls", L"Show controls", L"Показать панель"},
            {"none", L"Do nothing", L"Ничего"}},
           "playPause");
    b.Pick("controls.doubleClick", L"Double click on the video", L"Двойной щелчок по видео",
           {{"fullscreen", L"Toggle fullscreen", L"Полный экран"},
            {"playPause", L"Play / Pause", L"Пауза / продолжить"},
            {"none", L"Do nothing", L"Ничего"}},
           "fullscreen")
        .Basic("fullscreen", L"What a double click on the picture does.",
               L"Что делает двойной щелчок по картинке.");
    b.Toggle("controls.doubleClickEdges", L"Double click near the left or right edge seeks",
             L"Двойной щелчок у левого или правого края перематывает", false)
        .Desc(L"Back or forward by the short skip, as on YouTube; more clicks there go on seeking.",
              L"Назад или вперёд на короткий шаг, как на YouTube; следующие щелчки там же перематывают дальше.");
    b.Toggle("controls.dragWindow", L"Drag the video to move the window", L"Перетаскивание видео двигает окно", true)
        .Desc(L"Grab the picture anywhere and move the window, as in Media Player Classic.",
              L"Возьмитесь за картинку в любом месте и перетащите окно, как в Media Player Classic.");
    b.Toggle("controls.holdSpeed", L"Press and hold for 2× speed", L"Удержание — скорость 2×", true)
        .Desc(L"Hold the left button on the video to play twice as fast until you let go.",
              L"Пока левая кнопка зажата на видео, оно идёт вдвое быстрее.");
    b.Toggle("controls.middleClick", L"Middle click toggles fullscreen", L"Средняя кнопка — полный экран", true);
    b.Toggle("controls.sideButtons", L"Side buttons go to the previous or next file",
             L"Боковые кнопки — предыдущий или следующий файл", true);
    b.Pick("controls.wheel", L"Scroll wheel", L"Колесо мыши",
           {{"volume", L"Volume", L"Громкость"}, {"seek", L"Seek", L"Перемотка"}, {"none", L"Do nothing", L"Ничего"}},
           "volume")
        .Basic("volume_value-high", L"The wheel changes the volume or seeks.",
               L"Колесо меняет громкость или перематывает.");
    b.Pick("controls.hwheel", L"Horizontal scroll", L"Горизонтальная прокрутка",
           {{"seek", L"Seek", L"Перемотка"}, {"volume", L"Volume", L"Громкость"}, {"none", L"Do nothing", L"Ничего"}},
           "seek");
    b.Toggle("controls.reverseScroll", L"Reverse scroll direction", L"Обратное направление прокрутки", false);

    b.Sec("skip", L"Skip amounts", L"Шаг перемотки");
    b.Number("controls.skipVeryShort", L"Very short skip", L"Очень короткий", 1, 3600, 1, 3).Unit(L"s", L"с");
    b.Number("controls.skipShort", L"Short skip", L"Короткий", 1, 3600, 1, 10).Unit(L"s", L"с");
    b.Number("controls.skipMedium", L"Medium skip", L"Средний", 1, 3600, 1, 60).Unit(L"s", L"с");
    b.Number("controls.skipLong", L"Long skip (Ctrl+Shift+arrows)", L"Длинный (Ctrl+Shift+стрелки)", 1, 3600, 1, 300)
        .Unit(L"s", L"с");

    b.Sec("remotes", L"Remotes", L"Удалённое управление");
    b.Toggle("controls.webRemote", L"Web remote control", L"Веб-пульт", false)
        .Hidden();  // not implemented yet
    b.Number("controls.webRemotePort", L"Port", L"Порт", 1024, 65535, 1, 8080).When("controls.webRemote", "true")
        .Hidden();  // not implemented yet
    b.inferred = true;
    b.Text("controls.webRemotePassword", L"Password", L"Пароль")
        .Secret()
        .Desc(L"Required to control Moonbow from a browser on another device.",
              L"Нужен, чтобы управлять Moonbow из браузера на другом устройстве.")
        .When("controls.webRemote", "true")
        .Hidden();  // not implemented yet
}

void BuildMedia(Builder& b) {
    // ===== Playback =====
    b.Cat("playback", "media", "playback", L"Playback", L"Воспроизведение");

    b.Sec("startup", L"Startup", L"Запуск");
    b.Pick("playback.resume", L"Continue where you left off", L"Продолжать с места остановки",
           {{"always", L"Always", L"Всегда", "yes"}, {"ask", L"Ask", L"Спрашивать", "no"},
            {"never", L"Never", L"Никогда", "no"}},
           "always")
        .Desc(L"Resume a file from the saved position. \"Ask\" offers to resume in a message instead.",
              L"Продолжать файл с сохранённого места. «Спрашивать» — предложить это в сообщении.")
        .Mpv("resume-playback")
        .Basic("replay", L"A film or song goes on from where you stopped.",
               L"Фильм или песня продолжится с того места, где вы остановились.");
    // App::AudioResumePoint: songs always start from the top, long audio goes on.
    b.Pick("playback.resumeAudio", L"Continue long audio", L"Продолжать длинное аудио",
           {{"off", L"Never", L"Никогда"},
            {"10", L"Longer than 10 minutes", L"Дольше 10 минут"},
            {"20", L"Longer than 20 minutes", L"Дольше 20 минут"},
            {"45", L"Longer than 45 minutes", L"Дольше 45 минут"}},
           "20")
        .Desc(L"Podcasts, audiobooks and long mixes go on where you stopped, a few seconds back. Songs start from "
              L"the beginning. Audiobooks (.m4b) of any length go on. Needs the history.",
              L"Подкасты, аудиокниги и длинные миксы продолжаются с места остановки, на несколько секунд раньше. "
              L"Песни начинаются сначала. Аудиокниги (.m4b) продолжаются при любой длине. Нужна история.")
        .When("playback.resume", "always");
    // One concept, one place: the key stays in privacy (saved values, App.cpp), the row sits under resume.
    b.Toggle("privacy.rememberPosition", L"Save the playback position", L"Сохранять место остановки", true)
        .Desc(L"Save where you stopped in each file, so that it can continue from there.",
              L"Запоминать, где вы остановились в каждом файле, чтобы продолжить с этого места.");  // Player::rememberPosition
    b.Toggle("playback.autoPlay", L"Start playing as soon as a file opens", L"Начинать воспроизведение сразу", true)
        .Desc(L"When off, files open paused on the first frame.",
              L"Если выключено, файл открывается на паузе на первом кадре.")
        .MpvBool("pause", "no", "yes")
        .Startup();
    b.Slider("playback.speed", L"Default playback speed", L"Скорость по умолчанию", 0.25, 2, 0.25, 1)
        .Unit(L"×", L"×")
        .Mpv("speed")
        .Startup()
        .Basic("speed", L"1× is the normal speed.",
               L"1× — обычная скорость.");
    b.Toggle("playback.pauseOnAudioFocus", L"Pause when another app plays sound",
             L"Пауза, когда другое приложение воспроизводит звук", false)
        .Desc(L"Pauses for calls, a video in a browser and other sound from other apps, and continues when it stops.",
              L"Ставит на паузу на время звонков, видео в браузере и другого звука из других приложений "
              L"и продолжает, когда он стихнет.");  // app/AudioFocus
    b.Toggle("playback.pauseOnDeviceLoss", L"Pause when the sound device is disconnected",
             L"Пауза, когда звуковое устройство отключено", true)
        .Desc(L"When headphones are unplugged or a Bluetooth headset drops, the sound would go on from the speakers. "
              L"Moonbow pauses instead, and stays paused. Screens and digital outputs, which go when the screen sleeps, "
              L"are left out.",
              L"Когда отключаются наушники или пропадает Bluetooth-гарнитура, звук продолжился бы из колонок. "
              L"Moonbow вместо этого ставит на паузу и ждёт вас. Мониторы и цифровые выходы, которые пропадают, когда "
              L"экран засыпает, не считаются.");  // app/AudioDevice

    b.Toggle("playback.pauseOnMinimize", L"Pause a video while Moonbow is minimized", L"Пауза, пока окно с видео свёрнуто", false)
        .Desc(L"Minimizing the window pauses the video, bringing it back plays on. Music goes on either way.",
              L"Свернули окно — видео встало на паузу, развернули — играет дальше. Музыка играет в любом случае.");

    b.Sec("tracks", L"Tracks", L"Дорожки");
    b.Pick("playback.videoQuality", L"Preferred video quality", L"Предпочтительное качество",
           {{"best", L"Best available", L"Лучшее доступное", "bestvideo+bestaudio/best"},
            {"2160", L"Up to 2160p", L"До 2160p", "bestvideo[height<=?2160]+bestaudio/best"},
            {"1440", L"Up to 1440p", L"До 1440p", "bestvideo[height<=?1440]+bestaudio/best"},
            {"1080", L"Up to 1080p", L"До 1080p", "bestvideo[height<=?1080]+bestaudio/best"},
            {"720", L"Up to 720p", L"До 720p", "bestvideo[height<=?720]+bestaudio/best"},
            {"480", L"Up to 480p", L"До 480p", "bestvideo[height<=?480]+bestaudio/best"}},
           "best")
        .Desc(L"Highest resolution to request from online video sites.",
              L"Максимальное разрешение при открытии видео с сайтов.")
        .Mpv("ytdl-format");
    b.Pick("playback.menuLanguage", L"Preferred menu language", L"Язык меню диска", LanguageChoices(false), "system")
        .Desc(L"Language for DVD and Blu-ray menus when the disc offers several.",
              L"Язык меню DVD и Blu-ray, если на диске их несколько.")
        .Hidden();  // not implemented yet
    // Track numbers are for odd files; the preferred languages (Audio, Subtitles) pick tracks otherwise.
    b.advanced = true;
    b.Number("playback.audioTrack", L"Default audio track", L"Аудиодорожка по умолчанию", 0, 99, 1, 0)
        .Hint(L"Auto", L"Авто")
        .Desc(L"Track number to start with. 0 picks automatically by the preferred language.",
              L"С какой дорожки начинать. 0 — выбрать автоматически по предпочтительному языку.")
        .MpvBuild("aid", BuildAid, "auto");
    b.Number("playback.subtitleTrack", L"Default subtitle track", L"Дорожка субтитров по умолчанию", 0, 99, 1, 0)
        .Hint(L"Auto", L"Авто")
        .Desc(L"Subtitle track number to start with. 0 picks automatically by the preferred language.",
              L"С какой дорожки субтитров начинать. 0 — выбрать автоматически по предпочтительному языку.")
        .MpvBuild("sid", BuildSid, "auto");
    b.advanced = false;

    // app/player/LiveState (library/FileSettings): restored through loadfile options.
    b.Sec("perFile", L"Per-file settings", L"Настройки для каждого файла");
    b.Toggle("playback.perFile", L"Remember settings for each file", L"Запоминать настройки для каждого файла", true)
        .Desc(L"The audio and subtitle tracks you pick and their delays come back the next time the file opens.",
              L"Выбранные аудиодорожка и субтитры и их задержки вернутся, когда файл откроется снова.");
    b.Toggle("playback.perFileAll", L"Also remember speed, picture and subtitle position",
             L"Запоминать также скорость, изображение и положение субтитров", false)
        .Desc(L"Speed, aspect ratio, zoom, rotation, flip, deinterlacing, the A-B loop and the subtitle position and "
              L"size are kept per file too. Every file then starts with its own values or the defaults.",
              L"Скорость, соотношение сторон, масштаб, поворот, отражение, деинтерлейсинг, повтор A-B, положение и "
              L"размер субтитров тоже запоминаются для каждого файла. Тогда каждый файл начинается со своих значений "
              L"или со значений по умолчанию.")
        .When("playback.perFile", "true");

    b.Sec("order", L"Order", L"Порядок");
    b.Pick("playback.repeat", L"Repeat", L"Повтор",
           {{"off", L"Off", L"Выкл."}, {"one", L"Current item", L"Текущий файл"}, {"all", L"All items", L"Все файлы"}},
           "off")
        .Desc(L"Play the current file or the whole queue again when it ends.",
              L"Повторять текущий файл или всю очередь после окончания.")
        // "All" is the queue's (App::Next): mpv holds only the playing and the queued file, and its
        // loop-playlist repeated the one file, or went back to the previous one.
        .MpvBuild("loop-file", BuildLoopFile, "no")
        .Basic("repeat_right", L"Repeat one file or the whole queue.",
               L"Повторять один файл или всю очередь.");
    b.Toggle("playback.shuffle", L"Shuffle", L"Перемешать", false)
        .Desc(L"Play the queue in random order.", L"Воспроизводить очередь в случайном порядке.")
        .MpvBool("shuffle")
        .Basic("shuffle_right", L"Play in random order.",
               L"Играть в случайном порядке.");
    b.Toggle("playback.folderAsPlaylist", L"Play the folder's other files next", L"Играть остальные файлы папки",
             false)
        .Desc(L"Opening one file queues the files next to it, and a series goes on to the next episode by itself. "
              L"Off: only that file plays; build a queue or a playlist to play more.",
              L"Открытый файл ставит в очередь соседние файлы, а сериал сам переходит к следующей серии. Если "
              L"выключено, играет только этот файл; чтобы играло больше, соберите очередь или плейлист.")
        .Basic("folder", L"After one episode, the next one starts by itself.",
               L"После одной серии сама включится следующая.");
    // app/player/IntroFinder.cpp: Skip intro and Skip credits for episodes without those chapters.
    b.Toggle("playback.findIntros", L"Find intros and credits by sound", L"Находить заставки и титры по звуку", true)
        .Desc(L"For an episode without chapters, Moonbow compares its first and last minutes with the next episode's "
              L"on this computer and offers Skip intro and Skip credits over the music they share. Nothing is sent "
              L"anywhere.",
              L"Для серии без глав Moonbow сравнивает её начало и конец со следующей серией на этом компьютере и "
              L"предлагает пропустить общую для них музыку: заставку и титры. Ничего никуда не отправляется.");
    b.Toggle("playback.autoSkip", L"Skip intros and credits by itself", L"Пропускать заставки и титры сам", false)
        .Desc(L"When an intro or the end credits start, Moonbow jumps past them, once in each episode. Off: a Skip "
              L"button appears instead.",
              L"Когда начинается заставка или титры, Moonbow сам перескакивает их, один раз в каждой серии. Если "
              L"выключено, появляется кнопка «Пропустить».")
        .Basic("next", L"The opening and the credits are skipped for you.", L"Заставка и титры пропускаются сами.");
    b.Pick("playback.folderOrder", L"Order of the folder's files", L"Порядок файлов папки",
           {{"explorer", L"As in Explorer", L"Как в Проводнике"},
            {"name", L"By name", L"По названию"},
            {"name:desc", L"By name, descending", L"По названию, в обратном порядке"},
            {"date:desc", L"Newest first", L"Сначала новые"},
            {"date", L"Oldest first", L"Сначала старые"},
            {"size:desc", L"Largest first", L"Сначала большие"}},
           "explorer")
        .Desc(L"The queue of an opened file or folder. \"As in Explorer\" takes the sorting of the open Explorer "
              L"window showing that folder (date, size or name), otherwise by name.",
              L"Очередь открытого файла или папки. «Как в Проводнике» берёт сортировку открытого окна Проводника с "
              L"этой папкой (по дате, размеру или названию), а без такого окна — по названию.");
    b.Toggle("playback.stopAfterEach", L"Stop after each item", L"Останавливаться после каждого файла", false)
        .Desc(L"Pause at the end of every file instead of moving to the next one.",
              L"Ставить на паузу в конце каждого файла, а не переходить к следующему.");
    b.Pick("playback.whenFinished", L"When playback finishes", L"По окончании воспроизведения",
           {{"stop", L"Stop", L"Остановить"},
            {"next", L"Play the next file in the folder", L"Следующий файл в папке"},
            {"close", L"Close the player", L"Закрыть плеер"}},
           "stop")
        .Desc(L"What to do after the last item of the queue.", L"Что делать после последнего файла очереди.")
        .Basic("stop", L"What happens when everything has played.",
               L"Что делать, когда всё доиграло.");

    b.Sec("seeking", L"Seeking", L"Перемотка");
    b.Toggle("playback.seekPrecise", L"Seek precisely", L"Точная перемотка", true)
        .Desc(L"Jump to the exact frame. Off is faster but lands on the nearest keyframe. Shift-click on the seek bar does the opposite once.",
              L"Переходить точно на нужный кадр. Без этого быстрее, но переход идёт к ближайшему ключевому кадру. Shift + щелчок по шкале один раз делает наоборот.")
        .MpvBool("hr-seek", "yes", "default");
    b.inferred = true;
    b.Toggle("playback.seekPreview", L"Show a preview over the seek bar", L"Превью кадра над полосой перемотки", true)
        .Desc(L"Show a small frame preview while hovering the seek bar.",
              L"Показывать маленький кадр при наведении на полосу перемотки.");

    // ===== Video =====
    b.Cat("video", "media", "video", L"Video", L"Видео");

    b.Sec("output", L"Output", L"Вывод");
    b.Toggle("video.enabled", L"Enable video", L"Показывать видео", true)
        .Desc(L"Turn off to play only the sound of video files.", L"Выключите, чтобы у видеофайлов играл только звук.")
        .MpvBuild("vid", BuildVid, "auto");
    b.Toggle("video.startFullscreen", L"Start videos in fullscreen", L"Открывать видео на весь экран", false)
        .Desc(L"Switch to fullscreen as soon as a video starts.", L"Переходить в полноэкранный режим при запуске видео.")
        .Basic("fullscreen", L"Videos open full screen right away.",
               L"Видео сразу открывается на весь экран.");
    // app/App.cpp FitIfPending, next to the fullscreen start.
    b.Toggle("video.startPip", L"Start videos in a small window", L"Открывать видео в маленьком окне", false)
        .Desc(L"Each video plays in the small window that stays above the others (picture in picture), and the library "
              L"stays out of the way. Starting in fullscreen, when it is on, comes first.",
              L"Каждое видео идёт в маленьком окне поверх остальных (картинка в картинке), а медиатека не мешает. "
              L"Если включён запуск на весь экран, он главнее.")
        .Basic("pip", L"Videos open in a small window in the corner.", L"Видео открывается в маленьком окне в углу.");
    // app/Desktop: SyncScreenRate.
    b.Toggle("video.matchRefresh", L"Match the screen to the video in fullscreen", L"Подстраивать частоту экрана под видео", false)
        .Desc(L"In fullscreen the screen switches to a refresh rate the video fits evenly, such as 48 or 120 Hz for a "
              L"24 fps film, so motion is smooth without repeated frames. It goes black for a moment while switching.",
              L"На весь экран монитор переходит на частоту, которая делится на частоту кадров видео, например 48 или "
              L"120 Гц для фильма 24 к/с: движение идёт ровно, без повторов кадров. При переключении экран на миг гаснет.");
    b.Toggle("video.stopScreensaver", L"Stop the screensaver during playback", L"Отключать заставку при просмотре", true)
        .Desc(L"Keep the screen on while a video is playing.", L"Не давать экрану гаснуть, пока идёт видео.")
        .MpvBool("stop-screensaver");
    b.Toggle("video.wallpaper", L"Play video as desktop wallpaper", L"Видео вместо обоев рабочего стола", false)
        .Desc(L"Draw the video behind the desktop icons. Controls stay in the tray menu.",
              L"Показывать видео под значками рабочего стола. Управление — через меню в трее.")
        .Hidden();  // not implemented yet
    b.inferred = true;
    b.Pick("video.hdr", L"HDR output", L"Вывод HDR",
           {{"auto", L"Auto", L"Авто"},
            {"off", L"Off", L"Выкл."},
            {"hdr10", L"HDR10", L"HDR10"},
            {"hlg", L"HLG", L"HLG"}},
           "auto")
        .Desc(L"Auto sends HDR to the display when Windows HDR is on and tone-maps to SDR otherwise. HDR10+ and "
              L"Dolby Vision videos reach the display as HDR10, with their brightness data used for tone mapping.",
              L"«Авто» передаёт HDR на дисплей, если в Windows включён HDR, иначе приводит картинку к SDR. Видео в "
              L"HDR10+ и Dolby Vision идут на дисплей как HDR10, их данные о яркости учитываются при тональной "
              L"компрессии.")
        .MpvBuild("target-colorspace-hint", BuildHdrHint, "yes")
        .MpvBuild("target-trc", BuildHdrTrc, "auto")
        .MpvBuild("target-prim", BuildHdrPrim, "auto");
    b.inferred = false;

    // app/player/ScreenColor: what this screen needs, from what Windows says about it. The options behind
    // these rows (a display profile, the BT.709 container, the curve, gamut mapping, dithering) come from its plan.
    b.Sec("color", L"Color", L"Цвет");
    b.Pick("video.colorMode", L"Color on this screen", L"Цвет на этом экране",
           {{"auto", L"Auto", L"Авто"},
            {"srgb", L"Standard sRGB", L"Стандартный sRGB"},
            {"profile", L"By the screen profile", L"По профилю экрана"}},
           "auto")
        .Desc(L"Auto matches the colors to this screen. If Windows manages the screen's color itself, the player adds "
              L"nothing; on a wide-gamut screen that Windows leaves alone, it converts the colors to the screen. "
              L"Standard sRGB leaves them as they are, for screens in their sRGB mode. By the screen profile uses "
              L"the profile Windows has for the screen, or the file below.",
              L"«Авто» подгоняет цвета под этот экран. Если Windows сам управляет цветом экрана, плеер ничего не "
              L"добавляет; на широкогамутном экране, которым Windows не занимается, плеер приводит цвета к экрану. "
              L"«Стандартный sRGB» оставляет цвета как есть, для экранов в их режиме sRGB. «По профилю экрана» берёт "
              L"профиль, который Windows знает для экрана, или файл ниже.")
        .Basic("tv", L"Colors match what this screen can show.", L"Цвета соответствуют возможностям этого экрана.")
        .MpvBuild("icc-profile", BuildIccProfile, "")
        .MpvBuild("icc-intent", BuildIccIntent, "1")
        .MpvBuild("target-prim", BuildHdrPrim, "auto")
        .MpvBuild("target-trc", BuildHdrTrc, "auto")
        .MpvBuild("gamut-mapping-mode", BuildGamutMapping, "auto")
        .MpvBuild("dither-depth", BuildDitherDepth, "auto");
    b.inferred = true;
    b.Toggle("video.colorReport", L"Show the color report", L"Показывать отчёт о цвете", false)
        .Desc(L"A panel over the video that says in plain words what the file's colors are, what the screen is, and "
              L"what the player does about it.",
              L"Панель поверх видео: простыми словами, какие цвета в файле, что за экран и что с этим делает плеер.");
    b.Pick("video.displayGamma", L"Screen gamma", L"Гамма экрана",
           {{"video", L"As in the video", L"Как в видео"},
            {"srgb", L"sRGB", L"sRGB"},
            {"g22", L"Gamma 2.2", L"Гамма 2,2"},
            {"g24", L"Gamma 2.4", L"Гамма 2,4"}},
           "video")
        .Desc(L"The curve this screen shows. As in the video leaves the grays as they are. The others convert the "
              L"video to the curve you pick: 2.2 suits most monitors, sRGB screens that follow it exactly.",
              L"Кривая, по которой экран показывает яркость. «Как в видео» оставляет серые тона как есть. Остальные "
              L"пересчитывают видео под выбранную кривую: 2,2 подходит большинству мониторов, sRGB — экранам, которые "
              L"точно ей следуют.");
    b.Path("video.colorProfile", L"Screen profile file", L"Файл профиля экрана", PathKind::File)
        .Browse()
        .Hint(L"From Windows", L"Из Windows")
        .Desc(L"An ICC profile of your screen, for example one made with a colorimeter. Used by \"By the screen "
              L"profile\".",
              L"ICC-профиль вашего экрана, например снятый колориметром. Используется режимом «По профилю экрана».")
        .When("video.colorMode", "profile");
    b.Pick("video.iccIntent", L"Profile rendering intent", L"Намерение профиля",
           {{"relative", L"Relative colorimetric", L"Относительное колориметрическое"},
            {"perceptual", L"Perceptual", L"Перцептивное"},
            {"saturation", L"Saturation", L"Насыщенность"},
            {"absolute", L"Absolute colorimetric", L"Абсолютное колориметрическое"}},
           "relative")
        .Desc(L"How colors the screen cannot show are fitted. Relative colorimetric keeps the colors that fit exactly "
              L"as they are.",
              L"Как укладываются цвета, которые экран показать не может. «Относительное колориметрическое» оставляет "
              L"цвета, которые помещаются, точно как есть.");
    b.inferred = false;

    b.inferred = true;
    b.Sec("quality", L"Image quality", L"Качество изображения");
    {
        auto q = b.Pick("video.quality", L"Preset", L"Пресет",
                        {{"fast", L"Fast", L"Быстро"},
                         {"balanced", L"Balanced", L"Сбалансированно"},
                         {"high", L"High quality", L"Максимум"}},
                        "balanced")
        .Basic("video", L"High quality looks best but needs a strong graphics card.",
               L"«Максимум» — лучшая картинка, но нужна мощная видеокарта.");
        q.Desc(L"Image quality preset: how the picture is scaled and processed on the graphics card. Fast suits weak or battery-powered "
               L"laptops; High quality needs a dedicated graphics card for 4K.",
               L"Пресет качества изображения: как видеокарта масштабирует и обрабатывает картинку. «Быстро» подходит слабым ноутбукам и работе "
               L"от батареи; для «Максимума» в 4K нужна дискретная видеокарта.")
            .MpvBuild("scale", BuildScale, "lanczos")
            .MpvBuild("libplacebo-opts", BuildPlacebo, "dynamic_constants=no")
            .MpvBuild("dscale", BuildFastScaler, "hermite")
            .MpvBuild("cscale", BuildFastScaler, "")
            .MpvBuild("dither", BuildFastOff, "fruit")
            .MpvBuild("correct-downscaling", BuildFastOff, "yes")
            .MpvBuild("linear-downscaling", BuildFastOff, "yes")
            .MpvBuild("sigmoid-upscaling", BuildFastOff, "yes")
            .MpvBuild("scale-antiring", BuildAntiring, "0")
            .MpvBuild("hdr-peak-percentile", BuildPeakPercentile, "0")
            .MpvBuild("hdr-contrast-recovery", BuildContrastRecovery, "0")
            .MpvBuild("hdr-compute-peak", BuildComputePeak, "auto")
            .MpvBuild("hwdec-extra-frames", BuildExtraFrames, "auto");
    }
    // App::UpdatePowerSaving: the preset above reads "fast" while this applies.
    b.Pick("video.batteryQuality", L"On battery", L"От батареи",
           {{"saver", L"Fast with energy saver on", L"«Быстро» при экономии заряда"},
            {"fast", L"Always Fast", L"Всегда «Быстро»"},
            {"same", L"Same as plugged in", L"Как от сети"}},
           "saver")
        .Desc(L"Laptops: on battery, draw the picture with the Fast preset to save power. It keeps the graphics card "
              L"freer and takes about 50 MB less memory, 115 MB with 4K video. An upscaling method picked below stays.",
              L"Для ноутбуков: от батареи рисовать картинку с пресетом «Быстро», чтобы беречь заряд. Видеокарта "
              L"загружена меньше, памяти нужно примерно на 50 МБ меньше, с видео 4K — на 115 МБ. Выбранный ниже "
              L"способ увеличения остаётся.");
    b.Pick("video.upscaler", L"Upscaling method", L"Способ увеличения",
           {{"auto", L"From the quality setting", L"По настройке качества"},
            {"bilinear", L"Bilinear (fastest)", L"Билинейный (самый быстрый)"},
            {"spline36", L"Spline36", L"Spline36"},
            {"lanczos", L"Lanczos", L"Lanczos"},
            {"ewa_lanczos", L"EWA Lanczos", L"EWA Lanczos"},
            {"ewa_lanczossharp", L"EWA Lanczos Sharp (best)", L"EWA Lanczos Sharp (лучший)"}},
           "auto")
        .Desc(L"Filter used to enlarge videos smaller than the window.",
              L"Фильтр, которым увеличиваются видео меньше окна.")
        .MpvBuild("libplacebo-opts", BuildPlacebo, "dynamic_constants=no")
        .MpvBuild("scale", BuildScale, "lanczos");
    b.Toggle("video.superResolution", L"AI upscaling (NVIDIA RTX / Intel)", L"Увеличение с помощью ИИ (NVIDIA RTX / Intel)", false)
        .Desc(L"Enlarge low-resolution video with the graphics card's Video Super Resolution. Needs an NVIDIA RTX or "
              L"Intel Arc / Core Ultra GPU and Direct3D 11 hardware decoding.",
              L"Увеличивать видео низкого разрешения через Video Super Resolution видеокарты. Нужна NVIDIA RTX или "
              L"Intel Arc / Core Ultra и аппаратное декодирование Direct3D 11.")
        .Basic("zoom", L"Makes old and small videos sharper. Needs NVIDIA RTX or Intel Arc.",
               L"Делает старые и маленькие видео чётче. Нужна NVIDIA RTX или Intel Arc.");
    b.Toggle("video.trueHdr", L"NVIDIA RTX Video HDR", L"HDR из SDR (NVIDIA RTX Video HDR)", false)
        .Desc(L"Turn SDR video into HDR on NVIDIA RTX cards. Needs Windows HDR on and Direct3D 11 hardware decoding.",
              L"Превращать SDR-видео в HDR на видеокартах NVIDIA RTX. Нужны включённый HDR в Windows и аппаратное "
              L"декодирование Direct3D 11.");
    b.Toggle("video.deband", L"Smooth gradients (debanding)", L"Сглаживать градиенты (дебандинг)", false)
        .Desc(L"Smooth out color banding in gradients (skies, dark scenes).",
              L"Сглаживает ступеньки в градиентах (небо, тёмные сцены).")
        .MpvBuild("deband", BuildDeband, "no")
        .MpvBuild("deband-range", BuildDebandRange, "16");
    b.Slider("video.debandRange", L"Smoothing radius", L"Радиус сглаживания", 1, 64, 1, 16)
        .Desc(L"How far debanding looks for steps. 16 suits most videos.",
              L"Как далеко искать ступеньки. Для большинства видео подходит 16.")
        .When("video.deband", "true")
        .MpvBuild("deband-range", BuildDebandRange, "16");
    b.Slider("video.filmGrain", L"Masking grain", L"Маскирующее зерно", 0, 256, 1, 48)
        .Desc(L"Grain added after smoothing to hide the remaining steps.",
              L"Зерно, которое добавляется после сглаживания, чтобы скрыть остатки ступенек.")
        .When("video.deband", "true")
        .Mpv("deband-grain");

    b.Sec("tonemapping", L"HDR brightness and color", L"Яркость и цвета HDR");
    b.Pick("video.toneMapping", L"Brightness fitting (tone mapping)", L"Подгонка яркости (тональная компрессия)",
           {{"auto", L"Automatic", L"Автоматически", "auto"},
            {"bt.2390", L"BT.2390", L"BT.2390", "bt.2390"},
            {"bt.2446a", L"BT.2446a", L"BT.2446a", "bt.2446a"},
            {"spline", L"Spline", L"Spline", "spline"},
            {"st2094-40", L"ST 2094-40 (HDR10+)", L"ST 2094-40 (HDR10+)", "st2094-40"},
            {"hable", L"Hable (filmic)", L"Hable (кинематографичная)", "hable"},
            {"mobius", L"Mobius", L"Mobius", "mobius"},
            {"reinhard", L"Reinhard", L"Reinhard", "reinhard"},
            {"clip", L"Clip", L"Обрезка", "clip"}},
           "auto")
        .Desc(L"How HDR brightness is fitted to a screen that can't show all of it.",
              L"Как яркость HDR укладывается в возможности экрана.")
        .Mpv("tone-mapping");
    b.Pick("video.gamutMapping", L"Color fitting (gamut mapping)", L"Подгонка цветов (цветовой охват)",
           {{"auto", L"Automatic", L"Автоматически", "auto"},
            {"perceptual", L"Perceptual", L"Перцептивное", "perceptual"},
            {"relative", L"Relative colorimetric", L"Относительное колориметрическое", "relative"},
            {"saturation", L"Saturation", L"Насыщенность", "saturation"},
            {"desaturate", L"Desaturate", L"Обесцвечивание", "desaturate"},
            {"clip", L"Clip", L"Обрезка", "clip"}},
           "auto")
        .Desc(L"How wide-gamut colors are fitted to the screen.", L"Как широкий цветовой охват укладывается в экран.")
        .MpvBuild("gamut-mapping-mode", BuildGamutMapping, "auto");
    b.Pick("video.hdrComputePeak", L"Measure scene brightness", L"Измерять яркость сцены",
           {{"auto", L"Automatic", L"Автоматически"}, {"yes", L"On", L"Вкл."}, {"no", L"Off", L"Выкл."}}, "auto")
        .Desc(L"Analyze each frame's brightness to fit it more accurately. Costs some GPU time.",
              L"Анализировать яркость каждого кадра, чтобы точнее подгонять яркость. Немного нагружает видеокарту.")
        .MpvBuild("hdr-compute-peak", BuildComputePeak, "auto");
    b.Number("video.targetPeak", L"Display peak brightness", L"Пиковая яркость экрана", 0, 10000, 10, 0)
        .Unit(L"nits", L"нит")
        .Hint(L"Auto", L"Авто")
        .Desc(L"Brightest white your screen can show. 0 detects it automatically.",
              L"Самый яркий белый, который может показать экран. 0 — определить автоматически.")
        .MpvBuild("target-peak", BuildTargetPeak, "auto");
    b.Number("video.sdrWhite", L"SDR white on an HDR screen", L"Белый SDR на HDR-экране", 0, 1000, 10, 0)
        .Unit(L"nits", L"нит")
        .Hint(L"From Windows", L"Из Windows")
        .Desc(L"The brightness SDR video gets while Windows HDR is on. 0 follows the SDR brightness slider of Windows.",
              L"Яркость, с которой показывается SDR-видео при включённом HDR в Windows. 0 — как ползунок яркости SDR "
              L"в Windows.")
        .MpvBuild("hdr-reference-white", BuildSdrWhite, "auto");

    b.Sec("motion", L"Motion", L"Движение");
    b.Toggle("video.smoothMotion", L"Smooth motion", L"Плавное движение", false)
        .Desc(L"Sync video to the display and blend frames, so 24 fps films pan without judder on 60 Hz screens.",
              L"Подстраивать видео под частоту экрана и смешивать кадры, чтобы фильмы 24 кадр/с без рывков шли на "
              L"экранах 60 Гц.")
        .MpvBuild("video-sync", BuildVideoSync, "audio")
        .MpvBool("interpolation")
        .MpvBuild("tscale", BuildTscale, "oversample")
        .MpvBuild("hwdec-extra-frames", BuildExtraFrames, "auto");
    b.Pick("video.motionBlend", L"Frame blending", L"Смешивание кадров",
           {{"oversample", L"Sharp", L"Чёткое"}, {"linear", L"Soft", L"Мягкое"}}, "oversample")
        .Desc(L"Sharp keeps frames crisp and blends only at their edges; Soft blends more and looks smoother.",
              L"«Чёткое» сохраняет резкость и смешивает кадры только на стыках; «Мягкое» смешивает сильнее и "
              L"выглядит плавнее.")
        .When("video.smoothMotion", "true")
        .MpvBuild("tscale", BuildTscale, "oversample");
    // app/player/LiveState.cpp, ApplyUpscaler: mpv's amf_frc filter.
    b.Toggle("video.amdFrameRate", L"Double the frame rate on AMD Radeon", L"Удваивать частоту кадров на AMD Radeon",
             false)
        .Desc(L"AMD Fluid Motion Video: the graphics card computes a frame between each two, so motion looks "
              L"smoother. Needs an AMD Radeon card and Direct3D 11 hardware decoding; with other cards it does nothing.",
              L"AMD Fluid Motion Video: видеокарта досчитывает кадр между каждыми двумя, и движение выглядит "
              L"плавнее. Нужны видеокарта AMD Radeon и аппаратное декодирование Direct3D 11; с другими видеокартами "
              L"ничего не делает.");
    // Enabled user shaders ("a.glsl|b.hook" in <data>\shaders); toggled in the player's quick settings.
    b.Sec("shaders", L"Shaders", L"Шейдеры");
    b.Text("video.shaders", L"Custom shaders", L"Свои шейдеры")
        .Desc(L"Shader files (.glsl, .hook) from the shaders folder in %APPDATA%\\Moonbow. Put files there and turn "
              L"them on here or in the player's quick settings.",
              L"Файлы шейдеров (.glsl, .hook) из папки shaders в %APPDATA%\\Moonbow. Положите файлы туда и включайте "
              L"их здесь или в быстрых настройках плеера.")
        .MpvBuild("glsl-shaders", BuildGlslShaders, "");
    b.inferred = false;

    b.Sec("picture", L"Picture", L"Изображение");
    b.Slider("video.hue", L"Hue", L"Оттенок", -100, 100, 1, 0).Mpv("hue");
    b.Slider("video.brightness", L"Brightness", L"Яркость", -100, 100, 1, 0).Mpv("brightness");
    b.Slider("video.contrast", L"Contrast", L"Контраст", -100, 100, 1, 0).Mpv("contrast");
    b.Slider("video.saturation", L"Saturation", L"Насыщенность", -100, 100, 1, 0).Mpv("saturation");
    b.Slider("video.gamma", L"Gamma", L"Гамма", -100, 100, 1, 0).Mpv("gamma");
    // From components/Video-Essential (debanding and film grain moved to Image Quality).
    b.inferred = true;
    b.Slider("video.sharpen", L"Sharpen", L"Резкость", 0, 10, 0.5, 0)
        .Desc(L"Contrast-adaptive sharpening on the graphics card. 0 turns it off.",
              L"Адаптивное повышение резкости на видеокарте. 0 — выключено.")
        .MpvBuild("glsl-shaders", BuildGlslShaders, "")
        .MpvBuild("glsl-shader-opts", BuildShaderOpts, "")
        .MpvBuild("vf", BuildVf);
    b.inferred = false;
    b.Button("video.resetPicture", L"Reset picture", L"Сбросить изображение", "reset-picture", L"Reset", L"Сбросить");

    b.Sec("deinterlacing", L"Interlaced video", L"Чересстрочное видео");
    b.Pick("video.deinterlace", L"Remove comb lines (deinterlacing)", L"Убирать гребёнку (деинтерлейсинг)",
           {{"auto", L"Automatic", L"Автоматически"}, {"on", L"On", L"Вкл."}, {"off", L"Off", L"Выкл."}}, "auto")
        .Desc(L"Remove comb lines from interlaced video (TV recordings, DVDs). Automatic applies it only to "
              L"interlaced frames.",
              L"Убирает «гребёнку» в чересстрочном видео (записи ТВ, DVD). «Автоматически» — только для "
              L"чересстрочных кадров.")
        .MpvBuild("deinterlace", BuildDeinterlace, "no")
        .MpvBuild("hwdec-extra-frames", BuildExtraFrames, "auto");
    // Automatic is mpv's switch: the graphics card's video processor (d3d11vpp) with hardware decoding.
    b.Pick("video.deinterlaceMethod", L"Method", L"Метод",
           {{"auto", L"Graphics card (recommended)", L"Видеокарта (рекомендуется)"},
            {"bwdif", L"Bwdif (CPU-heavy)", L"Bwdif (нагружает процессор)"},
            {"yadif", L"Yadif (CPU-heavy)", L"Yadif (нагружает процессор)"}},
           "auto")
        .Desc(L"The graphics card deinterlaces without extra CPU load. Bwdif and Yadif run on the processor and copy "
              L"every frame to memory: they take many times more processor power, most of all on 4K video.",
              L"Видеокарта устраняет чересстрочность без нагрузки на процессор. Bwdif и Yadif работают на процессоре и "
              L"копируют каждый кадр в память: процессор нагружается в разы сильнее, особенно на видео 4K.")
        .When("video.deinterlace", "off", true)
        .MpvBuild("deinterlace", BuildDeinterlace, "no")
        .MpvBuild("vf", BuildVf);

    b.Sec("framing", L"Framing", L"Кадрирование");
    b.Pick("video.aspect", L"Aspect ratio", L"Соотношение сторон",
           {{"auto", L"Automatic", L"Автоматически", "no"},
            {"16:9", L"16:9", L"16:9", "16:9"},
            {"4:3", L"4:3", L"4:3", "4:3"},
            {"21:9", L"21:9", L"21:9", "21:9"},
            {"2.35:1", L"2.35:1", L"2.35:1", "2.35:1"},
            {"16:10", L"16:10", L"16:10", "16:10"},
            {"5:4", L"5:4", L"5:4", "5:4"},
            {"1:1", L"1:1", L"1:1", "1:1"}},
           "auto")
        .Desc(L"Force a picture shape when a file reports the wrong one.",
              L"Принудительная форма кадра, если файл сообщает неправильную.")
        .Mpv("video-aspect-override");
    b.Pick("video.crop", L"Crop", L"Обрезка",
           {{"none", L"None", L"Нет"},
            {"16:9", L"16:9", L"16:9"},
            {"4:3", L"4:3", L"4:3"},
            {"21:9", L"21:9", L"21:9"},
            {"2.35:1", L"2.35:1", L"2.35:1"},
            {"custom", L"Custom", L"Своя"}},
           "none")
        .Desc(L"Cut black bars or crop the picture to a shape.", L"Убрать чёрные полосы или обрезать кадр до нужной формы.");
    b.inferred = true;
    // components/Video-Crop. Crop is mpv's video-crop, set per file by app/player/LiveState (it needs
    // the video size); the GPU cuts the picture, frames stay in video memory.
    for (auto [key, en, ru] : {std::tuple{"video.cropTop", L"Top", L"Сверху"},
                               std::tuple{"video.cropBottom", L"Bottom", L"Снизу"},
                               std::tuple{"video.cropLeft", L"Left", L"Слева"},
                               std::tuple{"video.cropRight", L"Right", L"Справа"}}) {
        b.Number(key, en, ru, 0, 4000, 1, 0)
            .Unit(L"px", L"пкс")
            .Group("crop")
            .When("video.crop", "custom");
    }
    b.Toggle("video.keepAspect", L"Keep aspect ratio when resizing", L"Сохранять пропорции при изменении окна", true)
        .MpvBool("keepaspect");

    b.Sec("screenshots", L"Screenshots", L"Скриншоты");
    b.Path("video.screenshotDir", L"Save screenshots to", L"Папка для скриншотов", PathKind::Folder)
        .Hint(L"Pictures\\Moonbow", L"Изображения\\Moonbow")
        .MpvBuild("screenshot-dir", BuildScreenshotDir)
        .Basic("snapshot", L"Where frame snapshots are saved.",
               L"Куда сохраняются снимки кадра.");
    b.Pick("video.screenshotFormat", L"Screenshot format", L"Формат скриншотов",
           {{"png", L"PNG", L"PNG", "png"}, {"jpg", L"JPEG", L"JPEG", "jpg"}, {"webp", L"WebP", L"WebP", "webp"}},
           "png")
        .Mpv("screenshot-format");
    b.Slider("video.screenshotQuality", L"JPEG quality", L"Качество JPEG", 1, 100, 1, 90)
        .When("video.screenshotFormat", "jpg")
        .Mpv("screenshot-jpeg-quality");
    b.Toggle("video.screenshotSubtitles", L"Include subtitles", L"Вместе с субтитрами", true);
    b.advanced = true;
    b.Text("video.screenshotTemplate", L"File name template", L"Шаблон имени файла", "%F-%P")
        .Desc(L"mpv template: %F is the file name, %P the time with milliseconds, %n a counter.",
              L"Шаблон mpv: %F — имя файла, %P — время с миллисекундами, %n — счётчик.")
        .Mpv("screenshot-template")
        .Reset("mpv-shot%n");

    // ===== Colorist =====
    // app/player/Colorist (views over the picture, guides, picker), VideoFeed and ScopesView (scopes).
    b.Cat("colorist", "media", "colorist", L"Colorist", L"Колорист");
    b.parts = {"colorist.enabled"};

    b.Sec("tools", L"Tools", L"Инструменты");
    b.Toggle("colorist.scopesWindow", L"Video scopes in a separate window", L"Видеоскопы в отдельном окне", false)
        .Desc(L"Waveform, RGB parade, vectorscope, histogram and the frame's numbers in a window of their own; put it "
              L"on a second screen. Right-click it to choose what it shows. They measure the picture with the "
              L"settings of Video › Picture applied.",
              L"Вейвформ, RGB-парад, вектороскоп, гистограмма и числа кадра в отдельном окне — его удобно держать на "
              L"втором экране. Щелчок правой кнопкой — выбрать, что показывать. Скопы измеряют картинку с "
              L"настройками из Видео › Изображение.")
        .Basic("waveform_twotone", L"Waveform, parade, vectorscope and histogram, beside the player.",
               L"Вейвформ, парад, вектороскоп и гистограмма рядом с плеером.")
        .When("colorist.enabled", "true");
    b.Toggle("colorist.timecode", L"SMPTE timecode on the player bar", L"Таймкод SMPTE на панели плеера", false)
        .Desc(L"Shows playback position and duration as HH:MM:SS:FF frames while a video is playing.",
              L"Показывает позицию и длительность в формате ЧЧ:ММ:СС:КК (кадры), пока воспроизводится видео.")
        .When("colorist.enabled", "true");

    b.Sec("scopes", L"Scopes", L"Скопы");
    b.Pick("colorist.matrix", L"Colour standard", L"Цветовой стандарт",
           {{"auto", L"From the video", L"По видео"},
            {"bt709", L"BT.709 (HD)", L"BT.709 (HD)"},
            {"bt601", L"BT.601 (SD)", L"BT.601 (SD)"},
            {"bt2020", L"BT.2020 (UHD)", L"BT.2020 (UHD)"}},
           "auto")
        .Desc(L"How luma and colour difference are computed, for the scopes, false colour and zebras. The "
              L"vectorscope's colour bar targets follow it.",
              L"Как считаются яркость (luma) и цветоразностные сигналы — для скопов, ложного цвета и зебры. По нему же "
              L"стоят мишени цветных полос на вектороскопе.")
        .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
    b.Pick("colorist.units", L"Scale", L"Шкала",
           {{"10bitfull", L"10-bit (0–1023)", L"10 бит (0–1023)"},
            {"percent", L"Percent (0–100 %)", L"Проценты (0–100 %)"},
            {"8bit", L"8-bit video levels (16–235)", L"8-битные уровни видео (16–235)"},
            {"10bit", L"10-bit video levels (64–940)", L"10-битные уровни видео (64–940)"}},
           "10bitfull")
        .Desc(L"Units of the waveform, the histogram and the readouts. 10-bit is the scale grading suites show: "
              L"black 0, white 1023. Video levels are the values stored in a limited-range file: black is 16 (64 in "
              L"10 bits), white 235 (940).",
              L"Единицы вейвформа, гистограммы и показаний. «10 бит» — шкала программ цветокоррекции: чёрный 0, "
              L"белый 1023. Уровни видео — значения, записанные в файле с ограниченным диапазоном: чёрный — 16 (64 "
              L"в 10 битах), белый — 235 (940).");
    b.Pick("colorist.rate", L"Updates per second", L"Обновлений в секунду",
           {{"5", L"5", L"5"}, {"10", L"10", L"10"}, {"15", L"15", L"15"}, {"25", L"25", L"25"}, {"30", L"30", L"30"}},
           "15")
        .Desc(L"How often the scopes read the frame during playback; a paused frame is read once. Each reading "
              L"copies the frame from the graphics card: with 4K video, fewer updates keep playback smooth. Moonbow "
              L"slows them down by itself when a reading takes long.",
              L"Как часто скопы читают кадр во время воспроизведения; кадр на паузе читается один раз. Каждое "
              L"чтение копирует кадр из видеокарты: с видео 4K меньше обновлений сохраняют плавность. Если чтение "
              L"идёт долго, Moonbow сам делает их реже.");
    b.Slider("colorist.brightness", L"Trace brightness", L"Яркость следа", 10, 100, 5, 50)
        .Desc(L"How bright the waveform, parade and vectorscope draw: brighter shows sparse detail, dimmer keeps "
              L"the busy parts apart.",
              L"Насколько ярко рисуются вейвформ, парад и вектороскоп: ярче — видны редкие детали, тусклее — плотные "
              L"участки не сливаются.");
    b.Pick("colorist.vectorTargets", L"Vectorscope targets", L"Мишени вектороскопа",
           {{"75", L"75 % colour bars", L"Цветные полосы 75 %"}, {"100", L"100 % colour bars", L"Цветные полосы 100 %"}},
           "75");
    b.Toggle("colorist.skinLine", L"Skin tone line", L"Линия телесных тонов", true)
        .Desc(L"A line on the vectorscope where skin of every complexion falls.",
              L"Линия на вектороскопе, на которую ложится кожа любого оттенка.");
    // The scopes window's own options, set from its right-click menu (app/player/ScopesView.cpp);
    // the menu shows these labels.
    b.Toggle("colorist.showWaveform", L"Waveform", L"Вейвформ", true).Hidden();
    b.Toggle("colorist.showParade", L"Parade", L"Парад", true).Hidden();
    b.Toggle("colorist.showVector", L"Vectorscope", L"Вектороскоп", true).Hidden();
    b.Toggle("colorist.showHistogram", L"Histogram", L"Гистограмма", true).Hidden();
    b.Toggle("colorist.showInfo", L"Frame numbers", L"Числа кадра", true).Hidden();
    b.Toggle("colorist.showCie", L"CIE chromaticity", L"Цветность CIE", false).Hidden();
    b.Pick("colorist.cieGamuts", L"Gamut triangles", L"Треугольники охвата",
           {{"all", L"Rec.709, P3 and Rec.2020", L"Rec.709, P3 и Rec.2020"}, {"video", L"The video's own", L"Только своего видео"}},
           "all")
        .Hidden();
    b.Pick("colorist.waveformMode", L"Waveform shows", L"Вейвформ показывает",
           {{"luma", L"Luma", L"Яркость (luma)"},
            {"color", L"Luma in the pixels' colours", L"Яркость в цветах пикселей"},
            {"rgb", L"RGB overlay", L"RGB наложением"}},
           "luma")
        .Hidden();
    b.Pick("colorist.paradeMode", L"Parade shows", L"Парад показывает",
           {{"rgb", L"R, G, B", L"R, G, B"}, {"ycc", L"Y, Cb, Cr", L"Y, Cb, Cr"}}, "rgb")
        .Hidden();
    b.Pick("colorist.vectorZoom", L"Vectorscope zoom", L"Увеличение вектороскопа",
           {{"1", L"1×", L"1×"}, {"2", L"2×", L"2×"}, {"4", L"4×", L"4×"}}, "1")
        .Hidden();
    b.Toggle("colorist.vectorColor", L"Colour trace", L"Цветной след", true).Hidden();
    b.Pick("colorist.histogramMode", L"Histogram shows", L"Гистограмма показывает",
           {{"luma", L"Luma", L"Яркость (luma)"}, {"rgb", L"RGB overlay", L"RGB наложением"},
            {"parade", L"R, G, B apart", L"R, G, B раздельно"}},
           "rgb")
        .Hidden();
    b.Toggle("colorist.histogramLog", L"Logarithmic height", L"Логарифмическая высота", false).Hidden();

    b.Sec("views", L"Picture checks", L"Проверка изображения");
    b.Pick("colorist.falseColor", L"False colour", L"Ложный цвет",
           {{"exposure", L"Exposure (as on cinema cameras)", L"Экспозиция (как на кинокамерах)"},
            {"spectrum", L"Every 10 % a colour", L"Свой цвет на каждые 10 %"}},
           "exposure")
        .Desc(L"Exposure marks the levels that matter in colour: purple and blue at black, green on middle grey "
              L"(38–42 %), pink on light skin (52–56 %), yellow and red where white clips; the rest stays grey. "
              L"Every 10 % gives each tenth of the range a colour of its own.",
              L"«Экспозиция» отмечает важные уровни: фиолетовый и синий — у чёрного, зелёный — средний серый "
              L"(38–42 %), розовый — светлая кожа (52–56 %), жёлтый и красный — где белое обрезается; остальное "
              L"остаётся серым. «Свой цвет на каждые 10 %» красит каждую десятую часть диапазона.")
        .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
    b.Slider("colorist.zebraHigh", L"Zebras from", L"Зебра от", 50, 100, 1, 95)
        .Unit(L"%", L"%")
        .Desc(L"Diagonal stripes over every part of the picture at or above this luma.",
              L"Диагональные полосы поверх всех участков с яркостью от этого значения.")
        .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
    b.Slider("colorist.zebraLow", L"Second zebra at", L"Вторая зебра на", 0, 100, 1, 0)
        .Unit(L"%", L"%")
        .Desc(L"Light stripes the other way within ±5 % of this luma, e.g. 70 % for skin. 0 turns them off.",
              L"Светлые полосы в другую сторону в пределах ±5 % от этой яркости, например 70 % для кожи. 0 — "
              L"выключено.")
        .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
    b.Slider("colorist.clipHigh", L"Clipping: highlights from", L"Клиппинг: света от", 90, 100, 0.5, 99)
        .Unit(L"%", L"%")
        .Desc(L"The Clipping view paints the channels at or above this level in their own colour (white: all three).",
              L"Вид «Клиппинг» красит каналы на этом уровне и выше в их цвет (белым — все три).")
        .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
    b.Slider("colorist.clipLow", L"Clipping: shadows up to", L"Клиппинг: тени до", 0, 10, 0.5, 1)
        .Unit(L"%", L"%")
        .Desc(L"Shadows at or below this level show in blue: bright where all channels are crushed.",
              L"Тени на этом уровне и ниже показываются синим: ярким — там, где обрезаны все каналы.")
        .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");

    b.Sec("guides", L"Frame guides", L"Разметка кадра");
    b.Toggle("colorist.guideSafe", L"Safe areas", L"Безопасные зоны", true)
        .Desc(L"Action safe (93 %) and title safe (90 %) of the frame.",
              L"Зона действия (93 %) и зона титров (90 %) кадра.");
    b.Toggle("colorist.guideThirds", L"Rule of thirds", L"Правило третей", true);
    b.Toggle("colorist.guideCenter", L"Centre mark", L"Метка центра", true);
    b.Pick("colorist.guideAspect", L"Frame lines", L"Линии кадрирования",
           {{"off", L"None", L"Нет"},
            {"2.39", L"2.39:1 (scope)", L"2,39:1 (широкоэкранный)"},
            {"2.0", L"2:1", L"2:1"},
            {"1.85", L"1.85:1 (flat)", L"1,85:1"},
            {"1.78", L"16:9", L"16:9"},
            {"1.33", L"4:3", L"4:3"},
            {"1.0", L"1:1 (square)", L"1:1 (квадрат)"},
            {"0.8", L"4:5 (portrait)", L"4:5 (вертикальный)"},
            {"0.5625", L"9:16 (vertical video)", L"9:16 (вертикальное видео)"}},
           "off")
        .Desc(L"Shows how the picture fits another aspect ratio: lines at its edges, the rest shaded.",
              L"Показывает, как картинка ляжет в другое соотношение сторон: линии по краям, остальное затемнено.");
    b.Slider("colorist.guideShade", L"Shade outside the frame lines", L"Затемнение за линиями кадрирования", 0, 90, 5, 60)
        .Unit(L"%", L"%")
        .When("colorist.guideAspect", "off", true);

    // The grade: edited in the Color grading window (app/player/GradeView.cpp), applied by
    // res/shaders/moonbow-grade.glsl; the LUT by mpv itself.
    b.Sec("grade", L"Color grading", L"Цветокоррекция");
    b.Toggle("colorist.gradeWindow", L"Color grading window", L"Окно цветокоррекции", false)
        .Desc(L"Colour wheels (lift, gamma, gain, offset), contrast with its pivot, saturation, hue, temperature and "
              L"tint, curves for luma and each channel, a LUT, before and after, and the grade saved as a .cube LUT. "
              L"The grade applies to every video until you reset or turn it off.",
              L"Цветовые круги (lift, gamma, gain, offset), контраст с точкой опоры, насыщенность, тон, температура "
              L"и оттенок, кривые яркости и каждого канала, LUT, сравнение «до и после» и сохранение коррекции в "
              L"LUT .cube. Коррекция действует на все видео, пока вы её не сбросите или не выключите.")
        .Basic("colorist", L"Wheels, curves and LUTs, as on a grading suite's colour page.",
               L"Круги, кривые и LUT, как на странице цвета в программе цветокоррекции.")
        .When("colorist.enabled", "true");
    b.Toggle("colorist.gradeOn", L"Apply the grade", L"Применять цветокоррекцию", true)
        .Desc(L"Off shows every video as it is, with the grade kept for later.",
              L"Выключено — видео показываются как есть, а коррекция сохраняется на потом.")
        .When("colorist.enabled", "true")
        .MpvBuild("glsl-shaders", BuildGlslShaders, "")
        .MpvBuild("glsl-shader-opts", BuildShaderOpts, "")
        .MpvBuild("lut", BuildLut, "")
        .MpvBuild("lut-type", BuildLutType, "auto");
    b.Path("colorist.lut", L"LUT", L"Таблица LUT", PathKind::File)
        .Desc(L"A .cube 3D LUT applied before the grade, e.g. to turn camera log into Rec.709.",
              L"3D LUT .cube, применяется перед коррекцией, например чтобы перевести лог камеры в Rec.709.")
        .When("colorist.enabled", "true")
        .MpvBuild("lut", BuildLut, "")
        .MpvBuild("lut-type", BuildLutType, "auto");
    b.Pick("colorist.lutType", L"LUT input", L"Вход LUT",
           {{"auto", L"Automatic", L"Автоматически"},
            {"normalized", L"Picture as shown (R'G'B')", L"Картинка как видна (R'G'B')"},
            {"native", L"The file's own values", L"Исходные значения файла"},
            {"conversion", L"Full colour conversion", L"Полное преобразование цвета"}},
           "auto")
        .Desc(L"What the LUT is given. Automatic suits LUTs made for video; a full conversion LUT replaces mpv's own "
              L"colour handling.",
              L"Что получает LUT. «Автоматически» подходит LUT для видео; LUT полного преобразования заменяет "
              L"собственную обработку цвета mpv.")
        .When("colorist.lut", "", true)
        .MpvBuild("lut-type", BuildLutType, "auto");
    {
        // The grade's values, set from the window (app/player/GradeView, read by GradeOf); each change
        // goes to the shader's options at once.
        b.Text("colorist.gradeLift", L"Lift", L"Подъём (Lift)")
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Text("colorist.gradeGamma", L"Gamma", L"Гамма (Gamma)")
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Text("colorist.gradeGain", L"Gain", L"Усиление (Gain)")
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Text("colorist.gradeOffset", L"Offset", L"Смещение (Offset)")
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Slider("colorist.gradeContrast", L"Contrast", L"Контраст", 0, 4, 0.001, 1)
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Slider("colorist.gradePivot", L"Pivot", L"Точка опоры", 0, 1, 0.001, 0.435)
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Slider("colorist.gradeSaturation", L"Saturation", L"Насыщенность", 0, 2, 0.001, 1)
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Slider("colorist.gradeHue", L"Hue", L"Тон", -180, 180, 0.1, 0)
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Slider("colorist.gradeTemperature", L"Temperature", L"Температура", -100, 100, 0.1, 0)
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Slider("colorist.gradeTint", L"Tint", L"Оттенок", -100, 100, 0.1, 0)
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Text("colorist.gradeCurveY", L"Luma curve", L"Кривая яркости")
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Text("colorist.gradeCurveR", L"Red curve", L"Кривая красного")
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Text("colorist.gradeCurveG", L"Green curve", L"Кривая зелёного")
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
        b.Text("colorist.gradeCurveB", L"Blue curve", L"Кривая синего")
            .Hidden()
            .MpvBuild("glsl-shaders", BuildGlslShaders, "")
            .MpvBuild("glsl-shader-opts", BuildShaderOpts, "");
    }

    b.Sec("picker", L"Colour picker", L"Пипетка");
    b.Pick("colorist.pickerSize", L"Sample", L"Образец",
           {{"1", L"1 pixel", L"1 пиксель"}, {"3", L"3 × 3 average", L"Среднее 3 × 3"}, {"9", L"9 × 9 average", L"Среднее 9 × 9"}},
           "3")
        .Desc(L"The picker reads one pixel or the average around it; an average is steadier on grain and noise. "
              L"Click the video to copy the values.",
              L"Пипетка читает один пиксель или среднее вокруг него; среднее устойчивее к зерну и шуму. Щелчок по "
              L"видео копирует значения.");

    // ===== Audio =====
    b.Cat("audio", "media", "audio", L"Audio", L"Аудио");

    b.Sec("output", L"Output", L"Вывод");
    b.Toggle("audio.enabled", L"Enable audio", L"Включить звук", true)
        .Desc(L"Turn off to play video without sound.", L"Выключите, чтобы смотреть видео без звука.")
        .MpvBuild("aid", BuildAid, "auto");
    b.Pick("audio.device", L"Output device", L"Устройство вывода", {{"auto", L"System default", L"Системное по умолчанию"}},
           "auto")
        .Dynamic()
        .Desc(L"Speakers or headphones to play through. System default follows the Windows setting.",
              L"Колонки или наушники для воспроизведения. «Системное» следует настройке Windows.")
        .Mpv("audio-device")
        .Basic("audio", L"Speakers or headphones.",
               L"Колонки или наушники.");
    b.Pick("audio.channels", L"Speaker setup", L"Конфигурация колонок",
           {{"auto", L"Automatic", L"Автоматически", "auto-safe"},
            {"stereo", L"Stereo", L"Стерео", "stereo"},
            {"5.1", L"5.1 surround", L"Объёмный 5.1", "5.1"},
            {"7.1", L"7.1 surround", L"Объёмный 7.1", "7.1"},
            {"mono", L"Mono", L"Моно", "mono"}},
           "auto")
        .Desc(L"Number of speakers. Automatic matches the output device; other values downmix or upmix.",
              L"Количество колонок. «Автоматически» — как у устройства, иначе звук сводится или расширяется.")
        .Mpv("audio-channels");
    b.inferred = true;
    b.Toggle("audio.exclusive", L"Exclusive mode", L"Монопольный режим", false)
        .Desc(L"Use the output device for Moonbow alone (WASAPI exclusive): no Windows mixer, the file's own sample "
              L"rate. Other apps are silent while Moonbow plays.",
              L"Занимать устройство вывода только для Moonbow (монопольный WASAPI): без микшера Windows, с частотой "
              L"самого файла. Другие приложения в это время не слышны.")
        .MpvBool("audio-exclusive")
        .MpvBuild("gapless-audio", BuildGapless, "weak");
    b.Toggle("audio.gapless", L"Gapless playback", L"Воспроизведение без пауз", true)
        .Desc(L"Keep the sound device open between files, so the next song starts without a pause or a click.",
              L"Не закрывать звуковое устройство между файлами, чтобы следующая песня начиналась без паузы и щелчка.")
        .MpvBuild("gapless-audio", BuildGapless, "weak")
        .MpvBool("prefetch-playlist");  // opens the next queued file before this one ends
    b.Toggle("audio.crossfade", L"Crossfade between songs", L"Плавный переход между песнями", false)
        .Desc(L"Fade each song into the next one, so they overlap for a few seconds. Videos never fade; exclusive "
              L"mode and passthrough turn it off.",
              L"Каждая песня плавно перетекает в следующую, и несколько секунд они звучат вместе. На видео не "
              L"действует; монопольный режим и передача на ресивер его отключают.")
        .MpvBuild("user-data/moonbow/crossfade", BuildCrossfade, "0")
        .Basic("swap", L"Songs blend smoothly into each other.",
               L"Песни плавно перетекают одна в другую.");
    b.Slider("audio.crossfadeSeconds", L"Crossfade length", L"Длительность перехода", 1, 12, 1, 5)
        .Unit(L"s", L"с")
        .Desc(L"How long the two songs overlap. A short song gets at most half of its length.",
              L"Сколько секунд песни звучат вместе. Короткой песне достаётся не больше половины её длины.")
        .When("audio.crossfade", "true")
        .MpvBuild("user-data/moonbow/crossfade", BuildCrossfade, "0");
    b.Toggle("audio.crossfadeAlbums", L"Only between different albums", L"Только между разными альбомами", true)
        .Desc(L"Songs of one album keep playing gaplessly, as the album was made; the fade happens where the album "
              L"changes. Without album tags, songs in one folder count as one album.",
              L"Песни одного альбома идут без пауз, как задумано в альбоме, а переход звучит там, где альбом "
              L"меняется. Если тегов альбома нет, альбомом считается папка.")
        .When("audio.crossfade", "true")
        .MpvBool("user-data/moonbow/crossfade-albums");
    b.Toggle("audio.passthrough", L"Send surround sound to the receiver", L"Передавать объёмный звук на ресивер", false)
        .Desc(L"Pass Dolby and DTS tracks undecoded over HDMI or S/PDIF and let the receiver decode them. Volume, the "
              L"equalizer and effects do not apply to these tracks.",
              L"Передавать дорожки Dolby и DTS по HDMI или S/PDIF без декодирования, их декодирует ресивер. "
              L"Громкость, эквалайзер и эффекты к таким дорожкам не применяются.")
        .MpvBuild("audio-spdif", BuildSpdif, "")
        .MpvBuild("gapless-audio", BuildGapless, "weak");
    for (auto [key, en, def] : {std::tuple{"audio.spdifAc3", L"Dolby Digital (AC3)", true},
                                std::tuple{"audio.spdifEac3", L"Dolby Digital Plus (E-AC3)", false},
                                std::tuple{"audio.spdifDts", L"DTS", true},
                                std::tuple{"audio.spdifDtsHd", L"DTS-HD", false},
                                std::tuple{"audio.spdifTrueHd", L"Dolby TrueHD", false}}) {
        b.Toggle(key, en, en, def)
            .Desc(L"Turn on only the formats your receiver decodes; S/PDIF carries AC3 and DTS only.",
                  L"Включайте только форматы, которые декодирует ресивер; по S/PDIF передаются только AC3 и DTS.")
            .When("audio.passthrough", "true")
            .MpvBuild("audio-spdif", BuildSpdif, "");
    }
    b.inferred = false;

    b.Sec("volume", L"Volume", L"Громкость");
    b.Slider("audio.maxVolume", L"Maximum volume", L"Максимальная громкость", 100, 200, 25, 100)
        .Unit(L"%", L"%")
        .Desc(L"Allow the volume above 100% for quiet files. Loud parts may distort.",
              L"Разрешить громкость выше 100% для тихих файлов. Громкие места могут искажаться.")
        .Mpv("volume-max");
    b.Pick("audio.startupVolumeMode", L"Startup volume", L"Громкость при запуске",
           {{"remember", L"Remember last volume", L"Запоминать последнюю"},
            {"fixed", L"Always starts at:", L"Всегда начинать с:"}},
           "remember")
        .Group("startupVolume")
        .Desc(L"Volume to use when Moonbow starts.", L"С какой громкостью запускается Moonbow.")
        .MpvBuild("volume", BuildStartupVolume)
        .Startup();
    b.Number("audio.startupVolume", L"Always starts at:", L"Всегда начинать с:", 0, 200, 1, 100)
        .Unit(L"%", L"%")
        .Group("startupVolume")
        .When("audio.startupVolumeMode", "fixed")
        .MpvBuild("volume", BuildStartupVolume)
        .Startup();
    b.Number("audio.lastVolume", L"Last volume", L"Последняя громкость", 0, 200, 1, 100)
        .Hidden()
        .MpvBuild("volume", BuildStartupVolume)
        .Startup();
    b.Number("audio.volumeStep", L"Volume step", L"Шаг громкости", 1, 25, 1, 5)
        .Unit(L"%", L"%")
        .Desc(L"How much the wheel and the arrow keys change the volume.",
              L"На сколько меняют громкость колесо мыши и стрелки.");
    b.Toggle("audio.volumeKeys", L"Volume keys control Moonbow", L"Клавиши громкости управляют Moonbow", false)
        .Desc(L"While Moonbow is active, the keyboard's volume keys change its volume instead of the Windows volume.",
              L"Пока Moonbow активен, клавиши громкости на клавиатуре меняют его громкость, а не громкость Windows.");

    b.Sec("loudness", L"Loudness", L"Выравнивание громкости");
    b.Toggle("audio.normalize", L"Normalize loudness", L"Выравнивать громкость", false)
        .Desc(L"Keep quiet and loud files at a similar level. Works together with the equalizer.",
              L"Держать тихие и громкие файлы на одном уровне. Работает вместе с эквалайзером.")
        .MpvBuild("af", BuildAf)
        .Basic("close_value-medium", L"Quiet and loud songs play equally loud.",
               L"Тихие и громкие песни звучат одинаково громко.");
    b.Pick("audio.normalizeMode", L"Normalization", L"Способ выравнивания",  // a list: the term needs the width
          {{"ebu", L"Standard (EBU R128)", L"Стандартный (EBU R128)"}, {"dynamic", L"Dynamic", L"Динамический"}}, "ebu")
        .Inferred()
        .Desc(L"Standard brings every file to one target loudness (EBU R128, as in broadcasting). Dynamic also "
              L"lifts quiet passages within a file, like dialogue between loud scenes.",
              L"Стандартный приводит каждый файл к одной целевой громкости (EBU R128, как на телевидении). "
              L"Динамический ещё и поднимает тихие места внутри файла, например диалоги между громкими сценами.")
        .When("audio.normalize", "true")
        .MpvBuild("af", BuildAf);
    b.Number("audio.targetLevel", L"Target level", L"Целевой уровень", -40, -5, 1, -23)
        .Unit(L"LUFS", L"LUFS")
        .Desc(L"Loudness to aim for in the Standard way. -23 is the broadcast standard, -16 is louder.",
              L"К какой громкости стремиться в стандартном способе. -23 — телевизионный стандарт, -16 — громче.")
        .When("audio.normalize", "true")
        .MpvBuild("af", BuildAf);
    b.Toggle("audio.nightMode", L"Night mode", L"Ночной режим", false)
        .Desc(L"Make explosions quieter and dialogue louder, so you can watch at low volume.",
              L"Делает взрывы тише, а диалоги громче, чтобы можно было смотреть на малой громкости.")
        .MpvBuild("af", BuildAf)
        .Basic("close_value-low", L"Tames explosions and lifts quiet voices. Handy at night.",
               L"Приглушает взрывы и делает тихие голоса громче. Удобно ночью.");
    b.Toggle("audio.dialogueBoost", L"Dialogue boost", L"Усиление речи", false)
        .Desc(L"Lift vocal frequencies so speech stands out over music and effects.",
              L"Поднимает частоты голоса, чтобы речь лучше читалась поверх музыки и эффектов.")
        .MpvBuild("af", BuildAf)
        .Basic("audio", L"Lifts voices over music and effects.", L"Выделяет речь поверх музыки и эффектов.");
    b.Pick("audio.replayGain", L"Replay gain", L"Replay Gain",
           {{"off", L"Off", L"Выкл.", "no"}, {"track", L"Track", L"По треку", "track"}, {"album", L"Album", L"По альбому", "album"}},
           "off")
        .Desc(L"Use loudness tags stored in music files. Album keeps the volume steps between songs of an album.",
              L"Использовать теги громкости из музыкальных файлов. «По альбому» сохраняет разницу между песнями альбома.")
        .Mpv("replaygain");
    b.Number("audio.replayGainPreamp", L"Replay gain preamp", L"Предусиление Replay Gain", -15, 15, 0.1, 0)
        .Unit(L"dB", L"дБ")
        .Desc(L"Extra gain added on top of replay gain.", L"Дополнительное усиление поверх Replay Gain.")
        .When("audio.replayGain", "off", true)
        .Mpv("replaygain-preamp");
    // Shown only while both are on: loudnorm re-levels what replay gain just set.
    b.Info("audio.loudnessConflict", L"Loudness normalization re-levels the sound after Replay Gain, so Replay Gain "
                                     L"has no audible effect. Keep one of them on.",
           L"Выравнивание громкости заново меняет уровень после Replay Gain, и Replay Gain перестаёт влиять на звук. "
           L"Оставьте что-то одно.",
           "loudness-conflict")
        .Inferred();
    b.Toggle("audio.loudnessAutoGain", L"Apply scanned EBU R128 loudness",
             L"Применять измеренную громкость EBU R128", false)
        .Desc(L"Applies the non-destructive integrated LUFS loudness stored per file toward your target level.",
              L"Применяет сохранённую для файла громкость EBU R128 (LUFS), выравнивая её к целевому уровню без изменения файла.")
        .MpvBuild("af", BuildAf);
    b.Slider("audio.loudnessTarget", L"Target EBU R128 loudness", L"Целевая громкость EBU R128", -24, -10, 1, -16)
        .Unit(L"LUFS", L"LUFS")
        .Desc(L"Target integrated loudness level when EBU R128 auto-gain is enabled.",
              L"Целевой уровень интегральной громкости при включённом выравнивании EBU R128.")
        .When("audio.loudnessAutoGain", "true")
        .MpvBuild("af", BuildAf);
    b.Pick("audio.loudnessFor", L"Loudness for", L"Громкость по",
           {{"track", L"Track", L"Треку"}, {"album", L"Album", L"Альбому"}}, "track")
        .Desc(L"Track brings every song to the target level. Album keeps the differences between the songs of an "
              L"album: they get one gain, taken from the whole album once every song of it is measured. The album's "
              L"loudness is estimated as the mean of its songs' loudness by energy, weighted by their length.",
              L"«Трек» приводит каждую песню к целевому уровню. «Альбом» сохраняет разницу между песнями альбома: у них "
              L"одно усиление, которое берётся по всему альбому, когда измерены все его песни. Громкость альбома "
              L"оценивается как среднее по энергии громкости его песен с учётом их длины.")
        .When("audio.loudnessAutoGain", "true")
        .MpvBuild("af", BuildAf);
    // app/LoudnessScan.h: the row has a status line and the Measure / Stop button.
    b.parts = {"general.partMusic"};
    b.Info("audio.loudnessScan", L"Measure loudness of the music library", L"Измерить громкость медиатеки", "loudness-scan")
        .Desc(L"Reads every song of the library once and keeps its loudness, so “Apply scanned EBU R128 loudness” "
              L"works for all of them, not only for songs you scanned by hand. It runs in the background, waits "
              L"while a video plays, and never changes the files.",
              L"Читает каждую песню медиатеки один раз и запоминает её громкость, чтобы «Применять измеренную "
              L"громкость EBU R128» работало для всех песен, а не только для тех, что вы измерили вручную. "
              L"Работает в фоне, ждёт, пока идёт видео, и не меняет файлы.");
    b.Toggle("audio.loudnessScanNew", L"Measure new songs automatically", L"Измерять новые песни автоматически", false)
        .Desc(L"After each library scan, the songs that have no loudness yet are measured in the background, as the "
              L"button above does.",
              L"После каждого сканирования медиатеки песни без измеренной громкости измеряются в фоне, как по кнопке "
              L"выше.");
    b.parts.clear();

    b.Sec("effects", L"Effects", L"Эффекты");
    b.Toggle("audio.eq", L"Equalizer", L"Эквалайзер", false)
        .Desc(L"Adjust the sound with a 10-band equalizer.", L"Настройка звука 10-полосным эквалайзером.")
        .MpvBuild("af", BuildAf)
        .Basic("playback-settings", L"Add bass or treble.",
               L"Добавить басов или высоких частот.");
    {
        std::vector<Choice> presets = {{"none", L"None", L"Нет"}};
        const std::tuple<const char*, const wchar_t*, const wchar_t*, const char*> kPresetNames[] = {
            {"flat", L"Flat", L"Ровный", ""},
            {"classical", L"Classical", L"Классика", "eq_eq-classical"},
            {"club", L"Club", L"Клуб", "eq_eq-club"},
            {"dance", L"Dance", L"Танцевальный", "eq_eq-dance"},
            {"fullbass", L"Full bass", L"Мощный бас", "eq_eq-full-bass"},
            {"fullbasstreble", L"Full bass & treble", L"Бас и высокие", "eq_eq-full-bass-and-treble"},
            {"fulltreble", L"Full treble", L"Высокие частоты", "eq_eq-full-treble"},
            {"headphones", L"Headphones", L"Наушники", "eq_eq-headphones"},
            {"largehall", L"Large hall", L"Большой зал", "eq_eq-large-hall"},
            {"live", L"Live", L"Концерт", "eq_eq-live"},
            {"party", L"Party", L"Вечеринка", "eq_eq-party"},
            {"pop", L"Pop", L"Поп", "eq_eq-pop"},
            {"reggae", L"Reggae", L"Регги", "eq_eq-reggae"},
            {"rock", L"Rock", L"Рок", "eq_eq-rock"},
            {"ska", L"Ska", L"Ска", "eq_eq-ska"},
            {"soft", L"Soft", L"Мягкий", "eq_eq-soft"},
            {"softrock", L"Soft rock", L"Софт-рок", "eq_eq-soft-rock"},
            {"techno", L"Techno", L"Техно", "eq_eq-techno"},
        };
        for (auto& [id, en, ru, icon] : kPresetNames) presets.push_back({id, en, ru, "", icon});
        b.Pick("audio.eqPreset", L"Equalizer preset", L"Предустановка эквалайзера", std::move(presets), "none")
            .Desc(L"Load band values from a preset. Moving any band afterwards keeps your changes.",
                  L"Загрузить значения полос из предустановки. Дальше полосы можно двигать вручную.")
            .When("audio.eq", "true")
        .Basic("genre", L"Ready-made settings for a music style.",
               L"Готовые настройки под стиль музыки.");
    }
    b.Slider(kEqPreampKey, L"Preamp", L"Предусиление", -20, 20, 0.1, 0)
        .Unit(L"dB", L"дБ")
        .Group("equalizer")
        .When("audio.eq", "true")
        .MpvBuild("af", BuildAf);
    {
        const wchar_t* kBandEn[kEqBands] = {L"60 Hz", L"170 Hz", L"310 Hz", L"600 Hz", L"1 kHz",
                                            L"3 kHz", L"6 kHz",  L"12 kHz", L"14 kHz", L"16 kHz"};
        const wchar_t* kBandRu[kEqBands] = {L"60 Гц", L"170 Гц", L"310 Гц", L"600 Гц", L"1 кГц",
                                            L"3 кГц", L"6 кГц",  L"12 кГц", L"14 кГц", L"16 кГц"};
        for (int i = 0; i < kEqBands; ++i) {
            b.Slider(kEqBandKeys[i], kBandEn[i], kBandRu[i], -20, 20, 0.1, 0)
                .Unit(L"dB", L"дБ")
                .Group("equalizer")
                .When("audio.eq", "true")
                .MpvBuild("af", BuildAf);
        }
    }
    b.Toggle("audio.eqTwoPass", L"Two-pass", L"Двойной проход", false)
        .Desc(L"Apply the equalizer twice for a stronger effect.", L"Применять эквалайзер дважды для более сильного эффекта.")
        .When("audio.eq", "true")
        .MpvBuild("af", BuildAf);
    b.Toggle("audio.spatial", L"Spatial audio", L"Объёмный звук", false)
        .Desc(L"Make stereo sound wider and more natural, especially on headphones.",
              L"Делает стереозвук шире и естественнее, особенно в наушниках.")
        .MpvBuild("af", BuildAf);
    b.Pick("audio.spatialMode", L"Spatial audio mode", L"Режим объёмного звука",
           {{"headphones", L"Headphone virtualization", L"Виртуализация для наушников"},
            {"room", L"Room simulation", L"Эффект помещения"}},
           "headphones")
        .Desc(L"Headphone virtualization mixes channels like speakers do; room simulation adds reflections.",
              L"Виртуализация смешивает каналы, как это происходит с колонками; эффект помещения добавляет отражения.")
        .When("audio.spatial", "true")
        .MpvBuild("af", BuildAf);
    b.Toggle("audio.stereoWiden", L"Stereo widening", L"Расширение стереобазы", false)
        .Desc(L"Push the stereo image beyond the speakers.", L"Раздвигает стереопанораму шире колонок.")
        .MpvBuild("af", BuildAf);

    // Effect details from components/Audio-Compressor, -Spatializer and -Stereo_Widener.
    b.advanced = true;
    b.inferred = true;
    struct Param {
        const char* key;
        const wchar_t *en, *ru;
        double mn, mx, step, def;
        const wchar_t *unit, *unitRu;
    };
    const Param kCompressor[] = {
        {"audio.compRmsPeak", L"RMS / Peak", L"RMS / пик", 0, 1, 0.1, 0.2, L"", L""},
        {"audio.compAttack", L"Attack", L"Атака", 1.5, 400, 0.5, 25, L"ms", L"мс"},
        {"audio.compRelease", L"Release", L"Восстановление", 2, 800, 1, 100, L"ms", L"мс"},
        {"audio.compThreshold", L"Threshold", L"Порог", -30, 0, 0.5, -11, L"dB", L"дБ"},
        {"audio.compRatio", L"Ratio", L"Степень сжатия", 1, 20, 0.5, 4, L": 1", L": 1"},
        {"audio.compKnee", L"Knee radius", L"Радиус колена", 1, 10, 0.5, 5, L"dB", L"дБ"},
        {"audio.compMakeup", L"Makeup gain", L"Компенсация усиления", 0, 24, 0.5, 7, L"dB", L"дБ"},
    };
    for (const Param& p : kCompressor)
        b.Slider(p.key, p.en, p.ru, p.mn, p.mx, p.step, p.def)
            .Unit(p.unit, p.unitRu)
            .Group("compressor")
            .When("audio.nightMode", "true")
            .MpvBuild("af", BuildAf);
    const Param kSpatializer[] = {
        {"audio.spatialSize", L"Size", L"Размер", 0, 10, 0.1, 8, L"", L""},
        {"audio.spatialWidth", L"Width", L"Ширина", 0, 10, 0.1, 10, L"", L""},
        {"audio.spatialWet", L"Wet", L"Обработанный", 0, 10, 0.1, 4, L"", L""},
        {"audio.spatialDry", L"Dry", L"Исходный", 0, 10, 0.1, 5, L"", L""},
        {"audio.spatialDamp", L"Damp", L"Затухание", 0, 10, 0.1, 5, L"", L""},
    };
    for (const Param& p : kSpatializer)
        b.Slider(p.key, p.en, p.ru, p.mn, p.mx, p.step, p.def)
            .Group("spatializer")
            .When("audio.spatialMode", "room")
            .MpvBuild("af", BuildAf);
    const Param kWidener[] = {
        {"audio.widenDelay", L"Delay time", L"Задержка", 1, 100, 0.5, 20, L"ms", L"мс"},
        {"audio.widenFeedback", L"Feedback gain", L"Обратная связь", 0, 0.9, 0.05, 0.3, L"", L""},
        {"audio.widenCrossfeed", L"Crossfeed", L"Перекрёстное смешивание", 0, 0.8, 0.05, 0.3, L"", L""},
        {"audio.widenDryMix", L"Dry mix", L"Доля исходного звука", 0, 1, 0.05, 0.8, L"", L""},
    };
    for (const Param& p : kWidener)
        b.Slider(p.key, p.en, p.ru, p.mn, p.mx, p.step, p.def)
            .Unit(p.unit, p.unitRu)
            .Group("stereoWidener")
            .When("audio.stereoWiden", "true")
            .MpvBuild("af", BuildAf);
    b.advanced = false;
    ItemRef viz = b.Pick("audio.visualizer", L"Visualization", L"Визуализация",
           {{"disabled", L"Disabled", L"Отключена", "", "close"},
            {"spectrometer", L"Spectrometer", L"Спектрометр", "", "spectometer_twotone"},
            {"scope", L"Scope", L"Осциллограф", "", "scope_twotone"},
            {"spectrum", L"Spectrum", L"Спектр", "", "spectrum_twotone"},
            {"waveform", L"Waveform", L"Волна", "", "waveform_twotone"},
            {"vu", L"VU meters", L"Стрелочные VU-индикаторы", "", "vu_twotone"}},
           "disabled")
        .Desc(L"Animation in place of the cover while music plays (components/Audio_Visualizer). It listens to "
              L"Moonbow's own sound only, never to other apps.",
              L"Анимация вместо обложки, пока играет музыка. Слушает только звук самого Moonbow, а не других "
              L"приложений.")
        .Basic("spectrum_twotone", L"Animation to the music in place of the cover.",
               L"Анимация под музыку вместо обложки.");
    if (!audio::ProcessLoopbackSupported()) {
        // Process loopback needs Windows 10 2004: without it the visualizer stays off.
        viz.Hidden();
        b.Info("audio.visualizerUnsupported", L"Visualization needs Windows 10 version 2004 or later",
               L"Для визуализации нужна Windows 10 версии 2004 или новее", "hint")
            .Desc(L"Moonbow listens to its own sound through a Windows feature that older versions don't have.",
                  L"Moonbow слушает свой звук через функцию Windows, которой нет в более старых версиях.");
    }
    // Read by the music view; the spectrometer is drawn around the cover, so it always takes its place.
    ItemRef vizLayout = b.Pick("audio.visualizerLayout", L"Visualization layout", L"Где показывать визуализацию",
           {{"replace", L"Instead of the cover", L"Вместо обложки"},
            {"wings", L"On both sides of the cover", L"По бокам обложки"},
            {"side", L"Left of the cover", L"Слева от обложки"},
            {"below", L"Below the cover and title", L"Под обложкой и названием"}},
           "replace")
        .Desc(L"Where the animation goes in the music view. Except for \"Instead of the cover\", the cover stays "
              L"on screen. The spectrometer always takes the cover's place.",
              L"Где анимация стоит на экране музыки. Во всех вариантах, кроме «Вместо обложки», обложка остаётся "
              L"на экране. Спектрометр всегда заменяет обложку.")
        .Basic("grid", L"Next to the cover or instead of it.", L"Рядом с обложкой или вместо неё.")
        .When("audio.visualizer", "disabled", true);
    if (!audio::ProcessLoopbackSupported()) vizLayout.Hidden();
    // Read by the music view's VU meters (audio::VuTarget): the sine level that reads 0 VU. Until
    // the AES17 fix the same needles took 3 dB less: "-4" now is the old "-7", "-7" the old "-10".
    ItemRef vuRef = b.Pick("audio.vuReference", L"VU meter calibration", L"Калибровка VU-индикаторов",
           {{"-20", L"0 VU = −20 dBFS (SMPTE)", L"0 VU = −20 dBFS (SMPTE)"},
            {"-18", L"0 VU = −18 dBFS (EBU)", L"0 VU = −18 dBFS (EBU)"},
            {"-14", L"0 VU = −14 dBFS", L"0 VU = −14 dBFS"},
            {"-10", L"0 VU = −10 dBFS", L"0 VU = −10 dBFS"},
            {"-7", L"0 VU = −7 dBFS", L"0 VU = −7 dBFS"},
            {"-4", L"0 VU = −4 dBFS", L"0 VU = −4 dBFS"},
            {"-1", L"0 VU = −1 dBFS (loud modern masters)", L"0 VU = −1 dBFS (громкие современные записи)"}},
           "-1")
        .Desc(L"The level of a test tone (a sine) that puts the needles at 0 VU, as on a studio meter. Studio "
              L"references (−18, −20) suit quiet recordings; with today's loud releases they keep the needles in "
              L"the red.",
              L"Уровень тестового тона (синусоиды), при котором стрелки стоят на 0 VU, как на студийном индикаторе. "
              L"Студийные значения (−18, −20) подходят для тихих записей; на громких современных релизах стрелки с "
              L"ними не выходят из красной зоны.")
        .When("audio.visualizer", "vu");
    if (!audio::ProcessLoopbackSupported()) vuRef.Hidden();
    b.Toggle("audio.pitchCorrection", L"Keep pitch when changing speed", L"Сохранять тон при смене скорости", true)
        .MpvBool("audio-pitch-correction");

    // Read by the music view (app/player/MusicView.cpp); "auto" keeps what the style says.
    b.Sec("lyrics", L"Lyrics", L"Тексты песен");
    b.Pick("audio.lyricsStyle", L"Lyrics style", L"Стиль текста",
           {{"moonbow", L"Moonbow", L"Moonbow"},
            {"spotify", L"Like Spotify", L"Как в Spotify"},
            {"apple", L"Like Apple Music", L"Как в Apple Music"},
            {"yandex", L"Like Yandex Music", L"Как в Яндекс Музыке"},
            {"karaoke", L"Karaoke", L"Караоке"}},
           "moonbow")
        .Desc(L"How synced lyrics follow the song next to the cover. The settings below change parts of the style.",
              L"Как синхронный текст идёт за песней рядом с обложкой. Настройки ниже меняют части стиля.");
    b.Text("audio.lyricsFont", L"Lyrics font", L"Шрифт текста")
        .Hint(L"As in the style", L"Как в стиле")
        .Desc(L"Any installed font, e.g. \"Segoe UI\" or \"Georgia\". Leave empty for the style's font.",
              L"Любой установленный шрифт, например «Segoe UI» или «Georgia». Если пусто — шрифт стиля.");
    b.Pick("audio.lyricsSize", L"Text size", L"Размер текста",
           {{"auto", L"As in the style", L"Как в стиле"},
            {"small", L"Small", L"Мелкий"},
            {"large", L"Large", L"Крупный"},
            {"huge", L"Huge", L"Огромный"}},
           "auto");
    b.Pick("audio.lyricsPosition", L"Sung line", L"Где поётся строка",
           {{"auto", L"As in the style", L"Как в стиле"},
            {"top", L"Near the top", L"Ближе к верху"},
            {"center", L"In the middle", L"Посередине"},
            {"bottom", L"Near the bottom", L"Ближе к низу"}},
           "auto");
    b.Pick("audio.lyricsLines", L"Other lines", L"Другие строки",
           {{"auto", L"As in the style", L"Как в стиле"},
            {"all", L"All lines", L"Все строки"},
            {"near", L"Two above and below", L"По две сверху и снизу"},
            {"next", L"Only the next line", L"Только следующая"},
            {"none", L"Only the sung line", L"Только текущая"}},
           "auto");
    b.Pick("audio.lyricsAlign", L"Alignment", L"Выравнивание",
           {{"auto", L"As in the style", L"Как в стиле"}, {"left", L"Left", L"По левому краю"},
            {"center", L"Center", L"По центру"}},
           "auto");
    b.Pick("audio.lyricsKaraoke", L"Fill the line as it is sung", L"Заливать строку по мере пения",
           {{"auto", L"As in the style", L"Как в стиле"}, {"on", L"On", L"Да"}, {"off", L"Off", L"Нет"}}, "auto")
        .Desc(L"Karaoke: the sung line lights up from left to right.",
              L"Караоке: текущая строка загорается слева направо.");
    b.Toggle("audio.lyricsOnly", L"Lyrics only, without the cover", L"Только текст, без обложки", false)
        .Desc(L"The lyrics take the whole view in larger letters, for karaoke on a TV.",
              L"Текст занимает весь экран крупными буквами, для караоке на телевизоре.");

    b.Sec("languages", L"Languages", L"Языки");
    b.Pick("audio.language", L"Preferred audio language", L"Предпочтительный язык звука", LanguageChoices(true),
           "app")
        .Desc(L"Pick the audio track in this language when a file has several.",
              L"Если в файле несколько дорожек, выбирать дорожку на этом языке.")
        .MpvBuild("alang", BuildAlang)
        .Basic("audio-tracks", L"Which track to pick in films with several dubs.",
               L"Какую дорожку выбирать в фильмах с несколькими озвучками.");
    b.Toggle("audio.autoLoadFiles", L"Load audio tracks found next to the video",
             L"Подключать звуковые дорожки рядом с видео", true)
        .Inferred()
        .Desc(L"Add audio files whose name starts like the video's, e.g. \"Movie.en.mka\" for \"Movie.mkv\", as "
              L"extra audio tracks.",
              L"Добавлять звуковые файлы, имя которых начинается как у видео, например «Фильм.ru.mka» для «Фильм.mkv», "
              L"как дополнительные дорожки.")
        .MpvBool("audio-file-auto", "fuzzy", "no");

    // ===== Subtitles =====
    b.Cat("subtitles", "media", "subtitles", L"Subtitles", L"Субтитры");

    b.Sec("tracks", L"Tracks and languages", L"Дорожки и языки");
    b.Toggle("subtitles.enabled", L"Enable subtitles", L"Показывать субтитры", true)
        .Desc(L"Show subtitles when a file has them. You can still turn them on from the player.",
              L"Показывать субтитры, если они есть. Их всегда можно включить в плеере.")
        .MpvBuild("sid", BuildSid, "auto")
        .Basic("subtitles", L"Show subtitles when a video has them.",
               L"Показывать субтитры, если они есть.");
    b.Pick("subtitles.language", L"Preferred language", L"Предпочтительный язык", LanguageChoices(false), "app")
        .Desc(L"Pick the subtitle track in this language when there are several.",
              L"Если субтитров несколько, выбирать дорожку на этом языке.")
        .MpvBuild("slang", BuildSlang)
        .Basic("subtitle", L"Which subtitle language to turn on.",
               L"На каком языке включать субтитры.");
    b.Pick("subtitles.encoding", L"Text encoding", L"Кодировка текста",
           {{"auto", L"Automatic", L"Автоматически", "auto"},
            {"utf-8", L"Unicode (UTF-8)", L"Юникод (UTF-8)", "utf-8"},
            {"cp1251", L"Cyrillic (Windows-1251)", L"Кириллица (Windows-1251)", "cp1251"},
            {"koi8-r", L"Cyrillic (KOI8-R)", L"Кириллица (KOI8-R)", "koi8-r"},
            {"cp866", L"Cyrillic (DOS 866)", L"Кириллица (DOS 866)", "cp866"},
            {"cp1252", L"Western (Windows-1252)", L"Западноевропейская (Windows-1252)", "cp1252"},
            {"cp1250", L"Central European (Windows-1250)", L"Центральноевропейская (Windows-1250)", "cp1250"},
            {"cp1253", L"Greek (Windows-1253)", L"Греческая (Windows-1253)", "cp1253"},
            {"cp1254", L"Turkish (Windows-1254)", L"Турецкая (Windows-1254)", "cp1254"},
            {"cp1256", L"Arabic (Windows-1256)", L"Арабская (Windows-1256)", "cp1256"},
            {"gbk", L"Chinese Simplified (GBK)", L"Китайская упрощённая (GBK)", "gbk"},
            {"big5", L"Chinese Traditional (Big5)", L"Китайская традиционная (Big5)", "big5"},
            {"shift_jis", L"Japanese (Shift JIS)", L"Японская (Shift JIS)", "shift_jis"},
            {"euc-kr", L"Korean (EUC-KR)", L"Корейская (EUC-KR)", "euc-kr"}},
           "auto")
        .Desc(L"Character set of text subtitle files. Change it if letters look garbled.",
              L"Кодировка текстовых файлов субтитров. Смените, если вместо букв «кракозябры».")
        .Mpv("sub-codepage");

    b.Sec("loading", L"Loading subtitles", L"Загрузка субтитров");
    b.Toggle("subtitles.autoLoad", L"Load subtitle files automatically", L"Подключать файлы субтитров автоматически", true)
        .Desc(L"Load .srt, .ass and other subtitle files found next to the video.",
              L"Подключать файлы .srt, .ass и другие, лежащие рядом с видео.")
        .MpvBuild("sub-auto", BuildSubAuto, "exact")
        .Basic("file", L"Pick up .srt files next to the video.",
               L"Подхватывать файлы .srt рядом с видео.");
    b.Pick("subtitles.matching", L"File name matching", L"Сопоставление имён",
           {{"exact", L"Exact title", L"Точное совпадение"},
            {"fuzzy", L"Title with extra characters", L"Название с дополнительными символами"},
            {"all", L"Any subtitle in the folder", L"Любые субтитры в папке"}},
           "fuzzy")
        .Desc(L"How closely a subtitle file name must match the video name, e.g. \"Movie.en.srt\" for \"Movie.mkv\".",
              L"Насколько имя файла субтитров должно совпадать с именем видео, например «Фильм.ru.srt» для «Фильм.mkv».")
        .When("subtitles.autoLoad", "true")
        .MpvBuild("sub-auto", BuildSubAuto, "exact");
    // app/dialogs/AddSubtitles.cpp, AutoDownloadSubtitles.
    b.Pick("subtitles.autoDownload", L"Download missing subtitles", L"Загружать недостающие субтитры",
           {{"off", L"Off", L"Выкл."},
            {"exact", L"Only ones made for this file", L"Только сделанные для этого файла"},
            {"best", L"Also the best match by name", L"Также лучшие по названию"}},
           "off")
        .Desc(L"When a video has no subtitles in your language, find them on OpenSubtitles, save them next to the "
              L"video and turn them on. Subtitles made for this exact file always fit; ones matched by name may be "
              L"for another release and run early or late. Each one counts toward the day's download limit. Turns on "
              L"subtitle search in Privacy.",
              L"Если у видео нет субтитров на вашем языке, найти их на OpenSubtitles, сохранить рядом с видео и "
              L"включить. Сделанные для этого самого файла подходят всегда; найденные по названию могут быть от "
              L"другого релиза и спешить или отставать. Каждая загрузка идёт в дневной лимит. Включает поиск "
              L"субтитров в разделе «Конфиденциальность».")
        .Basic("search", L"Subtitles in your language from OpenSubtitles, when a video has none.",
               L"Субтитры на вашем языке из OpenSubtitles, если у видео их нет.");
    b.inferred = true;
    b.advanced = true;
    b.Text("subtitles.searchPaths", L"Also look in subfolders", L"Искать также в папках", "subs;subtitles;Subs")
        .Desc(L"Folders next to the video that may hold its subtitles, separated by ';'.",
              L"Папки рядом с видео, где могут лежать субтитры, через «;».")
        .When("subtitles.autoLoad", "true")
        .Mpv("sub-file-paths");
    b.advanced = false;
    b.inferred = false;

    b.Sec("appearance", L"Appearance", L"Оформление");
    // A sample drawn with the style below, and the ready-made styles under it (app/player/SubStyle.cpp,
    // the first is the default of the rows below; settings/SettingsSubtitlePreview.cpp).
    b.Info("subtitles.preview", L"Subtitle example", L"Пример субтитров", "subtitle-preview")
        .Inferred()
        .Basic("", L"", L"");
    b.Text("subtitles.font", L"Font", L"Шрифт", "Segoe UI Semibold")
        .Hint(L"System, sans-serif", L"Системный, без засечек")
        .Desc(L"Font for text subtitles. Leave empty for the default sans-serif font.",
              L"Шрифт текстовых субтитров. Если пусто — стандартный шрифт без засечек.")
        .Mpv("sub-font")
        .Reset("sans-serif");
    b.Seg("subtitles.sizeMode", L"Size values", L"Размер",
          {{"relative", L"Relative", L"Относительный", "yes"}, {"pixels", L"Pixels", L"В пикселях", "no"}}, "relative")
        .Desc(L"Relative sizes follow the window; pixel sizes stay the same at any window size.",
              L"Относительный размер меняется вместе с окном, в пикселях — остаётся постоянным.")
        .Mpv("sub-scale-with-window");
    b.Pick("subtitles.size", L"Font size", L"Размер шрифта",
           {{"auto", L"Automatic", L"Автоматически", ""},
            {"smaller", L"Smaller", L"Мельче", "28"},
            {"small", L"Small", L"Мелкий", "33"},
            {"large", L"Large", L"Крупный", "46"},
            {"larger", L"Larger", L"Крупнее", "54"},
            {"huge", L"Huge", L"Огромный", "64"}},
           "auto")
        .Mpv("sub-font-size")
        .Reset("38")
        .Basic("subtitle-2", L"How big the text is.",
               L"Насколько крупный текст.");
    b.Toggle("subtitles.bold", L"Bold", L"Жирный", false).MpvBool("sub-bold");
    b.Color("subtitles.color", L"Text color", L"Цвет текста", "#FFFFFF").MpvBuild("sub-color", BuildSubColor);
    b.Slider("subtitles.opacity", L"Text opacity", L"Непрозрачность текста", 0, 100, 5, 100)
        .Unit(L"%", L"%")
        .MpvBuild("sub-color", BuildSubColor);
    b.Pick("subtitles.outline", L"Outline thickness", L"Толщина обводки",
           {{"none", L"None", L"Нет", "0"},
            {"thin", L"Thin", L"Тонкая", "1.5"},
            {"normal", L"Normal", L"Обычная", "3"},
            {"thick", L"Thick", L"Толстая", "5"}},
           "thin")
        .Mpv("sub-outline-size");
    b.Color("subtitles.outlineColor", L"Outline color", L"Цвет обводки", "#000000").Mpv("sub-outline-color");
    b.Toggle("subtitles.shadow", L"Shadow", L"Тень", true).MpvBool("sub-shadow-offset", "2", "0");
    b.inferred = true;
    b.Pick("subtitles.background", L"Background", L"Подложка",
           {{"none", L"None", L"Нет", "outline-and-shadow"},
            {"lines", L"Box behind each line", L"Плашка под каждой строкой", "opaque-box"},
            {"box", L"Box behind the text", L"Плашка под всем текстом", "background-box"}},
           "none")
        .Desc(L"Draw text on a box, like TV captions; easier to read on bright scenes. Each-line boxes use the "
              L"outline color.",
              L"Рисовать текст на плашке, как телевизионные титры: так его легче читать на светлом фоне. Плашки "
              L"под строками берут цвет обводки.")
        .Mpv("sub-border-style");
    b.Color("subtitles.backColor", L"Box color", L"Цвет плашки", "#000000")
        .When("subtitles.background", "box")
        .MpvBuild("sub-back-color", BuildSubBackColor);
    b.Slider("subtitles.backOpacity", L"Box opacity", L"Непрозрачность плашки", 0, 100, 5, 60)
        .Unit(L"%", L"%")
        .When("subtitles.background", "box")
        .MpvBuild("sub-back-color", BuildSubBackColor);
    b.Slider("subtitles.blur", L"Edge softness", L"Размытие краёв", 0, 20, 0.5, 0)
        .Desc(L"Blur the edges of the text and its outline. 0 keeps them sharp.",
              L"Размывать края текста и обводки. 0 — чёткие края.")
        .Mpv("sub-blur");
    b.Slider("subtitles.position", L"Vertical position", L"Положение по вертикали", 0, 100, 1, 100)
        .Unit(L"%", L"%")
        .Desc(L"100% puts subtitles at the bottom edge, lower values move them up.",
              L"100% — у нижнего края, меньшие значения поднимают субтитры выше.")
        .Mpv("sub-pos");
    b.Slider("subtitles.marginBottom", L"Distance from the bottom", L"Отступ снизу", 0, 150, 1, 22)
        .Unit(L"px", L"пкс")
        .Desc(L"Gap between subtitles and the bottom edge, in pixels of a 720p picture.",
              L"Расстояние от субтитров до нижнего края в пикселях кадра 720p.")
        .Mpv("sub-margin-y");
    b.Toggle("subtitles.useBlackBars", L"Show subtitles in the black bars", L"Субтитры в чёрных полосах", true)
        .Desc(L"When the video has black bars around it on screen, put subtitles there instead of over the picture.",
              L"Если на экране вокруг видео есть чёрные полосы, показывать субтитры в них, а не поверх картинки.")
        .MpvBool("sub-use-margins")
        .MpvBool("sub-ass-force-margins");
    b.Slider("subtitles.secondaryPosition", L"Secondary subtitles position", L"Положение вторых субтитров", 0, 100,
             1, 0)
        .Unit(L"%", L"%")
        .Desc(L"Where the second subtitle track (chosen in the player) appears. 0% is the top edge.",
              L"Где показывать вторые субтитры (выбираются в плеере). 0% — у верхнего края.")
        .Mpv("secondary-sub-pos");
    b.Toggle("subtitles.assOverride", L"Apply this style to styled subtitles", L"Применять стиль к оформленным субтитрам",
             false)
        .Desc(L"Override fonts and colors of .ass subtitles. May break karaoke and signs.",
              L"Заменять шрифты и цвета субтитров .ass. Может испортить караоке и надписи.")
        .MpvBool("sub-ass-override", "force", "scale");

    // ===== Library =====
    b.Cat("library", "media", "folder", L"Library", L"Медиатека");

    const std::vector<std::string> library = {"general.partVideos", "general.partMusic"};
    b.Sec("folders", L"Library folders", L"Папки медиатеки");
    b.parts = library;
    b.Info("library.folders", L"Folders", L"Папки", "library-folders")
        .Desc(L"The folders Moonbow looks for videos and music in. Removing one leaves its files on disk.",
              L"Папки, в которых Moonbow ищет видео и музыку. Если убрать папку, файлы останутся на диске.")
        .Basic("folder", L"Where Moonbow looks for your videos and music.",
               L"Где Moonbow ищет ваши видео и музыку.");

    b.Sec("opening", L"Opening files", L"Открытие файлов");
    b.parts.clear();
    b.Pick("library.openFolder", L"When opening a folder", L"При открытии папки",
           {{"subfolders", L"Include subfolders", L"Вместе с вложенными папками"},
            {"folder", L"This folder only", L"Только эта папка"}},
           "subfolders")
        .Desc(L"Which files go to the queue when you open or drop a folder.",
              L"Какие файлы попадают в очередь, когда вы открываете или перетаскиваете папку.");
    b.Toggle("library.showHidden", L"Show hidden files", L"Показывать скрытые файлы", false)
        .Desc(L"Include hidden and system files in the library and in the queue of an opened folder.",
              L"Включать скрытые и системные файлы в медиатеку и в очередь открытой папки.");

    b.Sec("metadata", L"Metadata and artwork", L"Метаданные и обложки");
    b.parts = library;
    b.Pick("library.metadata", L"Fetch titles and artwork", L"Названия и обложки",
           {{"file", L"From the file only", L"Только из файла"},
            {"internet", L"From the file and the internet (TMDB)", L"Из файла и из интернета (TMDB)"}},
           "file")
        .Desc(L"Posters and descriptions of movies and series from TMDB. The same switch as Privacy › Network, where "
              L"the TMDB key goes.",
              L"Постеры и описания фильмов и сериалов из TMDB. Тот же переключатель, что в разделе "
              L"«Конфиденциальность › Сеть», там же ключ TMDB.");

    b.advanced = true;
    b.inferred = true;
    b.Toggle("library.scanOnStartup", L"Scan library folders on startup", L"Сканировать папки при запуске", true)
        .Basic("refresh", L"Find new files in your folders right away.",
               L"Сразу находить новые файлы в ваших папках.");
    b.Toggle("library.watchFolders", L"Watch library folders", L"Отслеживать изменения в папках", true)
        .Basic("refresh", L"Update the library when files appear or change.",
               L"Обновлять медиатеку при появлении или изменении файлов.");
    b.Toggle("library.readTags", L"Read duration and tags", L"Читать длительность и теги", true)
        .Desc(L"Read duration, artist and album from files. Slower on large network folders.",
              L"Читать длительность, исполнителя и альбом из файлов. На больших сетевых папках медленнее.");
    b.parts.clear();
    b.Toggle("library.thumbnails", L"Show thumbnails", L"Показывать миниатюры", true)
        .Desc(L"Use Windows thumbnails for videos and embedded covers for music.",
              L"Брать миниатюры видео из Windows, а обложки — из музыкальных файлов.");
}

void BuildSystem(Builder& b) {
    // ===== Network =====
    b.Cat("network", "system", "streaming", L"Network", L"Сеть");

    b.Sec("buffering", L"Buffering", L"Буферизация");
    b.Pick("network.buffering", L"Preload", L"Предзагрузка",
           {{"low", L"Low", L"Низкая"}, {"normal", L"Normal", L"Обычная"}, {"high", L"High", L"Высокая"},
            {"custom", L"Custom", L"Своя"}},
           "normal")
        .Desc(L"How much of a stream to load ahead. More buffering survives a slow connection but starts later.",
              L"Сколько потока загружать заранее. Большой буфер переживает медленную сеть, но старт дольше.")
        .MpvBuild("cache-secs", BuildCacheSecs)
        .MpvBuild("demuxer-max-bytes", BuildDemuxerMaxBytes);
    b.Number("network.cacheLocalSecs", L"Local files", L"Локальные файлы", 0, 60, 0.05, 0.3)
        .Unit(L"s", L"с")
        .Desc(L"How far ahead to read files on this computer. Less uses less memory; 1 is mpv's default.",
              L"Насколько вперёд читать файлы с этого компьютера. Меньше — меньше памяти; 1 — как в mpv.")
        .When("network.buffering", "custom")
        .MpvBuild("demuxer-readahead-secs", BuildReadahead, "1");
    b.Number("network.cacheDisc", L"Discs", L"Диски", 0, 60000, 50, 300)
        .Unit(L"ms", L"мс")
        .When("network.buffering", "custom")
        .Hidden();  // not implemented yet
    b.Number("network.cacheNetworkSecs", L"Network streams", L"Сетевые потоки", 1, 3600, 0.5, 60)
        .Unit(L"s", L"с")
        .When("network.buffering", "custom")
        .MpvBuild("cache-secs", BuildCacheSecs);
    b.Number("network.cacheLive", L"Live capture", L"Захват с устройств", 0, 60000, 50, 300)
        .Unit(L"ms", L"мс")
        .When("network.buffering", "custom")
        .Hidden();  // not implemented yet

    b.Sec("torrents", L"Torrent streaming", L"Стриминг торрентов");
    b.parts = {"general.partTorrents"};
    b.Pick("network.torrentMemory", L"Memory for streaming", L"Память для стриминга",
           {{"256", L"256 MB", L"256 МБ"}, {"512", L"512 MB", L"512 МБ"}, {"1024", L"1 GB", L"1 ГБ"},
            {"2048", L"2 GB", L"2 ГБ"}},
           "512")
        .Basic("torrent", L"How much of a torrent stays in memory.", L"Сколько торрента держать в памяти.")
        .Desc(L"What plays is kept in memory, never on the drive: part ahead of you, part behind for seeking back. "
              L"More memory survives a slow or uneven connection better.",
              L"То, что играет, лежит в оперативной памяти и не пишется на диск: часть впереди, часть позади, "
              L"чтобы перемотать назад. Чем больше памяти, тем легче переживается медленная сеть.");
    b.Pick("network.torrentUpload", L"Upload to others", L"Раздача другим",
           {{"0", L"No limit", L"Без ограничения"}, {"10240", L"10 MB/s", L"10 МБ/с"},
            {"2048", L"2 MB/s", L"2 МБ/с"}, {"256", L"256 KB/s", L"256 КБ/с"}},
           "2048")
        .Basic("arrow_up", L"How fast to share while watching.", L"С какой скоростью раздавать во время просмотра.")
        .Desc(L"Torrents work by sharing: while one plays, Moonbow sends other people the parts it has in memory. "
              L"They see your IP address, as with any torrent client. It stops when you stop watching.",
              L"Торренты работают на обмене: пока торрент играет, Moonbow отдаёт другим то, что есть в памяти. "
              L"Они видят ваш IP-адрес, как с любым торрент-клиентом. Когда вы перестаёте смотреть, раздача "
              L"прекращается.");
    b.Text("network.torrentProxy", L"Proxy for torrents (SOCKS5)", L"Прокси для торрентов (SOCKS5)")
        .Hint(L"None", L"Нет")
        .Desc(L"Address like 127.0.0.1:1080. Where the provider cuts torrents, peers connect but never send anything: "
              L"a SOCKS5 proxy of your VPN brings them back. Leave empty to connect directly.",
              L"Адрес вида 127.0.0.1:1080. Если провайдер режет торренты, пиры подключаются, но ничего не присылают: "
              L"SOCKS5-прокси вашего VPN это исправляет. Если пусто — напрямую.");
    b.Button("network.torrentAssociations", L"Associate with .torrent & magnet links",
             L"Связать с .torrent и magnet-ссылками", "torrent-associations", L"Associate", L"Связать")
        .Desc(L"Registers Moonbow in Windows for .torrent files and magnet: links under your account (no administrator rights needed).",
              L"Регистрирует Moonbow в Windows для файлов .torrent и magnet-ссылок для текущего пользователя (права администратора не нужны).");

    b.Sec("remote", L"Mobile remote", L"Мобильный пульт");
    b.parts.clear();
    b.Text("network.castDevices", L"TVs for tests", L"Телевизоры для проверок").Hidden();  // app/Cast.cpp
    b.Toggle("network.webRemote", L"Enable LAN web remote", L"Включить веб-пульт в локальной сети", false)
        .Desc(L"Control Moonbow from a phone browser on the same Wi-Fi network, protected by a 6-digit PIN.",
              L"Управляйте Moonbow с телефона в той же Wi-Fi сети, с защитой 6-значным PIN-кодом.");
    b.Number("network.webRemotePort", L"Web remote port", L"Порт веб-пульта", 1024, 65535, 1, 8765)
        .When("network.webRemote", "true");
    b.Button("network.webRemoteShow", L"QR code & PIN", L"QR-код и PIN", "web-remote-show", L"Show QR & PIN",
             L"Показать QR и PIN");

    // On the main page: people who paste a YouTube link look here first.
    b.Sec("web", L"Web videos", L"Видео с сайтов");
    b.inferred = true;
    {
        const std::wstring& ytdlp = YtDlpPath();
        b.Toggle("network.ytdl", L"Open web pages with yt-dlp", L"Открывать веб-страницы через yt-dlp", true)
            .Desc(ytdlp.empty() ? W(L"Play YouTube and similar links. Requires yt-dlp.exe next to Moonbow or on PATH.")
                                : L"Play YouTube and similar links with " + ytdlp,
                  ytdlp.empty() ? W(L"Воспроизводить ссылки YouTube и похожих сайтов. Нужен yt-dlp.exe рядом с Moonbow "
                                    L"или в PATH.")
                                : L"Воспроизводить ссылки YouTube и похожих сайтов через " + ytdlp)
            .MpvBuild("ytdl", BuildYtdl, "no")
            .MpvBuild("script-opts", BuildScriptOpts);
        // Moonbow never downloads yt-dlp; without it, say where to put it.
        ItemRef missing = b.Info("network.ytdlMissing", L"For YouTube links, put yt-dlp.exe next to Moonbow.exe",
                                 L"Для ссылок YouTube положите yt-dlp.exe рядом с Moonbow.exe", "hint")
                              .Desc(L"yt-dlp.exe was not found next to Moonbow.exe or on PATH. Download it from the "
                                    L"yt-dlp project yourself, put it there and restart Moonbow.",
                                    L"yt-dlp.exe не найден ни рядом с Moonbow.exe, ни в PATH. Скачайте его с сайта "
                                    L"проекта yt-dlp, положите туда и перезапустите Moonbow.")
                              .When("network.ytdl", "true");
        if (!ytdlp.empty()) missing.Hidden();
    }
    b.inferred = false;

    b.Sec("proxy", L"Proxy", L"Прокси");
    b.Text("network.httpProxy", L"HTTP proxy", L"HTTP-прокси")
        .Hint(L"System proxy", L"Системный прокси")
        .Desc(L"Address like http://user@host:8080. Leave empty to connect directly.",
              L"Адрес вида http://user@host:8080. Если пусто — подключение напрямую.")
        .MpvBuild("http-proxy", BuildHttpProxy);
    b.Text("network.httpProxyPassword", L"HTTP proxy password", L"Пароль HTTP-прокси")
        .Secret()
        .Desc(L"Password for the user name given in the proxy address.",
              L"Пароль для имени пользователя, указанного в адресе прокси.")
        .MpvBuild("http-proxy", BuildHttpProxy);

    b.Sec("security", L"Security", L"Безопасность");
    b.Toggle("network.verifyCerts", L"Verify certificates against the system trust store",
             L"Проверять сертификаты по хранилищу Windows", true)
        .Desc(L"Refuse HTTPS streams whose certificate Windows does not trust.",
              L"Не открывать HTTPS-потоки с сертификатом, которому не доверяет Windows.")
        .MpvBool("tls-verify");
    b.Pick("network.cipher", L"Cipher preference", L"Предпочтение шифров",
           {{"balanced", L"Balanced", L"Сбалансированное"},
            {"secure", L"Most secure", L"Максимальная защита"},
            {"compatible", L"Most compatible", L"Максимальная совместимость"}},
           "balanced")
        .Desc(L"Which TLS ciphers to offer. Most compatible also allows older servers.",
              L"Какие шифры TLS предлагать. «Совместимость» подходит и для старых серверов.")
        .Hidden();  // not implemented yet

    b.advanced = true;
    b.inferred = true;
    b.Number("network.cacheSize", L"Maximum cache size", L"Максимальный размер кэша", 16, 4096, 1, 150)
        .Unit(L"MB", L"МБ")
        .When("network.buffering", "custom")
        .MpvBuild("demuxer-max-bytes", BuildDemuxerMaxBytes);
    b.Number("network.timeout", L"Connection timeout", L"Тайм-аут подключения", 1, 600, 1, 60)
        .Unit(L"s", L"с")
        .Mpv("network-timeout");
    b.Text("network.userAgent", L"User agent", L"User agent")
        .Hint(L"libmpv", L"libmpv")
        .Mpv("user-agent")
        .Reset("libmpv");

    // ===== Performance =====
    b.Cat("performance", "system", "speed", L"Performance", L"Производительность");

    b.Sec("decoding", L"Decoding", L"Декодирование");
    b.Pick("performance.hwdec", L"Hardware-accelerated decoding", L"Аппаратное декодирование",
           // Not auto-safe: after d3d11va fails (4:4:4 or 10-bit H.264) it creates a CUDA context
           // for nvdec (and dxva2 a D3D9 device), about 250 MB, and fails on the same formats.
           {{"auto", L"Automatic", L"Автоматически", kAutoHwdec},
            {"d3d11", L"Direct3D 11", L"Direct3D 11", "d3d11va"},
            {"d3d11copy", L"Direct3D 11 (copy back)", L"Direct3D 11 (с копированием)", "d3d11va-copy"},
            {"nvdec", L"NVIDIA NVDEC", L"NVIDIA NVDEC", "nvdec"},
            {"dxva2", L"DXVA2 (copy back)", L"DXVA2 (с копированием)", "dxva2-copy"},
            {"off", L"Off", L"Выкл.", "no"}},
           "auto")
        .Desc(L"Decode video on the graphics card to save power. Turn off if you see artifacts.",
              L"Декодировать видео видеокартой, чтобы экономить энергию. Выключите, если видите артефакты.")
        .Mpv("hwdec");
    b.Pick("performance.postprocessing", L"Video post-processing", L"Постобработка видео",
           {{"off", L"Off", L"Выкл."}, {"low", L"Low", L"Слабая"}, {"medium", L"Medium", L"Средняя"},
            {"high", L"High", L"Сильная"}},
           "off")
        .Desc(L"Smooth blocky artifacts in low-bitrate video. Runs on the processor and copies every frame to memory: "
              L"it takes many times more processor power, most of all on 4K video.",
              L"Сглаживать блочные артефакты в видео с низким битрейтом. Работает на процессоре и копирует каждый кадр в "
              L"память: процессор нагружается в разы сильнее, особенно на видео 4K.")
        .MpvBuild("vf", BuildVf);
    b.Pick("performance.skipLoopFilter", L"Skip the H.264 loop filter", L"Пропускать фильтр H.264",
           {{"never", L"Never", L"Никогда", "default"},
            {"nonref", L"Non-reference frames", L"Неопорные кадры", "nonref"},
            {"bidir", L"B-frames", L"B-кадры", "bidir"},
            {"nonkey", L"All but keyframes", L"Все, кроме ключевых", "nonkey"},
            {"all", L"All frames", L"Все кадры", "all"}},
           "never")
        .Desc(L"Speeds up software decoding on slow computers at the cost of picture quality.",
              L"Ускоряет программное декодирование на слабых компьютерах ценой качества картинки.")
        .Mpv("vd-lavc-skiploopfilter");
    b.Number("performance.decodeThreads", L"Decoding threads", L"Потоки декодирования", 0, 64, 1, 0)
        .Hint(L"Auto", L"Авто")
        .Desc(L"CPU threads for software decoding. 0 picks automatically.",
              L"Потоки процессора для программного декодирования. 0 — автоматически.")
        .MpvBuild("vd-lavc-threads", BuildDecodeThreads);

    b.Sec("smooth", L"Smooth playback", L"Плавное воспроизведение");
    b.Toggle("performance.frameDrop", L"Drop frames when the system can't keep up", L"Пропускать кадры при нехватке ресурсов",
             true)
        .MpvBool("framedrop", "vo", "no");
    b.Toggle("performance.realtimePriority", L"Give Moonbow real-time priority", L"Приоритет реального времени для Moonbow",
             false)
        .MpvBuild("priority", BuildPriority)
        .Startup();
    b.Number("performance.processPriority", L"Process priority", L"Приоритет процесса", -2, 2, 1, 0)
        .Desc(L"-2 lowest, 0 normal, 2 highest. Higher priority helps on busy systems.",
              L"-2 — самый низкий, 0 — обычный, 2 — самый высокий. Высокий приоритет помогает на загруженной системе.")
        .When("performance.realtimePriority", "false")
        .MpvBuild("priority", BuildPriority)
        .Startup();
    b.Toggle("performance.lazyPlayerInit", L"Start playback engine on demand",
             L"Запускать движок воспроизведения по требованию", false)
        .Desc(L"Delays starting libmpv until you open a file or switch to the player. Makes cold startup into the library "
              L"faster, with a short pause the first time you play.",
              L"Откладывает запуск libmpv до открытия файла или перехода в плеер. Ускоряет холодный старт в медиатеку "
              L"ценой небольшой паузы при первом воспроизведении.");
    // Read by LoudnessScan, App::ScanCurrentLoudness and the intro finder when a job starts (audio/WorkerClient.h).
    b.Toggle("performance.backgroundWorker", L"Decode in a separate process", L"Декодировать в отдельном процессе", true)
        .Desc(L"Measuring loudness and finding intros and credits decode sound in a helper process of their own, at "
              L"low priority. A damaged file then cannot crash the player, and the work does not slow it down. Turn it "
              L"off only to track down a problem.",
              L"Измерение громкости и поиск заставок и титров декодируют звук во вспомогательном процессе с низким "
              L"приоритетом. Повреждённый файл тогда не завершит работу плеера, а сама работа его не замедляет. "
              L"Отключайте только для поиска неполадок.");
    b.Button("performance.rescanPlugins", L"Rescan plugins", L"Пересканировать плагины", "rescan-plugins", L"Rescan",
             L"Пересканировать");

    b.Sec("developer", L"Developer", L"Для разработчиков");
    b.advanced = true;
    b.Pick("performance.encoder", L"Encoder", L"Кодировщик",
           {{"auto", L"Automatic", L"Автоматически"},
            {"x264", L"H.264 (x264)", L"H.264 (x264)"},
            {"x265", L"H.265 (x265)", L"H.265 (x265)"},
            {"nvenc", L"NVIDIA NVENC", L"NVIDIA NVENC"},
            {"qsv", L"Intel Quick Sync", L"Intel Quick Sync"},
            {"amf", L"AMD AMF", L"AMD AMF"}},
           "auto")
        .Desc(L"Video encoder for recording and streaming out.", L"Видеокодировщик для записи и трансляции.")
        .Hidden();  // not implemented yet
    b.Pick("performance.decoder", L"Decoder", L"Декодер",
           {{"auto", L"Automatic", L"Автоматически"}, {"software", L"Software only", L"Только программный"}}, "auto")
        .Desc(L"Software only ignores hardware decoding for troubleshooting.",
              L"«Только программный» отключает аппаратное декодирование для диагностики.")
        .Hidden();  // not implemented yet
    b.Pick("performance.clockSync", L"Clock synchronisation", L"Синхронизация",
           {{"default", L"Default", L"По умолчанию", "audio"},
            {"resample", L"Resample audio to the display", L"Подстройка звука под дисплей", "display-resample"},
            {"vdrop", L"Drop or repeat video frames", L"Пропуск и повтор кадров", "display-vdrop"}},
           "default")
        .Desc(L"Syncing to the display removes judder; the default syncs video to the audio clock. Video > Smooth "
              L"motion always resamples to the display.",
              L"Синхронизация с дисплеем убирает подёргивания; по умолчанию видео подстраивается под звук. «Видео > "
              L"Плавное движение» всегда подстраивает звук под дисплей.")
        .MpvBuild("video-sync", BuildVideoSync, "audio");
    b.Number("performance.clockJitter", L"Clock jitter", L"Допустимый джиттер", 0, 60000, 100, 5000)
        .Unit(L"ms", L"мс")
        .Desc(L"Largest clock deviation tolerated for live streams before resynchronizing.",
              L"Наибольшее отклонение часов в прямых трансляциях до пересинхронизации.")
        .Hidden();  // not implemented yet
    b.Number("performance.clockAveraging", L"Clock reference averaging", L"Усреднение опорных часов", 1, 1000, 1, 40)
        .Desc(L"Number of clock samples averaged for live streams.",
              L"Сколько отсчётов часов усреднять для прямых трансляций.")
        .Hidden();  // not implemented yet
    b.inferred = true;
    b.Pick("performance.vo", L"Video output", L"Вывод видео",
           {{"gpu-next", L"GPU (libplacebo)", L"GPU (libplacebo)", "gpu-next"}, {"gpu", L"GPU (legacy)", L"GPU (старый)", "gpu"}},
           "gpu-next")
        .Desc(L"Rendering backend. Applied at the next start.", L"Способ отрисовки. Применяется при следующем запуске.")
        .Mpv("vo")
        .Startup();
    b.Pick("performance.gpuApi", L"Graphics API", L"Графический API",
           {{"auto", L"Automatic", L"Автоматически", "auto"},
            {"d3d11", L"Direct3D 11", L"Direct3D 11", "d3d11"},
            {"vulkan", L"Vulkan", L"Vulkan", "vulkan"}},
           "auto")
        .Desc(L"Applied at the next start.", L"Применяется при следующем запуске.")
        .Mpv("gpu-api")
        .Startup();

    // ===== Recording =====
    b.Cat("recording", "system", "record", L"Recording", L"Запись");

    b.Sec("recording", L"Recording", L"Запись");
    b.Path("recording.folder", L"Save recordings to", L"Папка для записей", PathKind::Folder)
        .Hint(L"Videos\\Moonbow", L"Видео\\Moonbow")
        .Desc(L"Folder for recorded streams and clips.", L"Папка для записанных потоков и фрагментов.");
    b.Toggle("recording.noReencode", L"Record without re-encoding when possible", L"Записывать без перекодирования", true)
        .Hidden();  // not implemented yet

    b.Sec("casting", L"Casting", L"Трансляция");
    b.Toggle("recording.discoverCast", L"Discover cast devices", L"Искать устройства для трансляции", true)
        .Hidden();  // not implemented yet
    b.Pick("recording.castQuality", L"Cast quality", L"Качество трансляции",
           {{"auto", L"Automatic", L"Автоматически"}, {"high", L"High", L"Высокое"}, {"medium", L"Medium", L"Среднее"},
            {"low", L"Low", L"Низкое"}},
           "auto")
        .Desc(L"Lower quality needs less bandwidth on a slow Wi-Fi.",
              L"Низкое качество требует меньше трафика при медленном Wi-Fi.")
        .Hidden();  // not implemented yet

    b.Sec("streaming", L"Streaming", L"Стриминг");
    b.Toggle("recording.playLocally", L"Play locally while streaming", L"Воспроизводить локально во время стриминга", true)
        .Hidden();  // not implemented yet
    b.Toggle("recording.includeAudio", L"Include audio", L"Передавать звук", true)
        .Hidden();  // not implemented yet
    b.Toggle("recording.includeVideo", L"Include video", L"Передавать видео", true)
        .Hidden();  // not implemented yet
    b.Toggle("recording.includeSubtitles", L"Include subtitles", L"Передавать субтитры", true)
        .Hidden();  // not implemented yet
    b.Pick("recording.preset", L"Encoding preset", L"Пресет кодирования",
           {{"ultrafast", L"Ultra fast", L"Сверхбыстрый"},
            {"superfast", L"Super fast", L"Очень быстрый"},
            {"veryfast", L"Very fast", L"Быстрее"},
            {"faster", L"Faster", L"Быстрый"},
            {"fast", L"Fast", L"Ускоренный"},
            {"medium", L"Medium", L"Средний"},
            {"slow", L"Slow", L"Медленный"},
            {"slower", L"Slower", L"Медленнее"},
            {"veryslow", L"Very slow", L"Очень медленный"}},
           "medium")
        .Desc(L"Slower presets give better quality at the same bitrate but load the CPU more.",
              L"Медленные пресеты дают лучшее качество при том же битрейте, но сильнее нагружают процессор.")
        .Hidden();  // not implemented yet
    b.Pick("recording.tune", L"Tuning", L"Оптимизация",
           {{"none", L"None", L"Нет"},
            {"film", L"Film", L"Фильм"},
            {"animation", L"Animation", L"Анимация"},
            {"grain", L"Grain", L"Зернистое видео"},
            {"stillimage", L"Still image", L"Статичная картинка"},
            {"fastdecode", L"Fast decode", L"Быстрое декодирование"},
            {"zerolatency", L"Zero latency", L"Минимальная задержка"}},
           "none")
        .Desc(L"Adjust the encoder for a kind of content.", L"Подстроить кодировщик под тип содержимого.")
        .Hidden();  // not implemented yet

    b.advanced = true;
    b.inferred = true;
    b.Pick("recording.container", L"Container", L"Контейнер",
           {{"mkv", L"Matroska (.mkv)", L"Matroska (.mkv)"}, {"mp4", L"MPEG-4 (.mp4)", L"MPEG-4 (.mp4)"},
            {"ts", L"MPEG-TS (.ts)", L"MPEG-TS (.ts)"}},
           "mkv")
        .Hidden();  // not implemented yet
    b.Number("recording.videoBitrate", L"Video bitrate", L"Битрейт видео", 0, 100000, 100, 0)
        .Hint(L"Auto", L"Авто")
        .Unit(L"kbit/s", L"кбит/с")
        .Desc(L"0 lets the encoder choose from the preset.", L"0 — кодировщик выбирает сам по пресету.")
        .Hidden();  // not implemented yet

    // ===== Extensions =====
    b.Cat("extensions", "system", "plugins", L"Extensions", L"Расширения");

    b.Sec("addons", L"Add-ons", L"Дополнения");
    b.Info("extensions.list", L"Add-ons", L"Дополнения", "addons-list")
        .Desc(L"Lua and JavaScript mpv scripts from %APPDATA%\\Moonbow\\scripts.",
              L"Скрипты mpv на Lua и JavaScript из %APPDATA%\\Moonbow\\scripts.");
    b.Button("extensions.findMore", L"Find more extensions", L"Найти расширения", "find-extensions",
             L"Find more extensions", L"Найти расширения")
        .Group("addonsToolbar");
    b.Button("extensions.add", L"Add", L"Добавить", "add-extension", L"Add", L"Добавить").Group("addonsToolbar");
    b.Button("extensions.remove", L"Remove", L"Удалить", "remove-extension", L"Remove", L"Удалить").Group("addonsToolbar");
    b.Toggle("extensions.loadOnStartup", L"Load add-ons on startup", L"Загружать дополнения при запуске", true)
        .MpvBool("load-scripts")
        .Startup();

    b.advanced = true;
    b.inferred = true;
    b.Text("extensions.scriptOpts", L"Script options", L"Параметры скриптов")
        .Desc(L"Options passed to scripts, e.g. osc-visibility=always,thumbfast-network=yes",
              L"Параметры для скриптов, например osc-visibility=always,thumbfast-network=yes")
        .When("extensions.loadOnStartup", "true")
        .MpvBuild("script-opts", BuildScriptOpts);  // shares the list with network.ytdl
    b.Button("extensions.openFolder", L"Scripts folder", L"Папка скриптов", "open-scripts-folder", L"Open", L"Открыть");
    b.Toggle("extensions.ipcServer", L"Named pipe JSON IPC server",
             L"JSON IPC-сервер (именованный канал)", false)
        .Desc(L"Accepts line-delimited JSON commands on \\\\.\\pipe\\moonbow-ipc for scripts and external remotes.",
              L"Принимает построчные JSON-команды по каналу \\\\.\\pipe\\moonbow-ipc для скриптов и внешних пультов.");
}

struct Schema {
    std::vector<Group> groups;
    std::vector<Category> categories;
    std::unordered_map<std::string_view, const Item*> index;  // keys point into the items
    std::unordered_map<std::string_view, const Category*> catIndex;

    Schema() {
        Builder b;
        BuildApp(b);
        BuildMedia(b);
        BuildSystem(b);
        categories = std::move(b.cats);
        groups = {{"app", L"App", L"Приложение"}, {"media", L"Media", L"Медиа"}, {"system", L"System", L"Система"}};
        for (Category& c : categories) {
            catIndex.emplace(c.id, &c);
            for (Section& s : c.sections)
                for (Item& it : s.items) {
                    it.category = c.id;
                    it.section = s.id;
                }
        }
        for (const Category& c : categories)
            for (const Section& s : c.sections)
                for (const Item& it : s.items) index.emplace(it.key, &it);
    }
};

const Schema& TheSchema() {
    static const Schema schema;
    return schema;
}

// Lowercase + "ё" -> "е", so Russian search finds both spellings.
std::wstring Fold(std::wstring_view s) {
    if (s.empty()) return {};
    std::wstring out(s.size(), L'\0');
    int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.data(), static_cast<int>(s.size()), out.data(),
                          static_cast<int>(out.size()), nullptr, nullptr, 0);
    out.resize(n > 0 ? static_cast<size_t>(n) : 0);
    for (wchar_t& c : out)
        if (c == L'ё') c = L'е';
    return out;
}

}  // namespace

const char* const kEqBandKeys[kEqBands] = {"audio.eq60", "audio.eq170", "audio.eq310", "audio.eq600", "audio.eq1k",
                                           "audio.eq3k", "audio.eq6k",  "audio.eq12k", "audio.eq14k", "audio.eq16k"};
const double kEqFrequencies[kEqBands] = {60, 170, 310, 600, 1000, 3000, 6000, 12000, 14000, 16000};

const Choice* Item::FindChoice(std::string_view value) const {
    for (const Choice& c : choices)
        if (c.value == value) return &c;
    return nullptr;
}

const std::vector<Group>& Groups() {
    return TheSchema().groups;
}

const std::vector<Category>& Categories() {
    return TheSchema().categories;
}

const Category* FindCategory(std::string_view id) {
    const auto& idx = TheSchema().catIndex;
    auto it = idx.find(id);
    return it == idx.end() ? nullptr : it->second;
}

const Item* FindItem(std::string_view key) {
    const auto& idx = TheSchema().index;
    auto it = idx.find(key);
    return it == idx.end() ? nullptr : it->second;
}

std::vector<const Item*> AllItems() {
    std::vector<const Item*> out;
    for (const Category& c : Categories())
        for (const Section& s : c.sections)
            for (const Item& it : s.items) out.push_back(&it);
    return out;
}

std::vector<const Item*> Search(std::wstring_view query) {
    std::vector<const Item*> out;
    std::wstring q = Fold(query);
    if (q.find_first_not_of(L' ') == std::wstring::npos) return out;
    // Words may come from different fields: "конфиденциальность сеть" = page + section.
    for (const Category& c : Categories())
        for (const Section& s : c.sections)
            for (const Item& it : s.items) {
                if (it.hidden) continue;
                std::wstring text = c.label + L'\n' + c.labelRu + L'\n' + s.title + L'\n' + s.titleRu + L'\n' +
                                    it.label + L'\n' + it.labelRu + L'\n' + it.description + L'\n' + it.descriptionRu;
                for (const Choice& ch : it.choices) text += L'\n' + ch.label + L'\n' + ch.labelRu;
                if (library::FoldedContains(Fold(text), q)) out.push_back(&it);
            }
    return out;
}

namespace {
std::atomic<TextHook> g_textHook{nullptr};
}

void SetTextHook(TextHook hook) {
    g_textHook = hook;
}

const std::wstring& Localized(const std::wstring& english) {
    const TextHook hook = g_textHook;
    return hook ? hook(english) : english;
}

void AddLanguageChoice(const std::string& code, const std::wstring& name) {
    // The schema is built once at runtime and lives as long as the process: adding a choice to
    // the item it holds is safe before anything reads the settings.
    Item* item = const_cast<Item*>(FindItem("general.language"));
    if (!item || item->FindChoice(code)) return;
    item->choices.push_back({code, name, name, {}, {}});
}

const std::vector<EqPreset>& EqPresets() {
    // VLC modules/audio_filter/equalizer_presets.h; preamp is VLC's value minus 12 dB.
    static const std::vector<EqPreset> presets = {
        {"flat", 0, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
        {"classical", 0, {0, 0, 0, 0, 0, 0, -7.2, -7.2, -7.2, -9.6}},
        {"club", -6, {0, 0, 8, 5.6, 5.6, 5.6, 3.2, 0, 0, 0}},
        {"dance", -7, {9.6, 7.2, 2.4, 0, 0, -5.6, -7.2, -7.2, 0, 0}},
        {"fullbass", -7, {-8, 9.6, 9.6, 5.6, 1.6, -4, -8, -10.4, -11.2, -11.2}},
        {"fullbasstreble", -8, {7.2, 5.6, 0, -7.2, -4.8, 1.6, 8, 11.2, 12, 12}},
        {"fulltreble", -9, {-9.6, -9.6, -9.6, -4, 2.4, 11.2, 16, 16, 16, 16.8}},
        {"headphones", -8, {4.8, 11.2, 5.6, -3.2, -2.4, 1.6, 4.8, 9.6, 12.8, 14.4}},
        {"largehall", -7, {10.4, 10.4, 5.6, 5.6, 0, -4.8, -4.8, -4.8, 0, 0}},
        {"live", -5, {-4.8, 0, 4, 5.6, 5.6, 5.6, 4, 2.4, 2.4, 2.4}},
        {"party", -6, {7.2, 7.2, 0, 0, 0, 0, 0, 0, 7.2, 7.2}},
        {"pop", -6, {-1.6, 4.8, 7.2, 8, 5.6, 0, -2.4, -2.4, -1.6, -1.6}},
        {"reggae", -4, {0, 0, 0, -5.6, 0, 6.4, 6.4, 0, 0, 0}},
        {"rock", -7, {8, 4.8, -5.6, -8, -3.2, 4, 8.8, 11.2, 11.2, 11.2}},
        {"ska", -6, {-2.4, -4.8, -4, 0, 4, 5.6, 8.8, 9.6, 11.2, 9.6}},
        {"soft", -7, {4.8, 1.6, 0, -2.4, 0, 4, 8, 9.6, 11.2, 12}},
        {"softrock", -5, {4, 4, 2.4, 0, -4, -5.6, -3.2, 0, 2.4, 8.8}},
        {"techno", -7, {8, 5.6, 0, -5.6, -4.8, 0, 8, 9.6, 9.6, 8.8}},
    };
    return presets;
}

const EqPreset* FindEqPreset(std::string_view id) {
    for (const EqPreset& p : EqPresets())
        if (p.id == id) return &p;
    return nullptr;
}

const std::vector<KeyActionGroup>& KeyActionGroups() {
    static const std::vector<KeyActionGroup> groups = {
        {"basic", L"Basic", L"Основные"},
        {"playback", L"Playback", L"Воспроизведение"},
        {"audio", L"Audio", L"Звук"},
        {"subtitles", L"Subtitles", L"Субтитры"},
    };
    return groups;
}

const std::vector<KeyAction>& KeyActions() {
    // Ids of the old shortcut table, kept only so that older settings.json files are read
    // (ShortcutStore maps them onto app/Actions.cpp). The live keys are in Actions.cpp; the ones
    // below repeat them (S stops, V cycles subtitles) or are empty where Moonbow binds nothing.
    static const std::vector<KeyAction> actions = {
        {"fullscreen", "basic", L"Toggle fullscreen", L"Полный экран", L"F"},
        {"exitFullscreen", "basic", L"Exit fullscreen / close dialog", L"Выйти из полного экрана / закрыть окно", L"Esc"},
        {"showTime", "basic", L"Show playback position and time", L"Показать позицию и время", L""},
        {"showControls", "basic", L"Show interface controls in fullscreen", L"Показать панель в полноэкранном режиме", L""},
        {"openFile", "basic", L"Open file", L"Открыть файл", L"Ctrl+O"},
        {"closeFile", "basic", L"Close file", L"Закрыть файл", L"Ctrl+W"},
        {"settings", "basic", L"Settings", L"Настройки", L"Ctrl+P"},
        {"screenshot", "basic", L"Take a screenshot", L"Сделать скриншот", L"Ctrl+Shift+S"},

        {"playPause", "playback", L"Play / pause", L"Пауза / продолжить", L"Space"},
        {"stop", "playback", L"Stop playback", L"Остановить", L"S"},
        {"next", "playback", L"Next track", L"Следующий файл", L"PageDown"},
        {"previous", "playback", L"Previous track", L"Предыдущий файл", L"PageUp"},
        {"nextProgram", "playback", L"Next program / Service ID", L"Следующая программа / Service ID", L""},
        {"seekForward", "playback", L"Short skip forward", L"Короткий шаг вперёд", L"Right"},
        {"seekBackward", "playback", L"Short skip backward", L"Короткий шаг назад", L"Left"},
        {"seekForwardVeryShort", "playback", L"Very short skip forward", L"Очень короткий шаг вперёд", L"Shift+Right"},
        {"seekBackwardVeryShort", "playback", L"Very short skip backward", L"Очень короткий шаг назад", L"Shift+Left"},
        {"seekForwardMedium", "playback", L"Medium skip forward", L"Средний шаг вперёд", L"Ctrl+Right"},
        {"seekBackwardMedium", "playback", L"Medium skip backward", L"Средний шаг назад", L"Ctrl+Left"},
        {"seekForwardLong", "playback", L"Long skip forward", L"Длинный шаг вперёд", L"Ctrl+Shift+Right"},
        {"seekBackwardLong", "playback", L"Long skip backward", L"Длинный шаг назад", L"Ctrl+Shift+Left"},
        {"frameStep", "playback", L"Next frame", L"Следующий кадр", L"."},
        {"frameBackStep", "playback", L"Previous frame", L"Предыдущий кадр", L","},
        {"speedUp", "playback", L"Faster", L"Быстрее", L"]"},
        {"speedDown", "playback", L"Slower", L"Медленнее", L"["},
        {"speedReset", "playback", L"Normal speed", L"Обычная скорость", L"Backspace"},

        {"volumeUp", "audio", L"Volume up", L"Громче", L"Up"},
        {"volumeDown", "audio", L"Volume down", L"Тише", L"Down"},
        {"mute", "audio", L"Mute", L"Без звука", L"M"},
        {"cycleAudio", "audio", L"Next audio track", L"Следующая аудиодорожка", L"A"},

        {"cycleSubtitles", "subtitles", L"Next subtitle track", L"Следующие субтитры", L"V"},
        {"subtitleDelayUp", "subtitles", L"Subtitle delay +50 ms", L"Задержка субтитров +50 мс", L"Shift+H"},
        {"subtitleDelayDown", "subtitles", L"Subtitle delay −50 ms", L"Задержка субтитров −50 мс", L"Shift+G"},
    };
    return actions;
}

const KeyAction* FindKeyAction(std::string_view id) {
    for (const KeyAction& a : KeyActions())
        if (a.id == id) return &a;
    return nullptr;
}

std::string LanguageTags(const Config& c, const char* key) {
    return LanguageList(c, key).value_or(std::string());
}

void SetColoristVideo(double outScale, const std::string& autoMatrix) {
    g_coloristAuto = autoMatrix;
    g_coloristOut = std::clamp(outScale, 0.1, 1.0);
}

void SetColoristView(const std::string& view, double outScale, const std::string& autoMatrix) {
    SetColoristVideo(outScale, autoMatrix);
    g_coloristView.clear();
    for (const char* v : kColoristViews)
        if (view == v) g_coloristView = view;
}

const std::string& ColoristView() {
    return g_coloristView;
}

void SetMeasuredLoudnessLufs(std::optional<double> lufs, std::optional<double> album) {
    g_measuredLoudnessLufs = lufs;
    g_albumLoudnessLufs = album;
}

void SetColorPlan(const ColorPlan& plan) {
    g_colorPlan = plan;
}

const ColorPlan& CurrentColorPlan() {
    return g_colorPlan;
}

std::vector<PictureChange> PictureChanges(const Config& c) {
    std::vector<PictureChange> out;
    for (const char* id : {"hue", "saturation", "contrast", "brightness", "gamma"}) {
        const int v = static_cast<int>(std::lround(c.GetDouble(std::string("video.") + id)));
        if (v != 0) out.push_back({id, v});
    }
    if (GradeActive(c)) out.push_back({"grade", 0});
    if (BuildLut(c)) out.push_back({"lut", 0});
    return out;
}

grade::Grade GradeOf(const Config& c) {
    grade::Grade g;
    g.lift = grade::ParseWheel(c.GetString("colorist.gradeLift"));
    g.gamma = grade::ParseWheel(c.GetString("colorist.gradeGamma"));
    g.gain = grade::ParseWheel(c.GetString("colorist.gradeGain"));
    g.offset = grade::ParseWheel(c.GetString("colorist.gradeOffset"));
    g.contrast = static_cast<float>(c.GetDouble("colorist.gradeContrast"));
    g.pivot = static_cast<float>(c.GetDouble("colorist.gradePivot"));
    g.saturation = static_cast<float>(c.GetDouble("colorist.gradeSaturation"));
    g.hue = static_cast<float>(c.GetDouble("colorist.gradeHue"));
    g.temperature = static_cast<float>(c.GetDouble("colorist.gradeTemperature"));
    g.tint = static_cast<float>(c.GetDouble("colorist.gradeTint"));
    const char* curves[grade::kCurveCount] = {"colorist.gradeCurveY", "colorist.gradeCurveR", "colorist.gradeCurveG",
                                             "colorist.gradeCurveB"};
    for (int i = 0; i < grade::kCurveCount; ++i) g.curves[i] = grade::ParseCurve(c.GetString(curves[i]));
    const ColoristWeights k = ColoristLuma(c);
    g.kr = static_cast<float>(k.kr);
    g.kb = static_cast<float>(k.kb);
    return g;
}

void SetGradeSplit(double share) {
    g_gradeSplit = std::clamp(share, 0.0, 1.0);
}

double GradeSplit() {
    return g_gradeSplit;
}

void SetLook(const std::optional<video::Look>& look) {
    g_look = look;
}

ColoristWeights ColoristLuma(const Config& c) {
    std::string m = c.GetString("colorist.matrix");
    if (m == "auto") m = g_coloristAuto;
    if (m == "bt601") return {0.299, 0.114};
    if (m == "bt2020") return {0.2627, 0.0593};
    return {0.2126, 0.0722};
}

void SetPowerSaving(bool on) {
    g_powerSaving = on;
}

bool PowerSaving() {
    return g_powerSaving;
}

std::string HwdecExtraFrames(const Config& c, bool deinterlacing) {
    return QualityIs(c, "fast") && !c.GetBool("video.smoothMotion") && !deinterlacing ? "3" : "auto";
}

int AutoDecodeThreads() {
    const unsigned n = std::thread::hardware_concurrency();
    return static_cast<int>(std::clamp(n, 2u, 6u));
}

}  // namespace settings
