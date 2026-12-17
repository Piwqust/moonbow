#include "app/player/ScreenColor.h"

#include "Player.h"
#include "Util.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/player/PanelKit.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "core/SettingsSchema.h"

#include <algorithm>
#include <cmath>

namespace app {

namespace {

using namespace displaycolor;

Player& Mpv() {
    return TheApp().player();
}

Config& Cfg() {
    return TheApp().config();
}

bool FileExists(const std::wstring& path) {
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// The first `max` bytes of a file, enough for the tag table of a display profile.
std::string ReadHead(const std::wstring& path, size_t max) {
    std::string out;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return out;
    out.resize(max);
    DWORD got = 0;
    if (!ReadFile(h, out.data(), static_cast<DWORD>(max), &got, nullptr)) got = 0;
    out.resize(got);
    CloseHandle(h);
    return out;
}

// Windows' own sRGB profile is what a screen without a profile of its own gets: it says nothing about it.
bool IsStockProfile(const std::wstring& path) {
    if (path.empty()) return true;
    if (_wcsicmp(FileNameOf(path).c_str(), L"sRGB Color Space Profile.icm") == 0) return true;
    const std::string head = ReadHead(path, 4u << 20);
    return IsStockSrgbProfile(ProfileDescription(reinterpret_cast<const uint8_t*>(head.data()), head.size()));
}

constexpr int kDxgiColorSpaceHdr10 = 12;  // DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020

Screen ToScreen(const gfx::DisplayFacts& f, const Edid& e) {
    Screen s;
    s.name = WideToUtf8(f.name.empty() ? Utf8ToWide(e.name) : f.name);
    // What the driver reports for the output first; the EDID's own numbers when it reports none.
    if (f.haveDxgi) s.gamut = {{f.red[0], f.red[1]}, {f.green[0], f.green[1]}, {f.blue[0], f.blue[1]}, {f.white[0], f.white[1]}};
    if (!s.gamut.Known()) s.gamut = e.gamut;
    s.gamma = e.gamma;
    s.bits = f.dxgiBits ? static_cast<int>(f.dxgiBits) : static_cast<int>(f.bitsPerChannel);
    // The 24H2 request says which of HDR and automatic colour management is on; older Windows only says
    // that advanced colour is, and the output's colour space (PQ) tells HDR from the other.
    s.hdrOn = f.colorMode == 2 || (f.colorMode < 0 && f.dxgiColorSpace == kDxgiColorSpaceHdr10);
    s.managed = !s.hdrOn && (f.colorMode == 1 || (f.colorMode < 0 && f.advancedEnabled));
    s.hdrSupported = f.hdrSupported || e.pq || e.hlg;
    s.peakNits = f.maxNits > 0 ? f.maxNits : e.maxNits;
    s.sdrWhiteNits = f.sdrWhiteNits;
    if (!IsStockProfile(f.iccPath)) s.profile = WideToUtf8(f.iccPath);
    return s;
}

// The json value of an mpv node property read as text.
std::optional<json::Value> NodeJson(const std::string& text) {
    if (text.empty()) return std::nullopt;
    auto doc = json::Parse(text);
    if (!doc || !doc->IsObject()) return std::nullopt;
    return doc;
}

std::string Trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

const wchar_t* CodecName(const std::string& codec) {
    static const struct {
        const char* id;
        const wchar_t* name;
    } kNames[] = {{"h264", L"H.264 (AVC)"},       {"hevc", L"H.265 (HEVC)"}, {"av1", L"AV1"},     {"vp9", L"VP9"},
                  {"vp8", L"VP8"},                {"mpeg2video", L"MPEG-2"}, {"mpeg4", L"MPEG-4"}, {"vc1", L"VC-1"},
                  {"prores", L"Apple ProRes"},    {"mjpeg", L"Motion JPEG"}, {"wmv3", L"WMV"},     {"theora", L"Theora"},
                  {"ffv1", L"FFV1"},              {"dnxhd", L"DNxHD"}};
    for (const auto& n : kNames)
        if (codec == n.id) return n.name;
    return nullptr;
}

std::wstring Num(double v, int decimals = 0) {
    return panel::FormatNumber(std::round(v * std::pow(10.0, decimals)) / std::pow(10.0, decimals), decimals);
}

// "BT.709 (HD)" and the like: the standard a file's colour follows, in words a person knows.
std::wstring StandardName(const Clip& c) {
    if (c.dolbyVisionProfile > 0) return Fmt(Tr(L"Dolby Vision, profile {0}"), {std::to_wstring(c.dolbyVisionProfile)});
    if (c.gamma == "pq") return Tr(L"HDR10 (BT.2020, PQ)");
    if (c.gamma == "hlg") return Tr(L"HLG (BT.2020)");
    if (c.primaries == "bt.2020") return Tr(L"BT.2020 (UHD)");
    if (c.primaries == "bt.709" && c.matrix == "bt.709") return Tr(L"BT.709 (HD)");
    if (c.primaries == "bt.601-525") return Tr(L"BT.601 (NTSC, SD)");
    if (c.primaries == "bt.601-625") return Tr(L"BT.601 (PAL, SD)");
    if (c.primaries == "bt.709" && c.matrix == "bt.601") return Tr(L"BT.601 matrix, BT.709 primaries");
    std::wstring s = Utf8ToWide(c.matrix);
    if (!c.primaries.empty() && c.primaries != c.matrix) s += (s.empty() ? L"" : L" · ") + Utf8ToWide(c.primaries);
    return s.empty() ? std::wstring(L"—") : s;
}

}  // namespace

ScreenColor& ScreenColor::Get() {
    static ScreenColor s;
    return s;
}

void ScreenColor::Start() {
    if (started_ || !Mpv().Ready()) return;
    started_ = true;
    // The 3D lookup tables mpv builds from a profile are kept here, not in a folder of its own choosing.
    const std::wstring lut = DataDir() + L"\\cache\\icc-lut";
    SHCreateDirectoryExW(nullptr, lut.c_str(), nullptr);
    Mpv().ApplySetting("icc-cache-dir", WideToUtf8(lut));
    // The whole map as text: sub-property observers miss changes after a track switch.
    Mpv().Observe("video-params", MPV_FORMAT_STRING, [this](const mpv_event_property& e) { OnVideoParams(e); });
    // The decoder's original tags and track details are for the report. Never wait on mpv's
    // core for them while it is opening or reconfiguring the video output.
    Mpv().Observe("video-dec-params", MPV_FORMAT_STRING, [this](const mpv_event_property& e) {
        const char* text = e.format == MPV_FORMAT_STRING && e.data ? *static_cast<char**>(e.data) : nullptr;
        const auto dec = text ? NodeJson(text) : std::nullopt;
        clip_.markedMatrix = dec && dec->GetString("colormatrix") != "auto";
        clip_.markedPrimaries = dec && dec->GetString("primaries") != "auto";
        clip_.markedGamma = dec && dec->GetString("gamma") != "auto";
        clip_.markedLevels = dec && dec->GetString("colorlevels") != "auto";
        changed.Emit();
    });
    playerConn_ = Connect(TheApp().playerChanged, [this](unsigned m) {
        if (m & kChangeTracks) changed.Emit();
        // A new file can have exactly the previous one's video parameters. Recheck Windows
        // once per load even then, never for every change in a stream's HDR metadata.
        const auto& s = Mpv().State();
        if ((m & kChangeSettled) && s.fileLoaded && s.loadSerial != screenSerial_) {
            screenSerial_ = s.loadSerial;
            // Start, display changes and moves already supplied this monitor's plan.
            // Revalidate it after the first frame. DXGI and ICC reads can stall for
            // several frames. A newer file or a synchronous refresh wins the race.
            TheApp().RunInBackground([this, monitor = monitor_, read = reads_, serial = screenSerial_] {
                auto facts = gfx::ReadDisplay(monitor);
                auto screen = ToScreen(facts, ParseEdid(facts.edid.data(), facts.edid.size()));
                return [this, read, serial, facts = std::move(facts), screen = std::move(screen)]() mutable {
                    if (reads_ != read || Mpv().State().loadSerial != serial || facts.gdiName.empty()) return;
                    facts_ = std::move(facts);
                    screen_ = std::move(screen);
                    ++reads_;
                    Update(false);
                };
            });
        }
    });
    configToken_ = Cfg().Subscribe("video.", [this](const std::string& key) {
        if (key == "video.colorMode" || key == "video.displayGamma" || key == "video.colorProfile" || key == "video.iccIntent" ||
            key == "video.hdr" || key == "video.hue" || key == "video.saturation" || key == "video.contrast" ||
            key == "video.brightness" || key == "video.gamma")
            Update(false);  // the last five change nothing in the plan, but the report lists them
    });
    gradeToken_ = Cfg().Subscribe("colorist.", [this](const std::string&) { Update(false); });
    Update(true);
}

void ScreenColor::Refresh() {
    Update(true);
}

void ScreenColor::WindowMoved() {
    if (!started_) return;
    MainWindow* w = TheApp().main();
    if (w && w->Hwnd() && MonitorFromWindow(w->Hwnd(), MONITOR_DEFAULTTONEAREST) != monitor_) Update(true);
}

void ScreenColor::ReadScreen() {
    MainWindow* w = TheApp().main();
    monitor_ = w && w->Hwnd() ? MonitorFromWindow(w->Hwnd(), MONITOR_DEFAULTTONEAREST)
                              : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    facts_ = gfx::ReadDisplay(monitor_);
    screen_ = ToScreen(facts_, ParseEdid(facts_.edid.data(), facts_.edid.size()));
    ++reads_;
}

void ScreenColor::OnVideoParams(const mpv_event_property& e) {
    // video-dec-params is observed separately and may arrive in either order.
    Clip next;
    next.markedMatrix = clip_.markedMatrix;
    next.markedPrimaries = clip_.markedPrimaries;
    next.markedGamma = clip_.markedGamma;
    next.markedLevels = clip_.markedLevels;
    clip_ = std::move(next);
    const char* text = e.format == MPV_FORMAT_STRING && e.data ? *static_cast<char**>(e.data) : nullptr;
    if (auto params = text ? NodeJson(text) : std::nullopt) {
        clip_.video = true;
        clip_.pixelFormat = params->GetString("pixelformat");
        const std::string hw = params->GetString("hw-pixelformat");
        if (!hw.empty()) clip_.pixelFormat = hw;  // zero-copy frames say "d3d11"; the format under it is the file's
        clip_.matrix = params->GetString("colormatrix");
        clip_.primaries = params->GetString("primaries");
        clip_.gamma = params->GetString("gamma");
        clip_.levels = params->GetString("colorlevels");
        clip_.width = static_cast<int>(params->GetInt("w"));
        clip_.height = static_cast<int>(params->GetInt("h"));
        clip_.maxLuma = params->GetNumber("max-luma");
        clip_.maxCll = params->GetNumber("max-cll");
        clip_.maxFall = params->GetNumber("max-fall");
        clip_.hdr10Plus = params->GetNumber("scene-max-r") > 0 || params->GetNumber("scene-max-g") > 0;
    }
    Update(false);
}

displaycolor::Choice ScreenColor::ReadChoice() {
    Choice k;
    const std::string mode = Cfg().GetString("video.colorMode");
    k.mode = mode == "srgb" ? Choice::Mode::Srgb : mode == "profile" ? Choice::Mode::Profile : Choice::Mode::Auto;
    const std::string gamma = Cfg().GetString("video.displayGamma");
    k.gamma = gamma == "srgb" ? Choice::Gamma::Srgb : gamma == "g22" ? Choice::Gamma::G22 : gamma == "g24" ? Choice::Gamma::G24
                                                                                                           : Choice::Gamma::AsVideo;
    const std::string intent = Cfg().GetString("video.iccIntent");
    k.intent = intent == "perceptual" ? 0 : intent == "saturation" ? 2 : intent == "absolute" ? 3 : 1;
    profileMissing_ = false;
    if (k.mode == Choice::Mode::Profile) {
        const std::string file = Cfg().GetString("video.colorProfile");
        if (!file.empty()) {
            if (FileExists(Utf8ToWide(file))) k.profile = file;
            else profileMissing_ = true;
        }
    }
    return k;
}

std::wstring ScreenColor::ProfileFile(const Gamut& gamut, Curve curve) const {
    const std::wstring dir = DataDir() + L"\\cache\\icc";
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    const std::wstring path = dir + L"\\" + Utf8ToWide(ProfileKey(gamut, curve)) + L".icc";
    if (FileExists(path)) return path;
    const std::vector<uint8_t> bytes = MakeProfile(gamut, curve, "Moonbow " + screen_.name);
    if (!json::WriteFileAtomic(path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()))) return {};
    return path;
}

void ScreenColor::Update(bool readScreen) {
    if (!started_) return;
    if (readScreen) ReadScreen();
    choice_ = ReadChoice();
    // Without a file the screen's part of the plan is still made, for an SDR file: the next one then starts
    // with the right colours, not a few frames later.
    Clip clip = clip_;
    if (!clip.video) {
        clip.video = true;
        clip.matrix = clip.primaries = "bt.709";
        clip.gamma = "bt.1886";
    }
    plan_ = Decide(screen_, clip, choice_);
    Apply();
    changed.Emit();
}

void ScreenColor::Apply() {
    settings::ColorPlan out;
    profileFailed_ = false;
    if (plan_.route == displaycolor::Route::ScreenProfile) {
        const std::wstring file = ProfileFile(plan_.built, plan_.builtCurve);
        if (file.empty()) profileFailed_ = true;
        else out.iccProfile = WideToUtf8(file);
    } else if (plan_.route == displaycolor::Route::UserProfile) {
        out.iccProfile = plan_.profileFile;
    }
    out.gamutMapping = plan_.gamutMapping;
    if (out.iccProfile) {
        out.iccIntent = plan_.iccIntent;
    } else {
        out.targetPrim = plan_.targetPrim;
        out.targetTrc = plan_.targetTrc;
        if (profileFailed_) out.targetPrim = "bt.709";  // the screen's profile was the plan: its container at least
    }
    out.ditherDepth = plan_.ditherDepth;
    if (out == settings::CurrentColorPlan()) return;
    settings::SetColorPlan(out);
    for (const auto& [name, value] : MpvOptionFor(Cfg(), "video.colorMode")) Mpv().ApplySetting(name, value);
    std::string line = "color: " + screen_.name + ", route " + std::to_string(static_cast<int>(plan_.route));
    if (out.iccProfile) line += ", profile " + *out.iccProfile;
    if (out.targetPrim) line += ", target-prim " + *out.targetPrim;
    if (out.ditherDepth) line += ", dither-depth " + *out.ditherDepth;
    Log(line);
}

std::string ScreenColor::DebugText() const {
    const settings::ColorPlan& o = settings::CurrentColorPlan();
    auto opt = [](const char* name, const std::optional<std::string>& v) { return std::string(name) + "=" + (v ? *v : "-") + "\n"; };
    std::string t = "screen=" + screen_.name + "\ngamut=" + (screen_.gamut.Known() ? "known" : "unknown") +
                    "\nwide=" + (IsWide(screen_.gamut) ? "1" : "0") + "\nhdr=" + (screen_.hdrOn ? "on" : "off") +
                    "\nmanaged=" + (screen_.managed ? "1" : "0") + "\nbits=" + std::to_string(screen_.bits) + "\nprofile=" +
                    (screen_.profile.empty() ? "stock" : screen_.profile) + "\nroute=" + std::to_string(static_cast<int>(plan_.route)) +
                    "\ntoneMapped=" + (plan_.toneMapped ? "1" : "0") + "\nvideo=" + (clip_.video ? "1" : "0") + "\nmarked=" +
                    std::to_string(clip_.Marked()) + "\nscreenReads=" + std::to_string(reads_) + "\nmonitor=" +
                    WideToUtf8(facts_.gdiName) + "\n";
    return t + opt("icc-profile", o.iccProfile) + opt("icc-intent", o.iccIntent) + opt("target-prim", o.targetPrim) +
           opt("target-trc", o.targetTrc) + opt("gamut-mapping-mode", o.gamutMapping) + opt("dither-depth", o.ditherDepth);
}

ScreenColor::Report ScreenColor::Describe() const {
    Report r;
    // --- the file ---
    if (clip_.video) {
        std::wstring video;
        Clip clip = clip_;
        for (const Track& track : Mpv().State().tracks) {
            if (track.type != L"video" || !track.selected) continue;
            if (const wchar_t* name = CodecName(WideToUtf8(track.codec))) video = name;
            else video = track.codec;
            if (!track.codecProfile.empty()) video += (video.empty() ? L"" : L" ") + track.codecProfile;
            clip.dolbyVisionProfile = track.dolbyVisionProfile;
            break;
        }
        if (clip.width > 0 && clip.height > 0)
            video += (video.empty() ? L"" : L" · ") + std::to_wstring(clip.width) + L"×" + std::to_wstring(clip.height);
        r.file.push_back({Tr(L"Video"), video.empty() ? std::wstring(L"—") : video});
        r.file.push_back({Tr(L"Color standard"), StandardName(clip)});
        r.file.push_back({Tr(L"Range"), clip.levels == "full" ? Tr(L"Full (0–255)") : Tr(L"Limited (16–235)")});
        std::wstring depth;
        if (const int bits = BitDepth(clip.pixelFormat)) depth = Fmt(Tr(L"{0} bit"), {std::to_wstring(bits)});
        const std::string sub = Subsampling(clip.pixelFormat);
        if (!sub.empty()) depth += (depth.empty() ? L"" : L", ") + Utf8ToWide(sub);
        if (!depth.empty()) r.file.push_back({Tr(L"Depth"), depth});
        std::wstring hdr = Tr(L"None");
        if (clip.Hdr() || clip.dolbyVisionProfile > 0) {
            hdr = clip.gamma == "hlg" ? L"HLG" : L"HDR10";
            if (clip.dolbyVisionProfile > 0) hdr = Fmt(Tr(L"Dolby Vision, profile {0}"), {std::to_wstring(clip.dolbyVisionProfile)});
            if (clip.hdr10Plus) hdr += L" + HDR10+";
            if (clip.maxLuma > 0) hdr += L" · " + Fmt(Tr(L"mastering {0} nits"), {Num(clip.maxLuma)});
            if (clip.maxCll > 0) hdr += L" · MaxCLL " + Num(clip.maxCll);
            if (clip.maxFall > 0) hdr += L" · MaxFALL " + Num(clip.maxFall);
        }
        r.file.push_back({Tr(L"HDR data"), hdr});
        std::wstring marked;
        if (clip.Marked() == 4) marked = Tr(L"Yes");
        else if (clip.Marked() == 0) marked = Fmt(Tr(L"No: assumed from the frame size or the container ({0})"), {StandardName(clip)});
        else marked = Tr(L"Partly: the rest is guessed");
        r.file.push_back({Tr(L"Marked in the file"), marked});
    }

    // --- the screen ---
    r.screen.push_back({Tr(L"Screen"), screen_.name.empty() ? std::wstring(L"—") : Utf8ToWide(screen_.name)});
    std::wstring gamut = Tr(L"Unknown");
    if (screen_.gamut.Known())
        gamut = IsWide(screen_.gamut) ? Fmt(Tr(L"Wide: {0} % of DCI-P3"), {Num(Coverage(screen_.gamut, kDciP3) * 100)})
                                      : Tr(L"Standard (sRGB)");
    r.screen.push_back({Tr(L"Colors it shows"), gamut});
    std::wstring hdr;
    if (screen_.hdrOn) {
        hdr = Tr(L"On");
        if (screen_.peakNits > 0) hdr += L" · " + Fmt(Tr(L"peak {0} nits"), {Num(screen_.peakNits)});
        if (screen_.sdrWhiteNits > 0) hdr += L" · " + Fmt(Tr(L"SDR white {0} nits"), {Num(screen_.sdrWhiteNits)});
    } else {
        hdr = screen_.hdrSupported ? Tr(L"Off (the screen supports it)") : Tr(L"Not supported");
    }
    r.screen.push_back({Tr(L"HDR in Windows"), hdr});
    r.screen.push_back({Tr(L"Color managed by"),
                        screen_.hdrOn ? Tr(L"Windows (HDR)")
                        : screen_.managed ? Tr(L"Windows (automatic color management)")
                                          : Tr(L"Nobody: the screen shows what it gets")});
    r.screen.push_back({Tr(L"Screen profile"), screen_.profile.empty() ? std::wstring(Tr(L"Windows standard sRGB (not measured)"))
                                                                        : FileNameOf(Utf8ToWide(screen_.profile))});
    if (screen_.bits > 0) {
        std::wstring link = Fmt(Tr(L"{0} bit"), {std::to_wstring(screen_.bits)});
        if (plan_.ditherDepth) link += L" · " + std::wstring(Tr(L"gradients are smoothed for it"));
        r.screen.push_back({Tr(L"Link to the screen"), link});
    }

    // --- the person's own picture settings, on top of everything above ---
    std::wstring changes;  // "hue +4, saturation −10" for the decision's sentence
    for (const settings::PictureChange& c : settings::PictureChanges(Cfg())) {
        std::wstring label = c.id == "hue"          ? Tr(L"Hue")
                             : c.id == "saturation" ? Tr(L"Saturation")
                             : c.id == "contrast"   ? Tr(L"Contrast")
                             : c.id == "brightness" ? Tr(L"Brightness")
                             : c.id == "gamma"      ? Tr(L"Gamma")
                             : c.id == "grade"      ? Tr(L"Colorist grade")
                                                    : Tr(L"Input LUT");
        const bool slider = c.id != "grade" && c.id != "lut";
        const std::wstring value = !slider ? std::wstring(Tr(L"On")) : (c.value > 0 ? L"+" : L"−") + std::to_wstring(std::abs(c.value));
        r.picture.push_back({label, value});
        CharLowerBuffW(label.data(), 1);
        changes += (changes.empty() ? L"" : L", ") + label + (slider ? L" " + value : L"");
    }

    // --- the decision ---
    if (!clip_.video) {
        r.result = Tr(L"Nothing is playing.");
        return r;
    }
    switch (plan_.route) {
        case displaycolor::Route::None: break;
        case displaycolor::Route::Hdr:
            r.result = screen_.sdrWhiteNits > 0
                           ? Fmt(Tr(L"Windows HDR is on: HDR goes to the screen as it is, and SDR follows the Windows brightness slider ({0} nits)."),
                                 {Num(screen_.sdrWhiteNits)})
                           : std::wstring(Tr(L"Windows HDR is on: HDR goes to the screen as it is, and SDR follows the Windows brightness slider."));
            break;
        case displaycolor::Route::WindowsManaged:
            r.result = Tr(L"Windows manages this screen's color itself, so the player adds nothing and nothing is converted twice.");
            break;
        case displaycolor::Route::ScreenProfile:
            r.result = profileFailed_ ? std::wstring(Tr(L"The profile for this screen could not be written, so the colors go out as they are."))
                                      : std::wstring(Tr(L"The colors are converted to this screen's wide gamut, from the screen's own data."));
            break;
        case displaycolor::Route::UserProfile:
            r.result = Fmt(Tr(L"The colors are converted with the profile {0}."), {FileNameOf(Utf8ToWide(plan_.profileFile))});
            break;
        case displaycolor::Route::Plain:
            r.result = choice_.mode == Choice::Mode::Srgb ? std::wstring(Tr(L"Standard sRGB: the colors go out as they are."))
                       : choice_.mode == Choice::Mode::Profile ? std::wstring(Tr(L"There is no profile for this screen, so the colors go out as they are."))
                                                               : std::wstring(Tr(L"This screen shows sRGB as it is, so the player adds nothing."));
            break;
    }
    if (plan_.toneMapped) r.result += L" " + std::wstring(Tr(L"The file is HDR, but HDR is off in Windows, so it is converted to SDR."));
    if (profileMissing_) r.result += L" " + std::wstring(Tr(L"The profile file you chose was not found."));
    if (!changes.empty()) r.result += L" " + Fmt(Tr(L"Your picture settings change the colors: {0}."), {changes});
    return r;
}

}  // namespace app
