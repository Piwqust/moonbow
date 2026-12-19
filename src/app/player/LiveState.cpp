#include "app/player/LiveState.h"
#include "app/LoudnessScan.h"

#include "Trace.h"
#include "Util.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/player/ScreenColor.h"
#include "core/Json.h"
#include "core/SettingsSchema.h"
#include "gfx/Gpu.h"
#include "library/MediaTypes.h"
#include "ui/Controls.h"

#include <dwmapi.h>
#include <dxgi1_6.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace app {

namespace {

Player& Mpv() {
    return TheApp().player();
}

std::string Num(double v) {
    return json::FormatNumber(v);
}

// "16:9" -> 1.7777; 0 when not a ratio.
double Ratio(const std::string& s) {
    const size_t colon = s.find(':');
    if (colon == std::string::npos) return std::atof(s.c_str());
    const double a = std::atof(s.substr(0, colon).c_str()), b = std::atof(s.substr(colon + 1).c_str());
    return b > 0 ? a / b : 0;
}

constexpr const char* kPresetsKey = "player.presets";

Config& Cfg() {
    return TheApp().config();
}

// PCI vendor of the graphics card Moonbow (and mpv, on the default adapter) renders with:
// 0x10DE NVIDIA, 0x8086 Intel, 0x1002 AMD; 0 until the device exists. Asked once.
int GpuVendorId() {
    static int vendor = -1;
    if (vendor < 0) {
        IDXGIDevice* dev = gfx::Gpu::Get().DxgiDevice();
        if (!dev) return 0;
        vendor = 0;
        gfx::ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC desc{};
        if (SUCCEEDED(dev->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&desc)))
            vendor = static_cast<int>(desc.VendorId);
    }
    return vendor;
}

// Video Super Resolution flavour of that card: "nvidia", "intel" or "" when it has none.
const char* SuperResVendor() {
    const int vendor = GpuVendorId();
    if (vendor == 0x10DE) return "nvidia";
    if (vendor == 0x8086) return "intel";
    return "";
}

// True when Windows HDR is on for the monitor: its DXGI output (on any adapter, so hybrid
// laptops work too) reports the PQ colour space. Cached per monitor; ForgetDisplayHdr() clears it
// when a file starts, so a toggle in Windows settings applies from the next file.
HMONITOR g_hdrMonitor = nullptr;
int g_hdrState = -1;  // -1 unknown, 0 SDR, 1 HDR

void ForgetDisplayHdr() {
    g_hdrState = -1;
}

bool DisplayIsHdr(HMONITOR mon) {
    if (mon == g_hdrMonitor && g_hdrState >= 0) return g_hdrState == 1;
    g_hdrMonitor = mon;
    g_hdrState = 0;
    IDXGIDevice* dev = gfx::Gpu::Get().DxgiDevice();
    gfx::ComPtr<IDXGIAdapter> own;
    gfx::ComPtr<IDXGIFactory1> factory;
    if (!dev || FAILED(dev->GetAdapter(&own)) || FAILED(own->GetParent(IID_PPV_ARGS(&factory)))) return false;
    gfx::ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++a) {
        gfx::ComPtr<IDXGIOutput> out;
        for (UINT o = 0; adapter->EnumOutputs(o, out.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++o) {
            gfx::ComPtr<IDXGIOutput6> out6;
            DXGI_OUTPUT_DESC1 desc{};
            if (SUCCEEDED(out.As(&out6)) && SUCCEEDED(out6->GetDesc1(&desc)) && desc.Monitor == mon) {
                g_hdrState = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ? 1 : 0;
                return g_hdrState == 1;
            }
        }
    }
    return false;
}

HMONITOR VideoMonitor() {
    MainWindow* w = TheApp().main();
    return w ? MonitorFromWindow(w->Hwnd(), MONITOR_DEFAULTTONEAREST) : nullptr;
}

// The config's vf chain: "@moonbow:lavfi=[...]" with the CPU filters the user picked (a
// deinterlacing method, deblocking...), empty when none.
std::string ConfigVf() {
    for (const auto& [name, value] : MpvOptionFor(Cfg(), "performance.postprocessing"))
        if (name == "vf") return value;
    return {};
}

bool ConfigCpuFilters() {
    return !ConfigVf().empty();
}

// The decoder hands out frames in RAM (copy-back or software decoding), or there is no video.
// hwdec-current is empty while mpv re-creates the decoder after an hwdec change: not yet.
bool FramesInRam() {
    const PlayerState& s = Mpv().State();
    const std::wstring& h = s.hwdec;
    if (h.empty()) return !s.fileLoaded || !s.hasVideo;
    return h == L"no" || (h.size() > 5 && h.compare(h.size() - 5, 5, L"-copy") == 0);
}

// The configured hwdec (performance.hwdec) as mpv gets it.
std::string ConfigHwdec() {
    for (const auto& [name, value] : MpvOptionFor(Cfg(), "performance.hwdec"))
        if (name == "hwdec") return value;
    return settings::kAutoHwdec;
}

// --- per-file settings: the values a file opens with when nothing is stored for it ------------

// What a setting maps to for one mpv option, or `fallback`.
std::string ConfigOption(const char* key, const char* option, const char* fallback) {
    for (const auto& [name, value] : MpvOptionFor(Cfg(), key))
        if (name == option) return value;
    return fallback;
}

double DefaultSpeed() {
    const double s = Cfg().GetDouble("playback.speed");
    return s > 0 ? s : 1.0;
}

double DefaultSubPos() {
    return Cfg().GetDouble("subtitles.position");
}

// The track a file opens with when nothing is stored for it; "no" when Settings turn it off.
std::string ConfigAid() {
    return ConfigOption("playback.audioTrack", "aid", "auto");
}

std::string ConfigSid() {
    return ConfigOption("playback.subtitleTrack", "sid", "auto");
}

std::string DefaultDeinterlace() {
    return ConfigOption("video.deinterlace", "deinterlace", "no");
}

// video-zoom of a LiveState zoom mode.
double ModeZoom(const std::string& mode) {
    if (mode == "quarter") return -2;
    if (mode == "half") return -1;
    if (mode == "double") return 1;
    return 0;
}

// A zoom mode as mpv options. None outlives its file: video-zoom and video-unscaled are reset by mpv
// (Player.cpp), the other two are set as file-local options.
std::vector<std::pair<std::string, std::string>> ZoomModeOptions(const std::string& mode) {
    const bool unscaled = mode == "quarter" || mode == "half" || mode == "original" || mode == "double";
    const bool whole = mode == "stretch" || mode == "360";
    return {{"video-unscaled", unscaled ? "yes" : "no"},
            {"panscan", mode == "fill" ? "1" : "0"},
            {"keepaspect", whole ? "no" : ConfigOption("video.keepAspect", "keepaspect", "yes")},
            {"video-zoom", Num(ModeZoom(mode))}};
}

// Runs `step` on the UI thread once per screen refresh until it says false. The interface is not drawn for it.
void EachRefresh(std::function<bool()> step) {
    struct State {
        std::atomic<bool> run{true}, posted{false};
    };
    std::thread([s = std::make_shared<State>(), post = TheApp().UiPoster(), step = std::move(step)] {
        while (s->run) {
            if (FAILED(DwmFlush())) Sleep(8);
            if (!s->posted.exchange(true)) post([s, step] {
                s->posted = false;
                if (s->run && !step()) s->run = false;
            });
        }
    }).detach();
}

bool ExcludedFromMemory(const std::wstring& path) {
    return TheApp().history().IsExcluded(path);
}

// Settings whose mpv mapping rewrites a whole filter chain ("vf", "af"), dropping Moonbow's
// labelled filters in it.
bool Rewrites(const std::string& key, const char* chain) {
    const settings::Item* item = settings::FindItem(key);
    if (!item) return false;
    for (const settings::MpvMap& m : item->mpv)
        if (m.option == chain) return true;
    return false;
}

}  // namespace

LiveState& LiveState::Get() {
    static LiveState s;
    return s;
}

LiveState::LiveState() {
    playerConn_ = Connect(TheApp().playerChanged, [this](unsigned m) {
        if (!started_ && Mpv().Ready()) Start();
        // Crop goes back to its setting for every file.
        static std::wstring lastPath;
        if ((m & kChangeFile) && Mpv().State().path != lastPath) {
            lastPath = Mpv().State().path;
            LoadCropSetting();
            ApplyCrop();
        }
        if ((m & kChangeFile) && Mpv().FileSettled() && Mpv().State().loadSerial != fileSerial_) BeginFile(true);
        if (fileOpen_ && (m & kChangeTracks)) {
            if (trackFixPending_) FixTracks();
            ScheduleCapture();
        }
        if (fileOpen_ && (m & kChangeState) && Mpv().State().speed != lastSpeed_) {
            lastSpeed_ = Mpv().State().speed;
            ScheduleCapture();
        }
        // hwdec-current and the HDR flag arrive as state changes.
        if (m & kChangeFile) ForgetDisplayHdr();
        if (vfPending_ && (m & (kChangeState | kChangeFile)) && FramesInRam()) ApplyVideoFilters();
        if (m & (kChangeState | kChangeFile)) ApplyUpscaler();
    });
    LoadCropSetting();
    // App leaves vf to us (ApplyVideoFilters); it writes the whole af chain, so put ours back on top.
    configToken_ = TheApp().config().Subscribe("", [this](const std::string& key) {
        if (Rewrites(key, "vf")) ApplyVideoFilters();
        if (key == "performance.hwdec") ApplyHwdec();
        if (Rewrites(key, "hwdec-extra-frames")) ApplyExtraFrames();
        if (key.rfind("video.crop", 0) == 0) {
            LoadCropSetting();
            ApplyCrop();
            Notify();
        }
        if (key == "video.superResolution" || key == "video.trueHdr" || key == "video.amdFrameRate") {
            ApplyUpscaler();
            Notify();
        }
        if (Rewrites(key, "af")) ApplyAudioFilters();
        if (key == "playback.perFile" || key == "playback.perFileAll") {
            Mpv().confirmTracks = FileSettingsOn();
            // From now on for the playing file too (what it opened with is its starting point).
            if (Mpv().FileSettled()) BeginFile(false);
        }
    });
    Player& p = Mpv();
    p.confirmTracks = FileSettingsOn();
    p.fileOptions = [this](const std::wstring& path) { return FileOptionsFor(path); };
    p.beforeLeave = [this] { LeaveFile(); };
    TheApp().history().onCleared = [this] { ForgetAllFileSettings(); };
    // A full store (5000 files) takes ~9 ms to parse: read it while mpv starts, not in the first Open.
    if (FileSettingsOn())
        loader_ = std::thread([this] {
            Trace("file settings load");
            store_.Load();
            Trace("file settings loaded");
        });
}

LiveState::~LiveState() {
    if (loader_.joinable()) loader_.join();
    FlushFileSettings();
}

void LiveState::LoadCropSetting() {
    const Config& c = Cfg();
    crop = c.GetString("video.crop");
    if (crop.empty()) crop = "none";
    cropT = c.GetDouble("video.cropTop");
    cropB = c.GetDouble("video.cropBottom");
    cropL = c.GetDouble("video.cropLeft");
    cropR = c.GetDouble("video.cropRight");
}

void LiveState::Start() {
    if (started_ || !Mpv().Ready()) return;
    started_ = true;
    // Player started mpv with the copy-back variant when the config has CPU filters, and with the
    // schema's hwdec-extra-frames.
    appliedHwdec_ = ConfigCpuFilters() ? Player::CopyBackHwdec(ConfigHwdec()) : ConfigHwdec();
    appliedExtraFrames_ = settings::HwdecExtraFrames(Cfg(), DefaultDeinterlace() != "no");
    ObserveAll();
    ScreenColor::Get().Start();
}

void LiveState::SetVideoOff(bool off) {
    Player& p = Mpv();
    if (!p.Ready()) return;
    const PlayerState& s = p.State();
    // Back on shortly before the end: a file held on its last frame (keep-open) whose video comes
    // back only then no longer counts as ended, and Play would not start it over.
    const bool ending = !s.eof && s.duration > 0 && s.duration - s.position < 3 * std::max(1.0, s.speed);
    off = off && !v_.recording && !ending;  // a recording takes the video too
    if (videoOff_ && s.loadSerial != offSerial_) videoOff_ = false;  // the new file's video is on
    if (off == videoOff_) return;
    if (!off) {
        videoOff_ = false;
        for (const Track& t : s.tracks)
            if (t.type == L"video" && t.selected) return;  // another track was picked meanwhile
        p.ApplySetting("file-local-options/vid", std::to_string(offVid_));
        return;
    }
    if (!s.fileLoaded || !s.hasVideo || s.eof) return;
    int64_t video = 0;
    bool sound = false;
    for (const Track& t : s.tracks) {
        if (!t.selected) continue;
        if (t.type == L"video") video = t.id;
        if (t.type == L"audio") sound = true;
    }
    if (video <= 0 || !sound) return;  // without sound the file would end at once
    videoOff_ = true;
    offVid_ = video;
    offSerial_ = s.loadSerial;
    // For this file only (and not the user's track choice): the next one opens as usual, so a
    // video without sound still plays.
    p.ApplySetting("file-local-options/vid", "no");
}

void LiveState::ApplyExtraFrames() {
    if (!started_ || !Mpv().Ready()) return;
    const std::string frames = settings::HwdecExtraFrames(Cfg(), deinterlace != "no");
    if (frames == appliedExtraFrames_) return;
    appliedExtraFrames_ = frames;
    Mpv().SetProperty("hwdec-extra-frames", frames);
}

void LiveState::Notify() {
    ScheduleCapture();
    Repaint();
}

void LiveState::Repaint() {
    // Several properties arrive in one ProcessEvents batch; repaint once.
    if (notifyPosted_) return;
    MainWindow* w = TheApp().main();
    if (!w) {
        changed.Emit();
        return;
    }
    notifyPosted_ = true;
    w->Post([this] {
        notifyPosted_ = false;
        changed.Emit();
    });
}

void LiveState::ObserveAll() {
    Player& p = Mpv();
    auto num = [this, &p](const char* name, double LiveValues::*field) {
        p.Observe(name, MPV_FORMAT_DOUBLE, [this, field](const mpv_event_property& e) {
            if (e.format == MPV_FORMAT_DOUBLE && e.data) v_.*field = *static_cast<double*>(e.data);
            Notify();
        });
    };
    num("audio-delay", &LiveValues::audioDelay);
    num("sub-delay", &LiveValues::subDelay);
    num("sub-scale", &LiveValues::subScale);
    num("sub-pos", &LiveValues::subPos);
    num("sub-speed", &LiveValues::subSpeed);
    num("pitch", &LiveValues::pitch);
    num("brightness", &LiveValues::brightness);
    num("contrast", &LiveValues::contrast);
    num("saturation", &LiveValues::saturation);
    num("gamma", &LiveValues::gamma);
    num("hue", &LiveValues::hue);
    num("video-rotate", &LiveValues::rotate);
    for (const auto& [name, field] : {std::pair{"video-zoom", &LiveValues::zoom}, {"video-pan-x", &LiveValues::panX}, {"video-pan-y", &LiveValues::panY}})
        p.Observe(name, MPV_FORMAT_DOUBLE, [this, field](const mpv_event_property& e) {
            if (e.format == MPV_FORMAT_DOUBLE && e.data) v_.*field = *static_cast<double*>(e.data);
            if (!moving_) Notify();  // the panels and the file's memory hear of a move once, at its end
        });
    num("video-aspect-override", &LiveValues::aspectOverride);
    // mpv clears it when the file changes or closes (reset-on-next-file).
    p.Observe("stream-record", MPV_FORMAT_STRING, [this](const mpv_event_property& e) {
        const char* s = e.format == MPV_FORMAT_STRING && e.data ? *static_cast<char**>(e.data) : nullptr;
        v_.recording = s && *s;
        Notify();
    });
    // The Video tab's Deinterlace follows mpv, also when the D key cycles it.
    p.Observe("deinterlace", MPV_FORMAT_STRING, [this](const mpv_event_property& e) {
        if (e.format != MPV_FORMAT_STRING || !e.data) return;
        const char* s = *static_cast<char**>(e.data);
        if (!s || deinterlace == s) return;
        deinterlace = s;
        ApplyExtraFrames();
        Notify();
    });
    auto ab = [this, &p](const char* name, double LiveValues::*field) {
        p.Observe(name, MPV_FORMAT_STRING, [this, field](const mpv_event_property& e) {
            double v = NAN;
            if (e.format == MPV_FORMAT_STRING && e.data) {
                const char* s = *static_cast<char**>(e.data);
                if (s && std::strcmp(s, "no") != 0) v = std::atof(s);
            }
            v_.*field = v;
            Notify();
        });
    };
    ab("ab-loop-a", &LiveValues::abA);
    ab("ab-loop-b", &LiveValues::abB);
    p.Observe("secondary-sid", MPV_FORMAT_STRING, [this](const mpv_event_property& e) {
        int64_t id = 0;
        if (e.format == MPV_FORMAT_STRING && e.data) {
            const char* s = *static_cast<char**>(e.data);
            if (s) id = std::atoll(s);
        }
        v_.secondarySid = id;
        Notify();
    });
    p.Observe("sub-visibility", MPV_FORMAT_FLAG, [this](const mpv_event_property& e) {
        if (e.format == MPV_FORMAT_FLAG && e.data) v_.subVisible = *static_cast<int*>(e.data) != 0;
        Notify();
    });
    // Decoded frame size: crop rectangles and the upscaler's factor are computed from it.
    auto size = [this, &p](const char* name, int64_t LiveState::*field) {
        p.Observe(name, MPV_FORMAT_INT64, [this, field](const mpv_event_property& e) {
            const int64_t v = e.format == MPV_FORMAT_INT64 && e.data ? *static_cast<int64_t*>(e.data) : 0;
            if (this->*field == v) return;
            this->*field = v;
            ApplyUpscaler();
            ApplyCrop();
        });
    };
    size("video-params/w", &LiveState::srcW_);
    size("video-params/h", &LiveState::srcH_);
    // Size after the filters (the upscaler changes it): where video-crop's rectangle lives.
    auto outSize = [this, &p](const char* name, int64_t LiveState::*field) {
        p.Observe(name, MPV_FORMAT_INT64, [this, field](const mpv_event_property& e) {
            const int64_t v = e.format == MPV_FORMAT_INT64 && e.data ? *static_cast<int64_t*>(e.data) : 0;
            if (this->*field == v) return;
            this->*field = v;
            ApplyCrop();
        });
    };
    outSize("video-out-params/w", &LiveState::outW_);
    outSize("video-out-params/h", &LiveState::outH_);
    // The video area in pixels: the upscaler's target. Window drags send a stream of sizes, and
    // every new factor rebuilds mpv's filter chain, so wait until the size settles.
    p.Observe("osd-dimensions", MPV_FORMAT_NODE, [this](const mpv_event_property& e) {
        const mpv_node* n = e.format == MPV_FORMAT_NODE ? static_cast<const mpv_node*>(e.data) : nullptr;
        int64_t w = 0, h = 0, ml = 0, mr = 0, mt = 0, mb = 0;  // the margins are negative for a picture larger than the area
        if (n && n->format == MPV_FORMAT_NODE_MAP)
            for (int i = 0; i < n->u.list->num; ++i) {
                const mpv_node& v = n->u.list->values[i];
                if (v.format != MPV_FORMAT_INT64) continue;
                const std::pair<const char*, int64_t*> fields[] = {{"w", &w},   {"h", &h},   {"ml", &ml},
                                                                   {"mr", &mr}, {"mt", &mt}, {"mb", &mb}};
                for (const auto& [key, to] : fields)
                    if (std::strcmp(n->u.list->keys[i], key) == 0) *to = v.u.int64;
            }
        shownW_ = static_cast<double>(w - ml - mr), shownH_ = static_cast<double>(h - mt - mb);
        if (w == areaW_ && h == areaH_) return;
        const bool first = areaW_ <= 0 || areaH_ <= 0;  // the video window just came up
        areaW_ = w, areaH_ = h;
        MainWindow* win = TheApp().main();
        if (!win || !Cfg().GetBool("video.superResolution")) return;
        if (areaTimer_) win->CancelTimer(areaTimer_);
        areaTimer_ = 0;
        if (first) {
            ApplyUpscaler();
            return;
        }
        areaTimer_ = win->StartTimer(300, [this] {
            areaTimer_ = 0;
            ApplyUpscaler();
        });
    });
    // A DVD or Blu-ray menu: the arrows, Enter and clicks go to its buttons (MainWindow, PlayerView).
    p.Observe("disc-menu-active", MPV_FORMAT_FLAG, [this](const mpv_event_property& e) {
        const bool on = e.format == MPV_FORMAT_FLAG && e.data && *static_cast<int*>(e.data) != 0;
        if (on == v_.discMenu) return;
        v_.discMenu = on;
        Notify();
    });
    p.Observe("audio-device", MPV_FORMAT_STRING, [this](const mpv_event_property& e) {
        if (e.format == MPV_FORMAT_STRING && e.data) {
            const char* s = *static_cast<char**>(e.data);
            v_.audioDevice = s ? s : "auto";
        }
        Notify();
    });
    RefreshDevices();
}

void LiveState::RefreshDevices() {
    if (!started_) return;
    Player& p = Mpv();
    if (deviceObserver_) p.Unobserve(deviceObserver_);
    // Node properties arrive as JSON text when observed as strings.
    deviceObserver_ = p.Observe("audio-device-list", MPV_FORMAT_STRING, [this](const mpv_event_property& e) {
        if (e.format != MPV_FORMAT_STRING || !e.data) return;
        const char* s = *static_cast<char**>(e.data);
        if (!s) return;
        auto doc = json::Parse(s);
        if (!doc || !doc->IsArray()) return;
        v_.devices.clear();
        for (const json::Value& d : doc->AsArray()) {
            AudioDevice dev{d.GetString("name"), d.GetWString("description")};
            if (!dev.name.empty()) v_.devices.push_back(std::move(dev));
        }
        Notify();
    });
}

// --- video --------------------------------------------------------------------------------

// The whole vf chain is set here (App leaves "vf" to us): the config's CPU filters, then flip
// and colour effects, then the upscaler. A lavfi filter that gets a zero-copy d3d11 frame fails
// for good ("Disabling filter ... because it has failed"), so CPU filters go in only after
// hwdec-current reports frames in RAM; the playerChanged handler retries until then.
void LiveState::ApplyVideoFilters(bool force) {
    if (!Mpv().Ready()) return;
    std::string chain = ConfigVf();
    auto add = [&chain](const std::string& f) { chain += (chain.empty() ? "" : ",") + f; };
    if (flip == 1) add("@lflip:hflip");
    if (flip == 2) add("@lflip:vflip");
    std::string fx;
    if (negate) fx = "negate";
    if (grayscale) fx += std::string(fx.empty() ? "" : ",") + "hue=s=0";
    if (denoise) fx = "hqdn3d" + std::string(fx.empty() ? "" : ",") + fx;
    if (!fx.empty()) add("@lfx:lavfi=[" + fx + "]");
    if (!chain.empty()) {
        ApplyUpscaler();  // d3d11vpp takes D3D11 frames only: out before the frames move to RAM
        ApplyHwdec();
    }
    vfPending_ = !chain.empty() && !force && !FramesInRam();
    MainWindow* win = TheApp().main();
    if (vfPending_) {
        // The decoder normally reports copy-back within ~10 ms; never leave the filters out for good.
        if (!vfTimer_ && win) vfTimer_ = win->StartTimer(1000, [this] {
            vfTimer_ = 0;
            if (vfPending_) ApplyVideoFilters(true);
        });
        return;
    }
    if (vfTimer_ && win) win->CancelTimer(vfTimer_);
    vfTimer_ = 0;
    if (chain.empty()) {
        // Filters out first, then back to zero-copy and the upscaler. The upscaler's and AMD's
        // frame-rate filter stay: this sets the whole chain, and dropping one it still thought was
        // there lost it for good.
        Mpv().SetProperty("vf", srFilter_ + (srFilter_.empty() || frcFilter_.empty() ? "" : ",") + frcFilter_);
        ApplyHwdec();
        ApplyUpscaler();
        return;
    }
    Mpv().SetProperty("vf", chain);
}

bool LiveState::CpuFilters() const {
    return ConfigCpuFilters() || flip != 0 || negate || grayscale || denoise;
}

// lavfi filters take frames in RAM. On zero-copy d3d11 frames mpv can't convert them, drops the
// filter ("Disabling filter ... because it has failed") and plays on unfiltered, so decoding
// copies frames back while one is on, and returns to zero-copy when the last one goes.
void LiveState::ApplyHwdec() {
    if (!started_ || !Mpv().Ready()) return;
    std::string hwdec = ConfigHwdec();
    if (CpuFilters()) hwdec = Player::CopyBackHwdec(hwdec);
    if (hwdec == appliedHwdec_) return;
    appliedHwdec_ = hwdec;
    Mpv().SetProperty("hwdec", hwdec);
}

// AI upscaling: mpv's d3d11vpp filter with the vendor's Video Super Resolution, scaling the
// decoded frames on the GPU to about the size they are shown at (the video area, the whole
// screen in fullscreen), so the renderer only fine-tunes. It
// takes D3D11 frames only, so it waits for zero-copy d3d11va decoding and steps aside while a
// CPU filter is on (frames are in RAM then). RTX Video HDR rides on the same filter.
void LiveState::ApplyUpscaler() {
    if (!Mpv().Ready()) return;
    const PlayerState& s = Mpv().State();
    const Config& c = Cfg();
    const bool sr = c.GetBool("video.superResolution"), trueHdr = c.GetBool("video.trueHdr");
    std::string want;
    if ((sr || trueHdr) && s.fileLoaded && s.hasVideo && s.hwdec == L"d3d11va" && srcW_ > 0 && srcH_ > 0 &&
        !CpuFilters()) {
        const std::string vendor = SuperResVendor();
        std::string args;
        const HMONITOR mon = VideoMonitor();
        // Until mpv reports the video area (its window comes up with the first frame) the
        // target is unknown; the osd-dimensions observer applies the filter then.
        const double aw = static_cast<double>(areaW_), ah = static_cast<double>(areaH_);
        if (sr && !vendor.empty() && aw > 0 && ah > 0) {
            // The height the picture gets when fitted into the area at its display aspect.
            const double sw = static_cast<double>(srcW_), sh = static_cast<double>(srcH_);
            const double dar = s.videoW > 0 && s.videoH > 0 ? static_cast<double>(s.videoW) / static_cast<double>(s.videoH)
                                                            : sw / sh;
            const double shownH = std::min(ah, aw / dar);
            // In 0.05 steps, rounded up: small resizes keep the filter, and the picture is never
            // enlarged again after the AI pass, only scaled down a little.
            const double f = std::min(4.0, std::ceil(shownH / sh * 20 - 1e-6) / 20);
            // Below ~1.2x the renderer's own scaler is as good and the extra pass isn't worth it.
            if (f >= 1.2) {
                args = "scale=" + Num(f) + ":scaling-mode=" + vendor;
            }
        }
        // On an SDR screen the HDR output would only be tone-mapped back: a wasted GPU pass.
        if (trueHdr && vendor == "nvidia" && !s.hdr && mon && DisplayIsHdr(mon))
            args += std::string(args.empty() ? "" : ":") + "nvidia-true-hdr";
        if (!args.empty()) want = "@lsr:d3d11vpp=" + args;
    }
    if (want != srFilter_) {
        if (!srFilter_.empty()) Mpv().Command({"vf", "remove", "@lsr"});
        if (!want.empty()) Mpv().Command({"vf", "add", want});
        srFilter_ = want;
    }
    // AMD Fluid Motion Video: AMF computes a frame between each two on Radeon graphics (mpv's
    // amf_frc filter). Like d3d11vpp it takes D3D11 frames only.
    std::string frc;
    if (c.GetBool("video.amdFrameRate") && s.fileLoaded && s.hasVideo && s.hwdec == L"d3d11va" && !CpuFilters() &&
        GpuVendorId() == 0x1002)
        frc = "@lfrc:amf_frc";
    if (frc != frcFilter_) {
        if (!frcFilter_.empty()) Mpv().Command({"vf", "remove", "@lfrc"});
        if (!frc.empty()) Mpv().Command({"vf", "add", frc});
        frcFilter_ = frc;
    }
}

std::wstring LiveState::UpscalerStatus() const {
    const Config& c = Cfg();
    const bool sr = c.GetBool("video.superResolution"), trueHdr = c.GetBool("video.trueHdr");
    if ((!sr && !trueHdr) || !srFilter_.empty()) return {};
    const PlayerState& s = Mpv().State();
    if (!s.fileLoaded || !s.hasVideo) return {};
    const std::string vendor = SuperResVendor();
    if (vendor.empty() || (!sr && vendor != "nvidia")) return Tr(L"Not supported by this graphics card");
    if (s.hwdec != L"d3d11va") return Tr(L"Needs Direct3D 11 hardware decoding");
    if (CpuFilters()) return Tr(L"Off while CPU filters are on");
    if (!sr && s.hdr) return Tr(L"The video is already HDR");
    if (!sr && !DisplayIsHdr(VideoMonitor())) return Tr(L"Needs HDR turned on in Windows");
    return Tr(L"The video already matches the screen");
}

void LiveState::SetFlip(int f) {
    flip = f;
    ApplyVideoFilters();
    Notify();
}

void LiveState::SetColorFx(bool n, bool g, bool d) {
    negate = n;
    grayscale = g;
    denoise = d;
    ApplyVideoFilters();
    Notify();
}

void LiveState::SetRecording(const std::wstring& file) {
    v_.recording = !file.empty();
    Mpv().SetRecording(file);
}

void LiveState::SetZoomMode(const std::string& mode) {
    zoomMode = mode;
    for (const auto& [name, value] : ZoomModeOptions(mode)) Mpv().ApplySetting("file-local-options/" + name, value);
    for (const char* pan : {"video-pan-x", "video-pan-y"}) Mpv().SetProperty(pan, 0.0);
    EndMove(false);
    ApplyLook(mode == "360" ? std::optional<video::Look>(video::Look{}) : std::nullopt);
    Notify();
}

void LiveState::ApplyLook(const std::optional<video::Look>& look) {
    if (!look && !look_) return;
    look_ = look;
    settings::SetLook(look);
    for (const auto& [name, value] : MpvOptionFor(Cfg(), "video.sharpen"))  // maps both shader options
        if (name != "vf") Mpv().ApplySetting(name, value);
}

bool LiveState::PictureMovable() const {
    const double w = static_cast<double>(areaW_), h = static_cast<double>(areaH_);
    return look_ || (Mpv().State().hasVideo && w > 0 && video::PictureBox{shownW_, shownH_, w, h}.Larger());
}

video::PictureBox LiveState::MovedBox() const {
    const double k = std::exp2(move_.zoom);
    return {fitW_ * k, fitH_ * k, static_cast<double>(areaW_), static_cast<double>(areaH_)};
}

void LiveState::BeginMove() {
    if (moving_) return;
    moving_ = true;
    move_ = {v_.zoom, v_.panX, v_.panY};
    fitW_ = shownW_ / std::exp2(v_.zoom), fitH_ = shownH_ / std::exp2(v_.zoom);
    zoomLeft_ = 0;
    movedAt_ = ui::AnimFloat::Now();
    // mpv draws a playing video anew only with its next frame, 24 times a second in a film. Timed by the screen it
    // does with every refresh.
    if (ConfigOption("video.smoothMotion", "video-sync", "audio") == "audio") Mpv().ApplySetting("video-sync", "display-vdrop");
    EachRefresh([this, run = ++moveRun_] { return run == moveRun_ && MoveStep(); });
}

double LiveState::ZoomPictureAt(double delta, double x, double y) {
    BeginMove();
    if (zoomLeft_ == 0) movedAt_ = ui::AnimFloat::Now();
    zoomX_ = x, zoomY_ = y;
    if (look_) {
        const double to = video::ZoomLook(*look_, zoomLeft_ + delta).fov;
        zoomLeft_ = std::log2(look_->fov / to);
        return video::Look{}.fov / to;
    }
    SwapScaler(true);
    const double to = video::ClampZoom(move_.zoom + zoomLeft_ + delta);
    zoomLeft_ = to - move_.zoom;
    return std::exp2(to);
}

void LiveState::DragPicture(double dx, double dy) {
    BeginMove();
    if (look_)
        look_ = video::DragLook(*look_, dx, dy, static_cast<double>(areaH_));
    else
        move_ = video::DragPicture(move_, dx, dy, MovedBox());
    moved_ = true;
}

bool LiveState::MoveStep() {
    const double now = ui::AnimFloat::Now();
    if (zoomLeft_ != 0) {
        const double step = ui::AnimFloat::ReducedMotion() ? zoomLeft_ : video::GlideStep(zoomLeft_, now - movedAt_);
        zoomLeft_ -= step;
        if (look_)
            look_ = video::ZoomLook(*look_, step);
        else
            move_ = video::ZoomPicture(move_, step, zoomX_, zoomY_, MovedBox());
        moved_ = true;
    }
    if (!moved_) {
        if (now - movedAt_ < 300) return true;
        EndMove(true);
        return false;
    }
    moved_ = false;
    movedAt_ = now;
    if (look_) {
        ApplyLook(video::Look(*look_));
        return true;
    }
    Mpv().SetProperty("video-pan-x", move_.panX);
    Mpv().SetProperty("video-pan-y", move_.panY);
    Mpv().SetProperty("video-zoom", move_.zoom);
    return true;
}

// `here`: the picture stays where it was moved to; else it was put somewhere else (a zoom mode, a new file).
void LiveState::EndMove(bool here) {
    ++moveRun_;
    const bool was = std::exchange(moving_, false);
    moved_ = false;
    if (was && ConfigOption("video.smoothMotion", "video-sync", "audio") == "audio") Mpv().ApplySetting("video-sync", "audio");
    if (!here || std::abs(move_.zoom - ModeZoom(zoomMode)) < 1e-3) SwapScaler(false);
    if (was) Notify();
}

// The round (ewa) scalers of the High quality are a shader for one scale: every step of a zoom would wait up to
// 0.7 s for its own. While the picture is zoomed by hand a separable one of the same sharpness draws all scales.
void LiveState::SwapScaler(bool steady) {
    if (steady == steadyScaler_) return;
    const std::string own = ConfigOption("video.upscaler", "scale", "lanczos");
    if (steady && own.rfind("ewa_", 0) != 0) return;
    steadyScaler_ = steady;
    Mpv().ApplySetting("scale", steady ? "lanczos" : own);
}

void LiveState::SetAspect(const std::string& a) {
    aspect = a;
    Mpv().SetProperty("video-aspect-override", a == "auto" ? std::string("no") : a);
    Notify();
}

void LiveState::SetCrop(const std::string& c) {
    crop = c;
    ApplyCrop();
    Notify();
}

void LiveState::ApplyCrop() {
    if (!Mpv().Ready()) return;
    // Source pixels; ratios are of the stored frame (anamorphic video crops its stored shape).
    const double w = static_cast<double>(srcW_), h = static_cast<double>(srcH_);
    double cw = 0, ch = 0, x = 0, y = 0;  // cw == 0: no crop
    if (w > 0 && h > 0) {
        if (crop == "custom") {
            if ((cropL + cropR + cropT + cropB) > 0 && w - cropL - cropR > 16 && h - cropT - cropB > 16) {
                cw = w - cropL - cropR, ch = h - cropT - cropB;
                x = cropL, y = cropT;
            }
        } else if (crop != "none") {
            const double r = Ratio(crop);
            if (r > 0) {
                cw = w, ch = std::round(w / r);
                if (ch > h) {
                    ch = h;
                    cw = std::round(h * r);
                }
                x = std::round((w - cw) / 2), y = std::round((h - ch) / 2);
            }
        }
    }
    std::string value = "0x0+0+0";
    if (cw > 0) {
        // video-crop applies to the filter chain's output; the upscaler's d3d11vpp enlarges the
        // frame on the way, so map the rectangle onto the size that actually reaches the renderer.
        // mpv drops a rectangle that doesn't fit the current frame, and the out-params observer
        // brings it back once the new size arrives.
        const double ow = outW_ > 0 ? static_cast<double>(outW_) : w, oh = outH_ > 0 ? static_cast<double>(outH_) : h;
        const double sx = ow / w, sy = oh / h;
        x = std::round(x * sx), y = std::round(y * sy);
        cw = std::min(std::round(cw * sx), ow - x), ch = std::min(std::round(ch * sy), oh - y);
        value = Num(cw) + "x" + Num(ch) + "+" + Num(x) + "+" + Num(y);
    }
    if (value == appliedCrop_) return;
    appliedCrop_ = value;
    Mpv().SetProperty("video-crop", value);
}

void LiveState::SetDeinterlace(const std::string& d) {
    deinterlace = d;
    ApplyExtraFrames();  // the observer sees no change then
    Mpv().SetProperty("deinterlace", d);
    Notify();
}

// D: between the default and its opposite, so pressing it twice leaves nothing stored for the
// file (mpv's own cycle went on through all three values).
const std::string& LiveState::ToggleDeinterlace() {
    const std::string def = DefaultDeinterlace();
    SetDeinterlace(deinterlace != def ? def : def == "no" ? "yes" : "no");
    return deinterlace;
}

void LiveState::ResetPicture() {
    for (const char* name : {"brightness", "contrast", "saturation", "gamma", "hue"}) Mpv().SetProperty(name, 0.0);
    SetColorFx(false, false, false);
}

// --- audio / subtitles ----------------------------------------------------------------------

void LiveState::ApplyAudioFilters() {
    if (!Mpv().Ready()) return;
    Mpv().Command({"af", "remove", "@lstereo"});
    std::string pan;
    if (stereoMode == "mono") pan = "pan=stereo|c0=0.5*c0+0.5*c1|c1=0.5*c0+0.5*c1";
    if (stereoMode == "reverse") pan = "pan=stereo|c0=c1|c1=c0";
    if (stereoMode == "left") pan = "pan=stereo|c0=c0|c1=c0";
    if (stereoMode == "right") pan = "pan=stereo|c0=c1|c1=c1";
    if (!pan.empty()) Mpv().Command({"af", "add", "@lstereo:lavfi=[" + pan + "]"});
}

void LiveState::SetStereoMode(const std::string& m) {
    stereoMode = m;
    ApplyAudioFilters();
    Notify();
}

void LiveState::SetSubBackground(bool on) {
    subBackground = on;
    Mpv().SetProperty("sub-border-style", std::string(on ? "background-box" : "outline-and-shadow"));
    Mpv().SetProperty("sub-back-color", std::string(on ? "#99000000" : "#00000000"));
    Notify();
}

// --- playback -------------------------------------------------------------------------------

void LiveState::SetSleepTimer(int minutes) {
    MainWindow* w = TheApp().main();
    if (!w) return;
    if (sleepTimer_) w->CancelTimer(sleepTimer_);
    sleepTimer_ = 0;
    sleepMinutes = minutes;
    if (minutes > 0) {
        sleepTimer_ = w->StartTimer(static_cast<UINT>(minutes) * 60000u, [this, w] {
            sleepTimer_ = 0;
            sleepMinutes = 0;
            Mpv().SetPause(true);
            ui::ShowToast(w, Tr(L"Sleep timer: playback paused"), "recent", 2500);
            Notify();
        });
    }
    Notify();
}

void LiveState::SetAfterFile(const std::string& what, bool queueNext) {
    afterFile = what;
    const bool on = !what.empty();
    // Nothing is queued in mpv while this is on, so keep-open stops at the end of the file, after
    // its last sound (App::OnPlaybackEnded). A pause a little before the end cut that sound off.
    // Repeat One is mpv's loop-file, which never reaches the end: off for this file meanwhile. Not
    // put back once the item has ended (queueNext off): at its end it would start the file over.
    Player& p = Mpv();
    if (p.Ready() && (on || queueNext))
        for (const auto& [name, value] : MpvOptionFor(Cfg(), "playback.repeat"))
            if (name == "loop-file") p.ApplySetting("file-local-options/loop-file", on ? "no" : value);
    if (queueNext) TheApp().SyncNextInPlayer();  // no gapless move to the next item while this is on
    Notify();
}

// --- presets --------------------------------------------------------------------------------

std::vector<LiveState::Preset> LiveState::Presets() const {
    std::vector<Preset> out;
    auto doc = json::Parse(TheApp().UiValue(kPresetsKey, "[]"));
    if (!doc || !doc->IsArray()) return out;
    for (const json::Value& v : doc->AsArray()) {
        const json::Value* values = v.Find("values");
        out.push_back({v.GetWString("name"), values ? json::Serialize(*values) : "{}"});
    }
    return out;
}

void LiveState::SavePreset(const std::wstring& name) {
    const PlayerState& s = Mpv().State();
    json::Value values = json::Value::MakeObject();
    values.Set("speed", s.speed);
    values.Set("audio-delay", v_.audioDelay);
    values.Set("sub-delay", v_.subDelay);
    values.Set("sub-scale", v_.subScale);
    values.Set("sub-pos", v_.subPos);
    values.Set("brightness", v_.brightness);
    values.Set("contrast", v_.contrast);
    values.Set("saturation", v_.saturation);
    values.Set("gamma", v_.gamma);
    values.Set("hue", v_.hue);
    values.Set("video-rotate", v_.rotate);
    values.Set("zoom", zoomMode);
    values.Set("aspect", aspect);
    values.Set("flip", flip);
    values.Set("stereo", stereoMode);
    auto doc = json::Parse(TheApp().UiValue(kPresetsKey, "[]"));
    json::Value list = doc && doc->IsArray() ? *doc : json::Value::MakeArray();
    json::Value entry = json::Value::MakeObject();
    entry.Set("name", json::ToUtf8(name));
    entry.Set("values", std::move(values));
    list.Push(std::move(entry));
    TheApp().SetUiValue(kPresetsKey, json::Serialize(list));
    activePreset = static_cast<int>(list.size()) - 1;
    Notify();
}

void LiveState::ApplyPreset(int index) {
    const auto presets = Presets();
    if (index < 0 || index >= static_cast<int>(presets.size())) return;
    auto v = json::Parse(presets[static_cast<size_t>(index)].data);
    if (!v || !v->IsObject()) return;
    Player& p = Mpv();
    p.SetSpeed(v->GetNumber("speed", 1));
    for (const char* name : {"audio-delay", "sub-delay", "brightness", "contrast", "saturation", "gamma", "hue"})
        p.SetProperty(name, v->GetNumber(name, 0));
    // A choice option: mpv rejects a double.
    p.SetProperty("video-rotate", std::to_string(((v->GetInt("video-rotate", 0) % 360) + 360) % 360));
    p.SetProperty("sub-scale", v->GetNumber("sub-scale", 1));
    p.SetProperty("sub-pos", v->GetNumber("sub-pos", 100));
    SetZoomMode(v->GetString("zoom", "fit"));
    SetAspect(v->GetString("aspect", "auto"));
    flip = static_cast<int>(v->GetInt("flip", 0));
    ApplyVideoFilters();
    SetStereoMode(v->GetString("stereo", "stereo"));
    activePreset = index;
    Notify();
}

void LiveState::DeletePreset(int index) {
    auto doc = json::Parse(TheApp().UiValue(kPresetsKey, "[]"));
    if (!doc || !doc->IsArray() || index < 0 || index >= static_cast<int>(doc->size())) return;
    doc->MutArray().erase(doc->MutArray().begin() + index);
    TheApp().SetUiValue(kPresetsKey, json::Serialize(*doc));
    if (activePreset == index) activePreset = -1;
    else if (activePreset > index) --activePreset;
    Notify();
}

void LiveState::ResetToDefaults() {
    Player& p = Mpv();
    p.SetSpeed(1);
    for (const char* name : {"audio-delay", "sub-delay"}) p.SetProperty(name, 0.0);
    p.SetProperty("video-rotate", std::string("0"));  // a choice option: mpv rejects a double
    p.SetProperty("sub-scale", 1.0);
    p.SetProperty("sub-pos", 100.0);
    ResetPicture();
    SetZoomMode("fit");
    SetAspect("auto");
    LoadCropSetting();
    SetCrop(crop);
    flip = 0;
    ApplyVideoFilters();
    SetStereoMode("stereo");
    activePreset = -1;
    Notify();
}

// --- per-file settings ------------------------------------------------------------------------

bool LiveState::FileSettingsOn() const {
    return Cfg().GetBool("playback.perFile");
}

bool LiveState::FileSettingsAll() const {
    return FileSettingsOn() && Cfg().GetBool("playback.perFileAll");
}

library::FileSettings& LiveState::Store() {
    if (loader_.joinable()) loader_.join();
    if (!store_.Loaded()) store_.Load();
    return store_;
}

void LiveState::ReloadFileSettings() {
    if (loader_.joinable()) loader_.join();
    store_.Load();
}

library::FileOptions LiveState::FileSettingsStored() const {
    if (!fileOpen_) return {};
    if (FileSettingsAll()) return fileOpts_;
    library::FileOptions o;  // the rest waits for playback.perFileAll
    o.aid = fileOpts_.aid;
    o.sid = fileOpts_.sid;
    o.secondarySid = fileOpts_.secondarySid;
    o.audioFile = fileOpts_.audioFile;
    o.subFile = fileOpts_.subFile;
    o.audioDelay = fileOpts_.audioDelay;
    o.subDelay = fileOpts_.subDelay;
    o.lyricsDelay = fileOpts_.lyricsDelay;
    return o;
}

// Player::Open / QueueNext. With playback.perFileAll every file also gets the speed, deinterlacing
// and subtitle position and size it should start with, stored or default: mpv keeps those from
// file to file otherwise, and one file's values would leak into the next.
std::string LiveState::FileOptionsFor(const std::wstring& path) {
    if (!FileSettingsOn()) return {};
    library::FileOptions o;
    if (!ExcludedFromMemory(path))
        if (const library::FileOptions* f = Store().Find(path)) o = *f;
    std::string out;
    auto add = [&out](const char* name, const std::string& value) {
        if (!out.empty()) out += ',';
        out += name;
        out += '=';
        out += value;
    };
    auto track = [](int64_t id) { return id > 0 ? std::to_string(id) : std::string("no"); };
    // The tracks always: a file without a stored choice gets the configured one, not the choice
    // mpv's watch-later put back for the previous file (it outlives that file on a gapless move).
    // A sidecar track is picked (or added) once the file has loaded, see FixTracks. Sound or
    // subtitles turned off in Settings stay off, whatever was chosen for the file.
    const std::string aid = ConfigAid(), sid = ConfigSid();
    add("aid", aid != "no" && o.aid && !o.audioFile ? track(*o.aid) : aid);
    add("sid", sid != "no" && o.sid && !o.subFile ? track(*o.sid) : sid);
    add("secondary-sid", o.secondarySid ? track(*o.secondarySid) : std::string("no"));
    if (o.audioDelay) add("audio-delay", Num(*o.audioDelay));
    if (o.subDelay) add("sub-delay", Num(*o.subDelay));
    if (!FileSettingsAll()) return out;
    add("speed", Num(o.speed.value_or(DefaultSpeed())));
    if (o.aspect) add("video-aspect-override", *o.aspect);
    if (o.zoomMode) {
        for (const auto& [name, value] : ZoomModeOptions(*o.zoomMode))  // Z / Shift+Z on top of the mode
            add(name.c_str(), name == "video-zoom" && o.zoom ? Num(*o.zoom) : value);
    } else if (o.zoom) {
        add("video-zoom", Num(*o.zoom));
    }
    if (o.panX) add("video-pan-x", Num(*o.panX));
    if (o.panY) add("video-pan-y", Num(*o.panY));
    if (o.rotate) add("video-rotate", Num(*o.rotate));
    add("deinterlace", o.deinterlace.value_or(DefaultDeinterlace()));
    if (o.abA) add("ab-loop-a", Num(*o.abA));
    if (o.abB) add("ab-loop-b", Num(*o.abB));
    add("sub-pos", Num(o.subPos.value_or(DefaultSubPos())));
    add("sub-scale", Num(o.subScale.value_or(1.0)));
    return out;
}

void LiveState::BeginFile(bool loaded) {
    Player& p = Mpv();
    const PlayerState& s = p.State();
    MainWindow* w = TheApp().main();
    if (captureTimer_ && w) w->CancelTimer(captureTimer_);
    captureTimer_ = 0;
    if (loaded) {
        fileSerial_ = s.loadSerial;
        filePath_ = p.LoadedPath();
        EndMove(false);
    }
    const bool on = FileSettingsOn() && !filePath_.empty() && !ExcludedFromMemory(filePath_);
    const bool all = on && FileSettingsAll();
    fileOpen_ = on;
    fileOpts_ = {};
    if (!filePath_.empty() && !ExcludedFromMemory(filePath_)) {
        if (const library::FileOptions* f = Store().Find(filePath_)) {
            if (on) {
                fileOpts_ = *f;
                if (loaded) Store().Touch(filePath_);  // least recently used goes first; saved with the next write
            }
        }
    }
    if (loaded) LoudnessScan::Get().ApplyToPlayer(filePath_);
    // Only a choice the user makes from now on changes the stored tracks: a sidecar that is gone
    // stays remembered, mpv's pick in its place is not the user's.
    for (int k = 0; k < 3; ++k) {
        trackBase_[k] = p.TrackChoices(k);
        tracksTouched_[k] = false;
    }
    tracksTrusted_ = !loaded;
    trackFixPending_ = loaded && on && fileOpts_.HasTracks();
    lastSpeed_ = s.speed;
    if (loaded) {
        lyricsDelay_ = on && fileOpts_.lyricsDelay ? *fileOpts_.lyricsDelay : 0;
        // The transforms are per file (reset-on-next-file in Player.cpp; flip is our filter, which
        // mpv keeps): back to the defaults, or to what this file had, which mpv got with loadfile.
        zoomMode = all && fileOpts_.zoomMode ? *fileOpts_.zoomMode : "fit";
        ApplyLook(zoomMode == "360" ? std::optional<video::Look>(video::Look{}) : std::nullopt);
        movedAt_ = -1e9;
        aspect = all && fileOpts_.aspect ? *fileOpts_.aspect : "auto";
        const int wantFlip = all && fileOpts_.flip ? *fileOpts_.flip : 0;
        if (flip != wantFlip) {
            flip = wantFlip;
            ApplyVideoFilters();
        }
        if (trackFixPending_) FixTracks();
        // "After this file" outlives a file the user picks: that one must end too (SetAfterFile).
        if (!afterFile.empty()) p.ApplySetting("file-local-options/loop-file", "no");
    }
    Repaint();
}

// The stored track ids must exist in this file (it may have been remuxed), and sidecar tracks are
// found by their file, or added again when mpv did not load them by itself. Quietly: these picks
// put back the user's choice, they are not a new one (Player::TrackChoices).
void LiveState::FixTracks() {
    Player& p = Mpv();
    if (!p.TracksConfirmed() && !tracksTrusted_) return;
    trackFixPending_ = false;
    const std::vector<Track>& tracks = p.State().tracks;
    auto byId = [&tracks](const wchar_t* type, int64_t id) {
        return std::any_of(tracks.begin(), tracks.end(), [&](const Track& t) { return t.type == type && t.id == id; });
    };
    auto byFile = [&tracks](const wchar_t* type, const std::wstring& file) -> const Track* {
        const std::wstring key = library::PathKey(file);
        for (const Track& t : tracks)
            if (t.type == type && t.external && !t.file.empty() && library::PathKey(t.file) == key) return &t;
        return nullptr;
    };
    const library::FileOptions o = fileOpts_;
    // Sound or subtitles turned off in Settings: the file opened without them and stays so.
    if (ConfigAid() != "no") {
        if (o.audioFile) {
            if (const Track* t = byFile(L"audio", *o.audioFile)) {
                if (!t->selected) p.SetTrack("aid", t->id, true);
            } else {
                p.AddAudio(*o.audioFile, true);  // a file that is gone only fails inside mpv
            }
        } else if (o.aid && *o.aid > 0 && !byId(L"audio", *o.aid)) {
            p.ApplySetting("aid", "auto");
        }
    }
    if (ConfigSid() != "no") {
        if (o.subFile) {
            if (const Track* t = byFile(L"sub", *o.subFile)) {
                if (!t->selected) p.SetTrack("sid", t->id, true);
            } else {
                p.AddSubtitle(*o.subFile, true);
            }
        } else if (o.sid && *o.sid > 0 && !byId(L"sub", *o.sid)) {
            p.ApplySetting("sid", "auto");
        }
    }
    if (o.secondarySid && *o.secondarySid > 0 && !byId(L"sub", *o.secondarySid))
        p.ApplySetting("secondary-sid", "no");
}

void LiveState::SetLyricsDelay(double seconds) {
    lyricsDelay_ = std::isfinite(seconds) ? std::round(seconds * 1000) / 1000 : 0;
    if (fileOpen_) {
        library::FileOptions o = fileOpts_;
        if (std::abs(lyricsDelay_) < 0.0005) o.lyricsDelay.reset();
        else o.lyricsDelay = lyricsDelay_;
        if (o != fileOpts_) {
            fileOpts_ = o;
            Store().Put(filePath_, o);
            ScheduleSave();
        }
    }
    Repaint();
}

void LiveState::ScheduleCapture() {
    if (!fileOpen_ || captureTimer_) return;
    MainWindow* w = TheApp().main();
    if (!w) return;
    // A moment later, so a slider drag is stored once, and values mpv puts back when it moves on
    // to the next file by itself (gapless) are never taken for this file's.
    captureTimer_ = w->StartTimer(300, [this] {
        captureTimer_ = 0;
        Capture();
    });
}

void LiveState::Capture(bool notify) {
    Player& p = Mpv();
    const PlayerState& s = p.State();
    if (!fileOpen_ || !FileSettingsOn() || !p.FileSettled() || s.loadSerial != fileSerial_) return;
    auto round3 = [](double v) { return std::round(v * 1000) / 1000; };
    auto num = [&round3](std::optional<double>& field, double v, double def, double eps) {
        if (std::isfinite(v) && std::abs(v - def) > eps) field = round3(v);
        else field.reset();
    };
    library::FileOptions o = fileOpts_;  // keeps what the current settings don't cover
    if ((p.TracksConfirmed() || tracksTrusted_) && !trackFixPending_) {
        for (int k = 0; k < 3; ++k)
            if (p.TrackChoices(k) != trackBase_[k]) tracksTouched_[k] = true;
        // The selected track of a kind: by id, a sidecar by its file, 0 when that kind is off.
        auto track = [&s](const wchar_t* type, int64_t skip, std::optional<int64_t>* id, std::optional<std::wstring>* file) {
            const Track* sel = nullptr;
            bool any = false;
            for (const Track& t : s.tracks) {
                if (t.type != type) continue;
                any = true;
                if (t.selected && t.id != skip && !sel) sel = &t;
            }
            if (!any) return;  // nothing to choose from (yet): keep what is stored
            id->reset();
            file->reset();
            if (!sel) *id = 0;
            else if (sel->external && !sel->file.empty()) *file = sel->file;
            else *id = sel->id;
        };
        if (tracksTouched_[0]) track(L"audio", 0, &o.aid, &o.audioFile);
        if (tracksTouched_[1]) track(L"sub", v_.secondarySid, &o.sid, &o.subFile);
        if (tracksTouched_[2]) {
            o.secondarySid.reset();
            for (const Track& t : s.tracks)
                if (t.type == L"sub" && t.id == v_.secondarySid && !t.external) o.secondarySid = t.id;
        }
    }
    num(o.audioDelay, v_.audioDelay, 0, 0.0005);
    num(o.subDelay, v_.subDelay, 0, 0.0005);
    if (FileSettingsAll()) {
        num(o.speed, s.speed, DefaultSpeed(), 0.001);
        o.aspect.reset();
        if (aspect != "auto") o.aspect = aspect;
        o.zoomMode.reset();
        o.zoom.reset();
        if (zoomMode != "fit") o.zoomMode = zoomMode;
        num(o.zoom, v_.zoom, ModeZoom(zoomMode), 0.001);
        num(o.panX, v_.panX, 0, 0.001);
        num(o.panY, v_.panY, 0, 0.001);
        num(o.rotate, v_.rotate, 0, 0.5);
        o.flip.reset();
        if (flip != 0) o.flip = flip;
        o.deinterlace.reset();
        if (!deinterlace.empty() && deinterlace != DefaultDeinterlace()) o.deinterlace = deinterlace;
        o.abA.reset();
        o.abB.reset();
        if (!std::isnan(v_.abA)) o.abA = round3(v_.abA);
        if (!std::isnan(v_.abB)) o.abB = round3(v_.abB);
        num(o.subPos, v_.subPos, DefaultSubPos(), 0.5);
        num(o.subScale, v_.subScale, 1, 0.001);
    }
    if (o == fileOpts_) return;
    fileOpts_ = o;
    Store().Put(filePath_, o);
    ScheduleSave();
    if (notify) Repaint();
}

// The user's last change, made a moment ago, without waiting for its timer.
void LiveState::CaptureNow() {
    if (!captureTimer_) return;
    if (MainWindow* w = TheApp().main()) w->CancelTimer(captureTimer_);
    captureTimer_ = 0;
    Capture(false);
}

void LiveState::LeaveFile() {
    CaptureNow();
    fileOpen_ = false;
    EndMove(false);  // the next file doesn't go on with this one's zoom
    settings::SetMeasuredLoudnessLufs(std::nullopt);
    if (Mpv().Ready() && Cfg().GetBool("audio.loudnessAutoGain")) {
        for (const auto& [name, value] : MpvOptionFor(Cfg(), "audio.loudnessAutoGain"))
            Mpv().ApplySetting(name, value);
    }
}

std::optional<double> LiveState::StoredLoudness(const std::wstring& path) {
    if (path.empty() || ExcludedFromMemory(path)) return std::nullopt;
    if (const library::LoudnessRecord* r = LoudnessScan::Get().Store().Find(path); r && r->lufs) return r->lufs;
    // Measured before loudness.json kept them.
    if (const library::FileOptions* f = Store().Find(path)) return f->loudnessLufs;
    return std::nullopt;
}

void LiveState::SaveLoudness(const std::wstring& path, double lufs) {
    if (path.empty() || ExcludedFromMemory(path)) return;
    LoudnessScan::Get().Keep(path, lufs);
}

void LiveState::FlushFileSettings() {
    CaptureNow();
    if (store_.Loaded()) store_.Flush();
}

const library::ShowLanguages* LiveState::ShowLanguagesFor(const std::wstring& show, const std::wstring& path) {
    if (!FileSettingsOn() || ExcludedFromMemory(path)) return nullptr;
    return Store().FindShow(show);
}

void LiveState::RememberShowLanguages(const std::wstring& show, const std::wstring& path,
                                      const library::ShowLanguages& langs) {
    if (!FileSettingsOn() || ExcludedFromMemory(path)) return;
    if (Store().PutShow(show, langs)) ScheduleSave();
}

void LiveState::ScheduleSave() {
    MainWindow* w = TheApp().main();
    if (saveTimer_ || !w) return;
    saveTimer_ = w->StartTimer(2000, [this] {
        saveTimer_ = 0;
        store_.Flush();
    });
}

void LiveState::ResetFileSettings() {
    if (filePath_.empty()) return;
    CaptureNow();
    const library::FileOptions old = FileSettingsStored();
    if (Store().Remove(filePath_)) ScheduleSave();
    fileOpts_ = {};
    // Back to what the file opens with when nothing is stored.
    Player& p = Mpv();
    if (old.aid || old.audioFile) p.SetProperty("aid", std::string("auto"));
    if (old.sid || old.subFile) p.SetProperty("sid", std::string("auto"));
    if (old.secondarySid) p.SetProperty("secondary-sid", std::string("no"));
    if (old.audioDelay) p.SetProperty("audio-delay", 0.0);
    if (old.subDelay) p.SetProperty("sub-delay", 0.0);
    if (old.lyricsDelay) lyricsDelay_ = 0;
    if (old.speed) p.SetSpeed(DefaultSpeed());
    if (old.aspect) SetAspect("auto");
    if (old.zoomMode || old.zoom) SetZoomMode("fit");
    if (old.panX || old.panY) SetZoomMode("fit");
    if (old.rotate) p.SetProperty("video-rotate", std::string("0"));
    if (old.flip) SetFlip(0);
    if (old.deinterlace) p.SetProperty("deinterlace", DefaultDeinterlace());
    if (old.abA || old.abB) {
        p.SetProperty("ab-loop-a", std::string("no"));
        p.SetProperty("ab-loop-b", std::string("no"));
    }
    if (old.subPos) p.SetProperty("sub-pos", DefaultSubPos());
    if (old.subScale) p.SetProperty("sub-scale", 1.0);
    for (int k = 0; k < 3; ++k) {
        trackBase_[k] = p.TrackChoices(k);
        tracksTouched_[k] = false;
    }
    trackFixPending_ = false;
    p.RequeueNext();  // the next file in the queue may be this one: it got the stored options
    Repaint();
}

// History > Clear (and Settings > Privacy > Clear history): per-file settings are history too.
// The playing file is not remembered again until it is opened anew.
void LiveState::ForgetAllFileSettings() {
    if (captureTimer_) {
        if (MainWindow* w = TheApp().main()) w->CancelTimer(captureTimer_);
        captureTimer_ = 0;
    }
    Store().Clear();
    store_.Flush();
    fileOpts_ = {};
    fileOpen_ = false;
    trackFixPending_ = false;
    Mpv().RequeueNext();  // it was handed to mpv with what was stored for it
    Repaint();
}

}  // namespace app
