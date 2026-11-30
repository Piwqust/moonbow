#include "app/player/Colorist.h"

#include "Util.h"
#include "app/Actions.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/player/DetachedWindows.h"
#include "app/player/GradeView.h"
#include "app/player/VideoFeed.h"
#include "core/Config.h"
#include "core/Log.h"
#include "core/SettingsSchema.h"
#include "video/Grade.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

namespace app {

using namespace ui;

namespace {

Config& Cfg() {
    return TheApp().config();
}

const char* ViewId(ColoristView v) {
    switch (v) {
        case ColoristView::FalseColor: return "falsecolor";
        case ColoristView::Zebra: return "zebra";
        case ColoristView::Clip: return "clip";
        case ColoristView::Luma: return "luma";
        case ColoristView::Red: return "red";
        case ColoristView::Green: return "green";
        case ColoristView::Blue: return "blue";
        case ColoristView::None: break;
    }
    return "";
}

std::string NodeStr(const mpv_node& n) {
    return n.format == MPV_FORMAT_STRING && n.u.string ? std::string(n.u.string) : std::string();
}

void CopyText(const std::wstring& text) {
    HWND hwnd = TheApp().main() ? TheApp().main()->Hwnd() : nullptr;
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

// Overlays on the video are drawn light on a dark shadow, so they read on any picture.
constexpr Color kGuide{1, 1, 1, 0.55f};
constexpr Color kGuideFaint{1, 1, 1, 0.32f};
constexpr Color kGuideShadow{0, 0, 0, 0.35f};

void GuideLine(Painter& p, const Rect& r, Color c) {
    p.Fill({r.x + 1, r.y + 1, r.w, r.h}, kGuideShadow);
    p.Fill(r, c);
}

void GuideRect(Painter& p, const Rect& r, Color c) {
    const Rect x{std::round(r.x), std::round(r.y), std::round(r.w), std::round(r.h)};
    GuideLine(p, {x.x, x.y, x.w, 1}, c);
    GuideLine(p, {x.x, x.Bottom() - 1, x.w, 1}, c);
    GuideLine(p, {x.x, x.y, 1, x.h}, c);
    GuideLine(p, {x.Right() - 1, x.y, 1, x.h}, c);
}

// A panel over the video, as the statistics overlay draws its own.
void Chip(Painter& p, const Rect& r) {
    p.Fill(r, P().bgPanel.Fade(0.94f), kRadiusCard);
    p.Stroke(r, P().line, kRadiusCard);
}

}  // namespace

Colorist& Colorist::Get() {
    // Never destroyed: lives as long as the app.
    static Colorist* c = new Colorist();
    return *c;
}

Colorist::Colorist() {
    // Turning the tools off takes their marks off the picture too.
    Cfg().Subscribe("colorist.enabled", [this](const std::string&) { OnEnabled(); });
    // The views read their thresholds through glsl-shader-opts (App::OnConfigChanged); the guides
    // and the picker's units are painted here.
    Cfg().Subscribe("colorist.", [this](const std::string& key) {
        if (key == "colorist.matrix" && view_ != ColoristView::None) ApplyView();
        RefreshSample();
        if (MainWindow* w = TheApp().main()) w->RequestRender();
    });
    playerConn_ = ScopedConnection(TheApp().playerChanged, TheApp().playerChanged.Connect([this](unsigned m) {
        if (m & kChangeState) {
            const PlayerState& s = TheApp().player().State();
            if (s.ready && !started_ && Enabled()) Start();
        }
        // Without a picture the picker has nothing to read.
        if ((m & kChangeFile) && sample_.valid) {
            sample_ = {};
            sampled.Emit();
        }
    }));
    feedConn_ = ScopedConnection(VideoFeed::Get().updated, VideoFeed::Get().updated.Connect([this] {
        if (!picker_) return;
        RefreshSample();
        if (MainWindow* w = TheApp().main()) w->RequestRender();
    }));
    if (Enabled() && TheApp().player().Ready()) Start();
}

void Colorist::PlayerReady() {
    if (Enabled()) Start();
}

bool Colorist::Enabled() const {
    return Cfg().GetBool("colorist.enabled");
}

bool Colorist::HasPicture() const {
    const PlayerState& s = TheApp().player().State();
    return Enabled() && s.fileLoaded && s.hasVideo && !s.idle;
}

void Colorist::OnEnabled() {
    if (Enabled()) {
        if (TheApp().player().Ready()) Start();
        changed.Emit();
        return;
    }
    // Off: the plain picture, no guides, no picker, no scopes window.
    const bool any = view_ != ColoristView::None || guides_ || picker_ || compare_;
    view_ = ColoristView::None;
    guides_ = false;
    compare_ = false;
    balance_ = false;
    settings::SetGradeSplit(0);
    if (picker_) {
        picker_ = false;
        VideoFeed::Get().SetPicker(false);
    }
    sample_ = {};
    ApplyView();
    if (Cfg().GetBool("colorist.scopesWindow")) Cfg().SetBool("colorist.scopesWindow", false);
    Player& player = TheApp().player();
    for (uint64_t id : observers_) player.Unobserve(id);
    observers_.clear();
    started_ = false;
    if (any) changed.Emit();
    if (MainWindow* w = TheApp().main()) w->RequestRender();
}

void Colorist::Start() {
    if (started_) return;
    Player& player = TheApp().player();
    if (!player.Ready()) return;
    started_ = true;
    // The video's colour: what "auto" means for the matrix, and HDR for the views' own colours.
    observers_.push_back(player.Observe("video-params", MPV_FORMAT_NODE, [this](const mpv_event_property& e) {
        const mpv_node* n = e.format == MPV_FORMAT_NODE ? static_cast<const mpv_node*>(e.data) : nullptr;
        VideoColor v;
        if (n && n->format == MPV_FORMAT_NODE_MAP)
            for (int i = 0; i < n->u.list->num; ++i) {
                const char* key = n->u.list->keys[i];
                const mpv_node& val = n->u.list->values[i];
                if (std::strcmp(key, "w") == 0 && val.format == MPV_FORMAT_INT64) v.w = static_cast<int>(val.u.int64);
                else if (std::strcmp(key, "h") == 0 && val.format == MPV_FORMAT_INT64) v.h = static_cast<int>(val.u.int64);
                else if (std::strcmp(key, "colormatrix") == 0) v.matrix = NodeStr(val);
                else if (std::strcmp(key, "colorlevels") == 0) v.levels = NodeStr(val);
                else if (std::strcmp(key, "primaries") == 0) v.primaries = NodeStr(val);
                else if (std::strcmp(key, "gamma") == 0) v.transfer = NodeStr(val);
                else if (std::strcmp(key, "pixelformat") == 0) v.pixfmt = NodeStr(val);
            }
        // video-params also carries per-frame HDR metadata: only a change of what matters here counts.
        const bool same = v.w == video_.w && v.h == video_.h && v.matrix == video_.matrix && v.levels == video_.levels &&
                          v.primaries == video_.primaries && v.transfer == video_.transfer && v.pixfmt == video_.pixfmt;
        if (same) return;
        const bool viewDepends = v.Hdr() != video_.Hdr() || v.matrix != video_.matrix;
        video_ = std::move(v);
        if (viewDepends) {
            if (view_ != ColoristView::None) {
                ApplyView();
            } else {
                SyncVideoColor();
                if (Cfg().GetBool("colorist.gradeOn") && !settings::GradeOf(Cfg()).Neutral()) {
                    for (const auto& [name, value] : MpvOptionFor(Cfg(), "video.sharpen"))
                        if (name == "glsl-shader-opts") TheApp().player().ApplySetting(name, value);
                }
            }
        }
        changed.Emit();
    }));
    // Where the picture sits in the video window: the guides and the picker follow it.
    observers_.push_back(player.Observe("osd-dimensions", MPV_FORMAT_NODE, [this](const mpv_event_property& e) {
        const mpv_node* n = e.format == MPV_FORMAT_NODE ? static_cast<const mpv_node*>(e.data) : nullptr;
        if (!n || n->format != MPV_FORMAT_NODE_MAP) return;
        for (int i = 0; i < n->u.list->num; ++i) {
            const mpv_node& v = n->u.list->values[i];
            if (v.format != MPV_FORMAT_INT64) continue;
            const int x = static_cast<int>(v.u.int64);
            const char* key = n->u.list->keys[i];
            if (std::strcmp(key, "w") == 0) osdW_ = x;
            else if (std::strcmp(key, "h") == 0) osdH_ = x;
            else if (std::strcmp(key, "ml") == 0) ml_ = x;
            else if (std::strcmp(key, "mt") == 0) mt_ = x;
            else if (std::strcmp(key, "mr") == 0) mr_ = x;
            else if (std::strcmp(key, "mb") == 0) mb_ = x;
        }
        if (guides_ || picker_)
            if (MainWindow* w = TheApp().main()) w->RequestRender();
    }));
}

scopes::Matrix Colorist::ScopeMatrix() const {
    std::string m = Cfg().GetString("colorist.matrix");
    if (m == "auto") {
        // mpv names: bt.601, bt.709, bt.2020-ncl, bt.2020-cl, ...; SD without a tag is BT.601.
        if (video_.matrix.rfind("bt.2020", 0) == 0) return scopes::Matrix::Bt2020;
        if (video_.matrix == "bt.601" || video_.matrix == "smpte-240m") return scopes::Matrix::Bt601;
        return scopes::Matrix::Bt709;
    }
    if (m == "bt601") return scopes::Matrix::Bt601;
    if (m == "bt2020") return scopes::Matrix::Bt2020;
    return scopes::Matrix::Bt709;
}

std::wstring Colorist::MatrixName() const {
    switch (ScopeMatrix()) {
        case scopes::Matrix::Bt601: return L"BT.601";
        case scopes::Matrix::Bt2020: return L"BT.2020";
        case scopes::Matrix::Bt709: break;
    }
    return L"BT.709";
}

std::wstring Colorist::SourceText() const {
    std::wstring out;
    if (video_.w > 0 && video_.h > 0) out = std::to_wstring(video_.w) + L" × " + std::to_wstring(video_.h);
    auto add = [&out](const std::wstring& s) {
        if (s.empty()) return;
        if (!out.empty()) out += L" · ";
        out += s;
    };
    if (!video_.matrix.empty()) add(Utf8ToWide(video_.matrix));
    if (video_.levels == "limited") add(Tr(L"limited range"));
    else if (video_.levels == "full") add(Tr(L"full range"));
    if (video_.transfer == "pq") add(L"HDR PQ");
    else if (video_.transfer == "hlg") add(L"HDR HLG");
    else if (!video_.transfer.empty()) add(L"SDR");
    return out;
}

std::wstring Colorist::Level(double v, int units, bool withUnit) {
    wchar_t t[32];
    if (units == 1) swprintf_s(t, L"%.0f", 16.0 + v * 219.0);
    else if (units == 2) swprintf_s(t, L"%.0f", 64.0 + v * 876.0);
    else if (units == 3) swprintf_s(t, L"%.0f", v * 1023.0);
    else swprintf_s(t, withUnit ? L"%.1f %%" : L"%.1f", v * 100.0);
    std::wstring s = t;
    if (!s.empty() && s[0] == L'-') s = L"−" + s.substr(1);
    return s;
}

std::wstring Colorist::ViewName(ColoristView v) {
    switch (v) {
        case ColoristView::FalseColor: return Tr(L"False colour");
        case ColoristView::Zebra: return Tr(L"Zebras");
        case ColoristView::Clip: return Tr(L"Clipping");
        case ColoristView::Luma: return Tr(L"Luma only");
        case ColoristView::Red: return Tr(L"Red channel");
        case ColoristView::Green: return Tr(L"Green channel");
        case ColoristView::Blue: return Tr(L"Blue channel");
        case ColoristView::None: break;
    }
    return Tr(L"Picture as it is");
}

void Colorist::ToggleView(ColoristView v) {
    SetView(view_ == v ? ColoristView::None : v);
}

void Colorist::SetView(ColoristView v) {
    if (!Enabled()) v = ColoristView::None;
    if (v == view_) return;
    view_ = v;
    ApplyView();
    Log(std::string("colorist: view ") + (v == ColoristView::None ? "off" : ViewId(v)));
    changed.Emit();
    if (MainWindow* w = TheApp().main()) w->RequestRender();
}

void Colorist::SyncVideoColor() {
    // PQ and HLG: the views' own colours at about reference white, not at the display's peak.
    const double out = video_.transfer == "pq" ? 0.58 : video_.transfer == "hlg" ? 0.75 : 1.0;
    const scopes::Matrix m = ScopeMatrix();
    settings::SetColoristVideo(out, m == scopes::Matrix::Bt601 ? "bt601" : m == scopes::Matrix::Bt2020 ? "bt2020" : "bt709");
}

void Colorist::ApplyView() {
    const char* id = ViewId(view_);
    const double out = video_.transfer == "pq" ? 0.58 : video_.transfer == "hlg" ? 0.75 : 1.0;
    const scopes::Matrix m = ScopeMatrix();
    settings::SetColoristView(id, out, m == scopes::Matrix::Bt601 ? "bt601" : m == scopes::Matrix::Bt2020 ? "bt2020" : "bt709");
    Player& player = TheApp().player();
    if (!player.Ready()) return;
    // glsl-shaders and their options, as video.sharpen maps them; not its CPU filter graph.
    for (const auto& [name, value] : MpvOptionFor(Cfg(), "video.sharpen"))
        if (name == "glsl-shaders" || name == "glsl-shader-opts") player.ApplySetting(name, value);
}

void Colorist::SetGuides(bool on) {
    if (!Enabled()) on = false;
    if (guides_ == on) return;
    guides_ = on;
    changed.Emit();
    if (MainWindow* w = TheApp().main()) w->RequestRender();
}

void Colorist::SetPicker(bool on) {
    if (!Enabled()) on = false;
    if (picker_ == on) return;
    picker_ = on;
    VideoFeed::Get().SetPicker(on);
    if (!on) sample_ = {}, balance_ = false;
    changed.Emit();
    if (MainWindow* w = TheApp().main()) w->RequestRender();
}

void Colorist::SetBalancePick(bool on) {
    if (!HasPicture()) on = false;
    if (balance_ == on) return;
    balance_ = on;
    if (on) {
        pickerBefore_ = picker_;
        SetPicker(true);
        if (MainWindow* w = TheApp().main()) ShowToast(w, Tr(L"Click something that should be grey or white"), "colorist", 4000);
    } else if (!pickerBefore_) {
        SetPicker(false);
    }
    changed.Emit();
}

void Colorist::Balance() {
    MainWindow* win = TheApp().main();
    // A wider spot than the readout's: grain has a colour of its own.
    const int size = std::atoi(Cfg().GetString("colorist.pickerSize").c_str());
    scopes::Rgb c;
    if (!sample_.valid || !VideoFeed::Get().Sample(sample_.fx, sample_.fy, std::max(4, size / 2), &c)) return;
    const grade::Grade g = settings::GradeOf(Cfg());
    // The feed reads the graded picture, except: the grade off or doing nothing (vo=gpu runs no
    // shaders), a view on (the feed reads the decoded frame), the "before" side of the compare line.
    // shortcut: under a view the decoded frame is also before the input LUT, so with a LUT the balance
    // is approximate there; read the frame after the LUT if that matters.
    const bool graded = Cfg().GetBool("colorist.gradeOn") && !g.Neutral() && Cfg().GetString("performance.vo") != "gpu" &&
                        view_ == ColoristView::None && !(compare_ && sample_.fx < split_);
    const float picked[3] = {c.r, c.g, c.b};
    grade::Wheel gain;
    if (!grade::BalanceGain(g, picked, graded, &gain)) {
        // The mode stays: another spot may do.
        if (win) ShowToast(win, Tr(L"Too dark or too bright to tell its colour: try another spot"), "colorist", 3000);
        return;
    }
    GradeCheckpoint();
    if (gain.Neutral()) Cfg().Reset("colorist.gradeGain");
    else Cfg().SetString("colorist.gradeGain", grade::FormatWheel(gain));
    if (!Cfg().GetBool("colorist.gradeOn")) Cfg().SetBool("colorist.gradeOn", true);
    SetBalancePick(false);
    const std::wstring key = ShortcutText(Action::ColoristGradeUndo);
    if (win)
        ShowToast(win, std::wstring(Tr(L"White balance set")) + (key.empty() ? std::wstring() : std::wstring(L" · ") + Tr(L"undo:") + L" " + key), "colorist",
                  3000);
}

void Colorist::SetCompare(bool on) {
    if (!Enabled()) on = false;
    if (compare_ == on) return;
    compare_ = on;
    settings::SetGradeSplit(on ? split_ : 0.0);
    ApplyView();
    changed.Emit();
    if (MainWindow* w = TheApp().main()) w->RequestRender();
}

bool Colorist::CompareHit(const Rect& video, float x, float y, float scale) const {
    if (!compare_) return false;
    const Rect pic = PictureRect(video, scale);
    return pic.Contains(x, y) && std::fabs(x - (pic.x + pic.w * split_)) <= 8;
}

void Colorist::CompareDragTo(const Rect& video, float x, float scale) {
    const Rect pic = PictureRect(video, scale);
    if (pic.Empty() || !compare_) return;
    split_ = std::clamp((x - pic.x) / pic.w, 0.02f, 0.98f);
    settings::SetGradeSplit(split_);
    ApplyView();
    if (MainWindow* w = TheApp().main()) w->RequestRender();
}

Rect Colorist::PictureRect(const Rect& video, float scale) const {
    if (video.Empty()) return {};
    if (osdW_ > 0 && osdH_ > 0 && scale > 0) {
        const float w = static_cast<float>(osdW_ - ml_ - mr_) / scale, h = static_cast<float>(osdH_ - mt_ - mb_) / scale;
        if (w > 1 && h > 1) return {video.x + ml_ / scale, video.y + mt_ / scale, w, h};
    }
    // Before mpv says: the video's shape fitted into the area.
    const PlayerState& s = TheApp().player().State();
    if (s.videoW <= 0 || s.videoH <= 0) return video;
    const float aspect = static_cast<float>(s.videoW) / static_cast<float>(s.videoH);
    float w = video.w, h = w / aspect;
    if (h > video.h) h = video.h, w = h * aspect;
    return {video.x + (video.w - w) / 2, video.y + (video.h - h) / 2, w, h};
}

bool Colorist::PickerMove(const Rect& video, float x, float y, float scale) {
    if (!picker_) return false;
    lastVideo_ = video;
    lastScale_ = scale;
    pointerIn_ = true;
    pointerX_ = x;
    pointerY_ = y;
    RefreshSample();
    return true;
}

void Colorist::PickerLeave() {
    pointerIn_ = false;
    if (sample_.valid) {
        sample_ = {};
        sampled.Emit();
    }
}

void Colorist::RefreshSample() {
    if (!picker_ || !pointerIn_) return;
    const Rect pic = PictureRect(lastVideo_, lastScale_);
    Sample s;
    if (!pic.Empty() && pic.Contains(pointerX_, pointerY_)) {
        s.fx = (pointerX_ - pic.x) / pic.w;
        s.fy = (pointerY_ - pic.y) / pic.h;
        const int size = std::atoi(Cfg().GetString("colorist.pickerSize").c_str());
        s.valid = VideoFeed::Get().Sample(s.fx, s.fy, std::max(0, size / 2), &s.rgb);
        if (auto r = VideoFeed::Get().Latest()) {
            s.px = std::min(r->frameW - 1, static_cast<int>(s.fx * r->frameW));
            s.py = std::min(r->frameH - 1, static_cast<int>(s.fy * r->frameH));
        }
    }
    const bool moved = s.valid != sample_.valid || s.px != sample_.px || s.py != sample_.py ||
                       s.rgb.r != sample_.rgb.r || s.rgb.g != sample_.rgb.g || s.rgb.b != sample_.rgb.b;
    sample_ = s;
    if (moved) sampled.Emit();
}

bool Colorist::PickerClick() {
    if (!picker_) return false;
    if (balance_) {
        Balance();
        return true;
    }
    if (!sample_.valid) return true;  // the click is the picker's, even off the picture
    const int units = VideoFeed::Get().Opt().units;
    const scopes::Ycc y = scopes::ToYcc(sample_.rgb.r, sample_.rgb.g, sample_.rgb.b, scopes::CoeffsOf(ScopeMatrix()));
    wchar_t hex[16];
    swprintf_s(hex, L"#%02X%02X%02X", static_cast<int>(std::lround(sample_.rgb.r * 255)),
               static_cast<int>(std::lround(sample_.rgb.g * 255)), static_cast<int>(std::lround(sample_.rgb.b * 255)));
    const std::wstring text = L"R " + Level(sample_.rgb.r, units) + L", G " + Level(sample_.rgb.g, units) + L", B " +
                              Level(sample_.rgb.b, units) + L", Y " + Level(y.y, units) + L", " + hex;
    CopyText(text);
    if (MainWindow* w = TheApp().main()) ShowToast(w, Tr(L"Copied: ") + text, "colorist", 2500);
    return true;
}

// --- painting over the video ------------------------------------------------------------------

void Colorist::PaintOver(Painter& p, const Rect& video, float scale, bool chromeShown) {
    if (!Enabled() || video.Empty()) return;
    const Rect pic = PictureRect(video, scale);
    if (pic.Empty()) return;
    p.PushClip(video);
    Config& c = Cfg();

    if (guides_) {
        // Frame lines of another aspect ratio: the rest of the picture shaded.
        const double aspect = std::atof(c.GetString("colorist.guideAspect").c_str());
        if (aspect > 0.1) {
            Rect f = pic;
            const double own = pic.w / pic.h;
            if (aspect > own) {
                f.h = static_cast<float>(pic.w / aspect);
                f.y = pic.y + (pic.h - f.h) / 2;
            } else {
                f.w = static_cast<float>(pic.h * aspect);
                f.x = pic.x + (pic.w - f.w) / 2;
            }
            const float shade = static_cast<float>(c.GetDouble("colorist.guideShade") / 100.0);
            const Color dark{0, 0, 0, shade};
            if (shade > 0) {
                p.Fill({pic.x, pic.y, pic.w, f.y - pic.y}, dark);
                p.Fill({pic.x, f.Bottom(), pic.w, pic.Bottom() - f.Bottom()}, dark);
                p.Fill({pic.x, f.y, f.x - pic.x, f.h}, dark);
                p.Fill({f.Right(), f.y, pic.Right() - f.Right(), f.h}, dark);
            }
            GuideRect(p, f, kGuide);
            const settings::Item* item = settings::FindItem("colorist.guideAspect");
            if (const settings::Choice* ch = item ? item->FindChoice(c.GetString("colorist.guideAspect")) : nullptr) {
                std::wstring label = ch->Label(CurrentLanguage() == Language::Russian ? settings::Lang::Ru : settings::Lang::En);
                if (const size_t open = label.find(L" ("); open != std::wstring::npos) label.resize(open);
                p.Text(label, {f.x + 8, f.y + 6, 160, 16}, TextStyle::Micro, kGuide);
            }
        }
        if (c.GetBool("colorist.guideSafe")) {
            for (const float k : {0.035f, 0.05f}) {  // action safe 93 %, title safe 90 %
                const Rect s{pic.x + pic.w * k, pic.y + pic.h * k, pic.w * (1 - 2 * k), pic.h * (1 - 2 * k)};
                GuideRect(p, s, k < 0.04f ? kGuide : kGuideFaint);
            }
        }
        if (c.GetBool("colorist.guideThirds")) {
            for (int i = 1; i <= 2; ++i) {
                GuideLine(p, {std::round(pic.x + pic.w * i / 3), pic.y, 1, pic.h}, kGuideFaint);
                GuideLine(p, {pic.x, std::round(pic.y + pic.h * i / 3), pic.w, 1}, kGuideFaint);
            }
        }
        if (c.GetBool("colorist.guideCenter")) {
            const float cx = std::round(pic.Cx()), cy = std::round(pic.Cy());
            GuideLine(p, {cx - 12, cy, 25, 1}, kGuide);
            GuideLine(p, {cx, cy - 12, 1, 25}, kGuide);
        }
    }

    // Before / after: the names on either side of the line (the shader draws the line itself).
    if (compare_) {
        const float x = std::round(pic.x + pic.w * split_);
        const float y = std::max(pic.y, video.y) + 12;
        const std::wstring before = Tr(L"Before"), after = Tr(L"After");
        const float bw = p.Measure(before, TextStyle::SmallMedium).width + 16;
        const float aw = p.Measure(after, TextStyle::SmallMedium).width + 16;
        Chip(p, {x - 8 - bw, y, bw, 24});
        p.Text(before, {x - 8 - bw, y, bw, 24}, TextStyle::SmallMedium, P().textPrimary, HAlign::Center);
        Chip(p, {x + 8, y, aw, 24});
        p.Text(after, {x + 8, y, aw, 24}, TextStyle::SmallMedium, P().textPrimary, HAlign::Center);
    } else if (chromeShown && c.GetBool("colorist.gradeOn") && !settings::GradeOf(c).Neutral()) {
        // A grade changes every video: while the controls show, a quiet note says so and how to bypass it.
        const std::wstring key = ShortcutText(Action::ColoristGradeBypass);
        const std::wstring note = std::wstring(Tr(L"Grade on")) + (key.empty() ? std::wstring() : L" · " + key);
        const float w = p.Measure(note, TextStyle::Small).width + 16;
        const Rect box{std::round(std::max(pic.x, video.x) + 12), std::round(std::min(pic.Bottom(), video.Bottom()) - 104), w,
                       22};
        Chip(p, box);
        p.Text(note, box, TextStyle::Small, P().textSecondary, HAlign::Center);
    }

    // Which view is on and how to read it, in the picture's top right corner.
    if (view_ != ColoristView::None) {
        struct Swatch {
            Color c;
            std::wstring text;
        };
        std::vector<Swatch> sw;
        std::wstring note;
        const int units = VideoFeed::Get().Opt().units;
        auto lv = [units](double v) { return Level(v, units); };
        if (view_ == ColoristView::FalseColor) {
            if (c.GetString("colorist.falseColor") == "spectrum") {
                note = Tr(L"A colour for every 10 %: violet at black, grey at the middle, red at the top, white clipped");
            } else {
                sw = {{Color::Hex(0x8C00CC), L"< 2.5"}, {Color::Hex(0x004DFF), L"2.5–4"}, {Color::Hex(0x1ACC40), L"38–42"},
                      {Color::Hex(0xFF80B8), L"52–56"}, {Color::Hex(0xFFEB00), L"97–99"}, {Color::Hex(0xFF0000), L"≥ 99"}};
                note = Tr(L"Percent of luma. Green: middle grey; pink: light skin");
            }
        } else if (view_ == ColoristView::Zebra) {
            note = std::wstring(Tr(L"Stripes from")) + L" " + lv(c.GetDouble("colorist.zebraHigh") / 100.0);
            if (c.GetDouble("colorist.zebraLow") > 0)
                note += std::wstring(L" · ") + Tr(L"light stripes at") + L" " + lv(c.GetDouble("colorist.zebraLow") / 100.0) + L" ± 5 %";
        } else if (view_ == ColoristView::Clip) {
            sw = {{Color::Hex(0xFF0000), L"R"}, {Color::Hex(0x00FF00), L"G"}, {Color::Hex(0x0000FF), L"B"},
                  {Color::Hex(0xFFFFFF), L"RGB"}, {Color::Hex(0x1A66FF), Tr(L"black")}};
            note = std::wstring(Tr(L"At or above")) + L" " + lv(c.GetDouble("colorist.clipHigh") / 100.0) + L" · " + Tr(L"blue: at or below") +
                   L" " + lv(c.GetDouble("colorist.clipLow") / 100.0);
        } else if (view_ == ColoristView::Luma) {
            note = MatrixName() + L" " + Tr(L"luma as grey");
        } else {
            note = Tr(L"The channel's level as grey");
        }
        const std::wstring title = ViewName(view_) + (ShortcutText(Action::ColoristViewOff).empty()
                                                          ? std::wstring()
                                                          : std::wstring(L"  ·  ") + Tr(L"off:") + L" " + ShortcutText(Action::ColoristViewOff));
        const float pad = 10, rowH = 18;
        float w = std::max(p.Measure(title, TextStyle::SmallMedium).width, p.Measure(note, TextStyle::Small).width);
        float swW = 0;
        for (const Swatch& s : sw) swW += 14 + p.Measure(s.text, TextStyle::Micro).width + 10;
        w = std::min(std::max(w, swW) + 2 * pad, std::max(120.0f, pic.w - 24));
        const float h = pad * 2 + rowH * 2 + (sw.empty() ? 0 : rowH + 2);
        const Rect box{std::round(std::min(pic.Right(), video.Right()) - w - 12), std::round(std::max(pic.y, video.y) + 12), w, h};
        Chip(p, box);
        float y = box.y + pad;
        p.Text(title, {box.x + pad, y, box.w - 2 * pad, rowH}, TextStyle::SmallMedium, P().textPrimary);
        y += rowH;
        if (!sw.empty()) {
            float x = box.x + pad;
            for (const Swatch& s : sw) {
                p.Fill({x, y + 4, 10, 10}, s.c, kRadiusSmall);
                const float tw = p.Measure(s.text, TextStyle::Micro).width;
                p.Text(s.text, {x + 14, y, tw + 2, rowH}, TextStyle::Micro, P().textSecondary);
                x += 14 + tw + 10;
            }
            y += rowH + 2;
        }
        p.Text(note, {box.x + pad, y, box.w - 2 * pad, rowH}, TextStyle::Small, P().textSecondary);
    }

    // The picker: a ring on the sampled spot and its values beside it.
    if (picker_ && pointerIn_ && pic.Contains(pointerX_, pointerY_)) {
        const Point at{pointerX_, pointerY_};
        p.StrokeCircle(at, 7, kGuideShadow, 3);
        p.StrokeCircle(at, 7, Color{1, 1, 1, 0.9f}, 1.5f);
        if (sample_.valid) {
            const int units = VideoFeed::Get().Opt().units;
            const scopes::Rgb& s = sample_.rgb;
            const scopes::Ycc y = scopes::ToYcc(s.r, s.g, s.b, scopes::CoeffsOf(ScopeMatrix()));
            float hue = 0, sat = 0;
            scopes::HueSat(s, &hue, &sat);
            wchar_t hex[16], hs[48], pos[48];
            swprintf_s(hex, L"#%02X%02X%02X", static_cast<int>(std::lround(s.r * 255)), static_cast<int>(std::lround(s.g * 255)),
                       static_cast<int>(std::lround(s.b * 255)));
            swprintf_s(hs, L"%.0f°  ·  %.0f %%", hue, sat * 100);
            swprintf_s(pos, L"%d, %d", sample_.px, sample_.py);
            const std::pair<std::wstring, std::wstring> rows[] = {
                {L"R", Level(s.r, units)}, {L"G", Level(s.g, units)}, {L"B", Level(s.b, units)},
                {L"Y", Level(y.y, units)}, {Tr(L"Hue · sat"), hs},  {L"Hex", hex},
                {L"x, y", pos}};
            const float pad = 10, rowH = 17, labelW = 64, valueW = 92;
            const float w = pad * 2 + 28 + labelW + valueW, h = pad * 2 + rowH * 7;
            Rect box{at.x + 18, at.y + 18, w, h};
            if (box.Right() > video.Right() - 8) box.x = at.x - 18 - w;
            if (box.Bottom() > video.Bottom() - (chromeShown ? 80 : 8)) box.y = at.y - 18 - h;
            box.x = std::round(box.x), box.y = std::round(box.y);
            Chip(p, box);
            p.Fill({box.x + pad, box.y + pad + 2, 20, h - 2 * pad - 4}, Color{s.r, s.g, s.b, 1}, kRadiusSmall);
            p.Stroke({box.x + pad, box.y + pad + 2, 20, h - 2 * pad - 4}, P().line, kRadiusSmall);
            float ry = box.y + pad;
            for (const auto& [label, value] : rows) {
                p.Text(label, {box.x + pad + 28, ry, labelW, rowH}, TextStyle::Small, P().textSecondary);
                p.Text(value, {box.x + pad + 28 + labelW, ry, valueW, rowH}, TextStyle::MonoSmall, P().textPrimary,
                       HAlign::Trailing);
                ry += rowH;
            }
        }
    }
    p.PopClip();
}

// --- the menu ---------------------------------------------------------------------------------

MenuItem Colorist::Menu() {
    MenuItem menu{Tr(L"Colorist"), L"", "colorist"};
    const bool pic = HasPicture();
    MenuItem scopes{Tr(L"Video scopes"), ShortcutText(Action::ColoristScopes), "waveform_twotone"};
    scopes.checked = PanelWindowOpen("scopes");
    scopes.action = [] { Run(Action::ColoristScopes); };
    menu.submenu.push_back(std::move(scopes));
    menu.submenu.push_back(MenuItem::Separator());
    const struct {
        ColoristView v;
        Action a;
    } views[] = {{ColoristView::None, Action::ColoristViewOff}, {ColoristView::FalseColor, Action::ColoristFalseColor},
                 {ColoristView::Zebra, Action::ColoristZebras},  {ColoristView::Clip, Action::ColoristClipping},
                 {ColoristView::Luma, Action::None},             {ColoristView::Red, Action::None},
                 {ColoristView::Green, Action::None},            {ColoristView::Blue, Action::None}};
    for (const auto& [v, a] : views) {
        if (v == ColoristView::Luma) menu.submenu.push_back(MenuItem::Separator());
        MenuItem m{ViewName(v), a == Action::None ? std::wstring() : ShortcutText(a)};
        m.radio = true;
        m.checked = view_ == v;
        m.enabled = pic || v == ColoristView::None;
        const ColoristView view = v;
        m.action = [view] { Colorist::Get().SetView(view); };
        menu.submenu.push_back(std::move(m));
    }
    menu.submenu.push_back(MenuItem::Separator());
    MenuItem guides{Tr(L"Frame guides"), ShortcutText(Action::ColoristGuides), "grid"};
    guides.checked = guides_;
    guides.enabled = pic;
    guides.action = [] { Run(Action::ColoristGuides); };
    menu.submenu.push_back(std::move(guides));
    MenuItem picker{Tr(L"Colour picker"), ShortcutText(Action::ColoristPicker)};
    picker.checked = picker_;
    picker.enabled = pic;
    picker.action = [] { Run(Action::ColoristPicker); };
    menu.submenu.push_back(std::move(picker));
    menu.submenu.push_back(MenuItem::Separator());
    MenuItem gradeWin{Tr(L"Color grading"), ShortcutText(Action::ColoristGrade), "colorist"};
    gradeWin.checked = PanelWindowOpen("grade");
    gradeWin.action = [] { Run(Action::ColoristGrade); };
    menu.submenu.push_back(std::move(gradeWin));
    MenuItem gradeOn{Tr(L"Apply the grade"), ShortcutText(Action::ColoristGradeBypass)};
    gradeOn.checked = Cfg().GetBool("colorist.gradeOn");
    gradeOn.action = [] { Run(Action::ColoristGradeBypass); };
    menu.submenu.push_back(std::move(gradeOn));
    MenuItem compare{Tr(L"Before / after"), ShortcutText(Action::ColoristCompare)};
    compare.checked = compare_;
    compare.enabled = pic;
    compare.action = [] { Run(Action::ColoristCompare); };
    menu.submenu.push_back(std::move(compare));
    menu.submenu.push_back(MenuItem::Separator());
    MenuItem settingsItem{Tr(L"Colorist settings…"), L"", "settings"};
    settingsItem.action = [] { TheApp().OpenSettings("colorist"); };
    menu.submenu.push_back(std::move(settingsItem));
    return menu;
}

}  // namespace app
