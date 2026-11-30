#include "app/player/GradeView.h"

#include "Util.h"
#include "app/Actions.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/player/Colorist.h"
#include "app/player/DetachedWindows.h"
#include "core/Json.h"
#include "core/Paths.h"
#include "core/SettingsSchema.h"
#include "gfx/Gpu.h"
#include "ui/Controls.h"
#include "ui/Host.h"
#include "video/Grade.h"
#include "video/Scopes.h"

#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace app {

using namespace ui;

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr Color kScreen{0.035f, 0.037f, 0.042f, 1};  // as the scopes' screens
constexpr Color kGrid{1, 1, 1, 0.09f};
constexpr Color kGridStrong{1, 1, 1, 0.22f};

Config& Settings() {
    return TheApp().config();
}

grade::Grade Current() {
    return settings::GradeOf(Settings());
}

// "−0.12" with a real minus.
std::wstring Num(double v, int decimals) {
    wchar_t t[32];
    swprintf_s(t, L"%.*f", decimals, std::fabs(v) < 0.5 * std::pow(10.0, -decimals) ? 0.0 : v);
    std::wstring s = t;
    if (!s.empty() && s[0] == L'-') s = L"−" + s.substr(1);
    return s;
}

// The hue at a direction of the chroma plane, as the vectorscope shows it (red up and a little left).
Color HueColor(float cb, float cr) {
    const scopes::Coeffs k = scopes::CoeffsOf(scopes::Matrix::Bt709);
    float r, g, b;
    scopes::ToRgb({0.5f, cb, cr}, k, &r, &g, &b);
    const float lo = std::min({r, g, b}), hi = std::max({r, g, b}), span = std::max(1e-4f, hi - lo);
    return {(r - lo) / span * 0.85f + 0.1f, (g - lo) / span * 0.85f + 0.1f, (b - lo) / span * 0.85f + 0.1f, 1};
}

// A drag in the grade remembers where it began, so a lost capture (Alt+Tab) puts it back; its start
// is a step of the undo history.
struct DragStart {
    std::string key;
    json::Value value;
    void Take(const char* k) {
        GradeCheckpoint();
        key = k;
        value = Settings().Get(k);
    }
    void Restore() const {
        if (!key.empty()) Settings().Set(key, value);
    }
};

// A turn of the mouse wheel is one step of the history, not one for each notch.
void WheelCheckpoint() {
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - last > 600) GradeCheckpoint();
    last = now;
}

void Write(const char* key, const grade::Wheel& w) {
    if (w.Neutral()) Settings().Reset(key);
    else Settings().SetString(key, grade::FormatWheel(w));
}

// --- a colour wheel: lift, gamma, gain or offset --------------------------------------------------

class ColorWheel : public Widget {
public:
    // `rim`: the chroma at the wheel's edge; `masterPer100`: the master's change per 100 DIP of drag.
    ColorWheel(const char* key, const wchar_t* title, float rim, float masterPer100, bool gain)
        : key_(key), title_(title), rim_(rim), masterPer100_(masterPer100), gain_(gain) {
        interactive = true;
        width = Length::Grow();
        height = Length::Grow();
        tooltip = Tr(L"Drag the point to tint, drag the bar under the wheel for the master. Shift: finer. Double click: reset.");
    }

    void Paint(Painter& p) override {
        Layout();
        const grade::Wheel w = grade::ParseWheel(Settings().GetString(key_));
        // Title and reset.
        p.Text(Tr(title_), {rect.x, title_y_, rect.w - 24, 18}, TextStyle::SmallMedium, P().textSecondary, HAlign::Center);
        p.Icon("refresh", reset_, w.Neutral() ? P().textTertiary.Fade(0.5f) : P().textSecondary);
        // The disc: the hue ring, a dark middle, the cross.
        const Point c{disc_.Cx(), disc_.Cy()};
        const float rad = disc_.w / 2;
        p.FillCircle(c, rad, kScreen);
        ID2D1DeviceContext5* ctx = p.Ctx();
        gfx::ComPtr<ID2D1SolidColorBrush> brush;
        ctx->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &brush);
        if (brush) {
            brush->SetOpacity(p.Opacity());
            const int n = 96;
            for (int i = 0; i < n; ++i) {
                const float a0 = 2 * kPi * i / n, a1 = 2 * kPi * (i + 1.2f) / n, am = (a0 + a1) / 2;
                const Color col = HueColor(std::cos(am) * 0.5f, std::sin(am) * 0.5f);
                brush->SetColor(col.D2D());
                const float rr = rad - 4;
                ctx->DrawLine({c.x + std::cos(a0) * rr, c.y - std::sin(a0) * rr}, {c.x + std::cos(a1) * rr, c.y - std::sin(a1) * rr},
                              brush.Get(), 5);
            }
        }
        p.StrokeCircle(c, rad * 0.5f, kGrid);
        p.Line({c.x - rad + 10, c.y}, {c.x + rad - 10, c.y}, kGrid);
        p.Line({c.x, c.y - rad + 10}, {c.x, c.y + rad - 10}, kGrid);
        // The point: where the colour part pushes, with a line from the middle.
        const Point at = PuckPos(w);
        const bool moved = std::fabs(at.x - c.x) > 0.5f || std::fabs(at.y - c.y) > 0.5f;
        if (moved) p.Line(c, at, Color{1, 1, 1, 0.5f}, 1.5f);
        p.FillCircle(at, 6, moved ? HueColor((at.x - c.x) / Range(), -(at.y - c.y) / Range()) : Color{0.8f, 0.8f, 0.8f, 1});
        p.StrokeCircle(at, 6, Color{1, 1, 1, 0.9f}, 1.5f);
        // The master: a bar with ticks that scroll as it is dragged, like a jog wheel.
        p.Fill(master_, kScreen, master_.h / 2);
        const float shift = std::fmod(w.y / masterPer100_ * 100, 8.0f);
        p.PushRoundClip(master_, master_.h / 2);
        for (float x = master_.x - 8 + shift; x < master_.Right() + 8; x += 8)
            p.Fill({std::round(x), master_.y + 5, 1, master_.h - 10}, kGridStrong);
        p.PopClip();
        if (w.y != 0) {
            const float k = std::clamp(w.y / (masterPer100_ * 3), -1.0f, 1.0f);
            const float mid = master_.Cx(), x = mid + k * master_.w / 2;
            p.Fill({std::min(mid, x), master_.Bottom() - 3, std::fabs(x - mid), 2}, P().accent);
        }
        // Y R G B, as the master and each channel's sum (gain as a factor).
        const float base = gain_ ? 1.0f : 0.0f;
        const std::wstring vals[4] = {Num(base + w.y, 2), Num(base + w.R(), 2), Num(base + w.G(), 2), Num(base + w.B(), 2)};
        const Color cols[4] = {P().textPrimary, Color::Hex(0xFF6B5E), Color::Hex(0x5BD66A), Color::Hex(0x6E9CFF)};
        const float cw = numbers_.w / 4;
        for (int i = 0; i < 4; ++i) {
            p.Text(i == 0 ? L"Y" : i == 1 ? L"R" : i == 2 ? L"G" : L"B", {numbers_.x + cw * i, numbers_.y, cw, 14},
                   TextStyle::Micro, P().textTertiary, HAlign::Center);
            p.Text(vals[i], {numbers_.x + cw * i, numbers_.y + 14, cw, 18}, TextStyle::MonoSmall, cols[i], HAlign::Center);
        }
    }

    bool OnMouseDown(const MouseEvent& e) override {
        if (e.button != MouseButton::Left) return false;
        Layout();
        start_.Take(key_);
        if (reset_.Inset(-4).Contains(e.x, e.y)) {
            Settings().Reset(key_);
            return true;
        }
        lastX_ = e.x, lastY_ = e.y;
        const float dx = e.x - disc_.Cx(), dy = e.y - disc_.Cy();
        if (std::sqrt(dx * dx + dy * dy) <= disc_.w / 2) drag_ = Drag::Puck;
        else if (master_.Inset(-6).Contains(e.x, e.y)) drag_ = Drag::Master;
        else return false;
        if (drag_ == Drag::Puck && !e.mods.shift) MovePuckTo(e.x, e.y);
        return true;
    }

    bool OnMouseMove(const MouseEvent& e) override {
        if (drag_ == Drag::None) return false;
        const float fine = e.mods.shift ? 0.15f : 1.0f;
        grade::Wheel w = grade::ParseWheel(Settings().GetString(key_));
        if (drag_ == Drag::Master) {
            w.y += (e.x - lastX_) * fine * masterPer100_ / 100;
            w.y = std::clamp(w.y, -2.0f, 2.0f);
            Write(key_, w);
        } else if (e.mods.shift) {
            // Fine: moves by the pointer's motion, not to it.
            const Point at = PuckPos(w);
            MovePuckTo(at.x + (e.x - lastX_) * fine, at.y + (e.y - lastY_) * fine);
        } else {
            MovePuckTo(e.x, e.y);
        }
        lastX_ = e.x, lastY_ = e.y;
        return true;
    }

    bool OnMouseUp(const MouseEvent& e) override {
        if (drag_ == Drag::None) return false;
        if (e.cancelled) start_.Restore();
        drag_ = Drag::None;
        return true;
    }

    bool OnDoubleClick(const MouseEvent& e) override {
        Layout();
        grade::Wheel w = grade::ParseWheel(Settings().GetString(key_));
        if (master_.Inset(-6).Contains(e.x, e.y)) w.y = 0;
        else w.r = w.g = w.b = 0;
        Write(key_, w);
        drag_ = Drag::None;
        return true;
    }

    bool OnWheel(const WheelEvent& e) override {
        WheelCheckpoint();
        grade::Wheel w = grade::ParseWheel(Settings().GetString(key_));
        w.y = std::clamp(w.y + e.delta * masterPer100_ * (e.mods.shift ? 0.01f : 0.05f), -2.0f, 2.0f);
        Write(key_, w);
        return true;
    }

private:
    enum class Drag { None, Puck, Master };

    void Layout() {
        const float numbersH = 34, masterH = 18;
        const float side = std::max(40.0f, std::min(rect.w - 8, rect.h - 24 - masterH - numbersH - 14));
        // The title, the disc, the master and the numbers, together in the middle of the height.
        const float total = 24 + side + 8 + masterH + 6 + numbersH;
        const float top = std::round(rect.y + std::max(0.0f, (rect.h - total) / 2));
        title_y_ = top;
        reset_ = {rect.Right() - 20, top, 18, 18};
        disc_ = {std::round(rect.Cx() - side / 2), top + 24, side, side};
        master_ = {rect.Cx() - std::min(rect.w - 8, side) / 2, disc_.Bottom() + 8, std::min(rect.w - 8, side), masterH};
        numbers_ = {rect.x, master_.Bottom() + 6, rect.w, numbersH};
    }

    float Range() const { return disc_.w / 2 / rim_; }  // DIP per unit of chroma

    Point PuckPos(const grade::Wheel& w) const {
        const scopes::Ycc y = scopes::ToYcc(w.r, w.g, w.b, scopes::CoeffsOf(scopes::Matrix::Bt709));
        float dx = y.cb * Range(), dy = -y.cr * Range();
        const float len = std::sqrt(dx * dx + dy * dy), maxLen = disc_.w / 2 - 6;
        if (len > maxLen) dx *= maxLen / len, dy *= maxLen / len;
        return {disc_.Cx() + dx, disc_.Cy() + dy};
    }

    void MovePuckTo(float x, float y) {
        float dx = x - disc_.Cx(), dy = y - disc_.Cy();
        const float len = std::sqrt(dx * dx + dy * dy), maxLen = disc_.w / 2 - 6;
        if (len > maxLen) dx *= maxLen / len, dy *= maxLen / len;
        // Snap to the middle within 3 DIP: back to no tint without a double click.
        if (std::sqrt(dx * dx + dy * dy) < 3) dx = dy = 0;
        const float cb = dx / Range(), cr = -dy / Range();
        float r, g, b;
        scopes::ToRgb({0, cb, cr}, scopes::CoeffsOf(scopes::Matrix::Bt709), &r, &g, &b);  // no change of luma
        grade::Wheel w = grade::ParseWheel(Settings().GetString(key_));
        w.r = r, w.g = g, w.b = b;
        Write(key_, w);
    }

    const char* key_;
    const wchar_t* title_;
    float rim_, masterPer100_;
    bool gain_;
    Rect disc_, master_, numbers_, reset_;
    float title_y_ = 0;
    Drag drag_ = Drag::None;
    float lastX_ = 0, lastY_ = 0;
    DragStart start_;
};

// --- a value you drag sideways: contrast, pivot, saturation, hue, temperature, tint ------------

class ScrubField : public Widget {
public:
    struct Def {
        const char* key;
        const wchar_t* label;
        double perDip;  // change per DIP of drag
        std::function<std::wstring(double)> format;
    };
    explicit ScrubField(Def def) : def_(std::move(def)) {
        interactive = true;
        width = Length::Grow();
        height = Length::Px(46);
        cursor = IDC_SIZEWE;
        tooltip = Tr(L"Drag sideways to change, Shift: finer. Double click: reset.");
    }

    void Paint(Painter& p) override {
        const double v = Settings().GetDouble(def_.key);
        const settings::Item* item = settings::FindItem(def_.key);
        const bool changed = item && std::fabs(v - item->def.AsNumber()) > 1e-9;
        p.Text(Tr(def_.label), {rect.x, rect.y, rect.w, 16}, TextStyle::Micro, P().textTertiary, HAlign::Center);
        const Rect box{rect.x + 4, rect.y + 18, rect.w - 8, 26};
        p.Fill(box, drag_ || hot_ ? P().hover : P().bgDeep, kRadiusControl);
        p.Text(def_.format(v), box, TextStyle::MonoSmall, changed ? P().accent : P().textPrimary, HAlign::Center);
    }

    void OnMouseEnter() override {
        hot_ = true;
        Invalidate();
    }
    void OnMouseLeave() override {
        hot_ = false;
        Invalidate();
    }

    bool OnMouseDown(const MouseEvent& e) override {
        if (e.button != MouseButton::Left) return false;
        drag_ = true;
        lastX_ = e.x;
        start_.Take(def_.key);
        return true;
    }
    bool OnMouseMove(const MouseEvent& e) override {
        if (!drag_) return false;
        Change((e.x - lastX_) * def_.perDip * (e.mods.shift ? 0.1 : 1.0));
        lastX_ = e.x;
        return true;
    }
    bool OnMouseUp(const MouseEvent& e) override {
        if (!drag_) return false;
        if (e.cancelled) start_.Restore();
        drag_ = false;
        Invalidate();
        return true;
    }
    bool OnDoubleClick(const MouseEvent&) override {
        Settings().Reset(def_.key);
        drag_ = false;
        return true;
    }
    bool OnWheel(const WheelEvent& e) override {
        WheelCheckpoint();
        Change(e.delta * def_.perDip * (e.mods.shift ? 2 : 10));
        return true;
    }

private:
    void Change(double d) {
        if (d == 0) return;
        Settings().SetDouble(def_.key, Settings().GetDouble(def_.key) + d);
    }

    Def def_;
    bool drag_ = false, hot_ = false;
    float lastX_ = 0;
    DragStart start_;
};

// --- custom curves ------------------------------------------------------------------------------

constexpr const char* kCurveKeys[grade::kCurveCount] = {"colorist.gradeCurveY", "colorist.gradeCurveR",
                                                         "colorist.gradeCurveG", "colorist.gradeCurveB"};

Color CurveColor(int ch) {
    switch (ch) {
        case grade::kCurveR: return Color::Hex(0xFF5A4E);
        case grade::kCurveG: return Color::Hex(0x4FD164);
        case grade::kCurveB: return Color::Hex(0x5E8DFF);
        default: return Color{0.92f, 0.94f, 1, 1};
    }
}

class CurveEditor : public Widget {
public:
    CurveEditor() {
        interactive = true;
        width = Length::Grow();
        height = Length::Grow();
        tooltip = Tr(L"Click to add a point and drag it. Right click a point: remove it.");
    }

    void Paint(Painter& p) override {
        Layout();
        // The channel buttons and the reset.
        const wchar_t* names[grade::kCurveCount] = {L"Y", L"R", L"G", L"B"};
        for (int i = 0; i < grade::kCurveCount; ++i) {
            const bool on = i == channel_;
            const bool used = !grade::CurveIsIdentity(grade::ParseCurve(Settings().GetString(kCurveKeys[i])));
            p.Fill(tabs_[i], on ? P().bgSelected : P().bgDeep, kRadiusControl);
            p.Text(names[i], tabs_[i], TextStyle::SmallMedium, on ? CurveColor(i) : P().textSecondary, HAlign::Center);
            if (used) p.FillCircle({tabs_[i].Right() - 5, tabs_[i].y + 5}, 2.5f, CurveColor(i));
        }
        p.Icon("refresh", reset_, P().textSecondary);
        // The plot: grid, diagonal, the other curves faint, this one bright with its points.
        p.Fill(plot_, kScreen, kRadiusSmall);
        for (int i = 1; i < 4; ++i) {
            p.Fill({std::round(plot_.x + plot_.w * i / 4), plot_.y, 1, plot_.h}, kGrid);
            p.Fill({plot_.x, std::round(plot_.y + plot_.h * i / 4), plot_.w, 1}, kGrid);
        }
        p.Line({plot_.x, plot_.Bottom()}, {plot_.Right(), plot_.y}, kGrid);
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < grade::kCurveCount; ++i) {
                if ((i == channel_) != (pass == 1)) continue;
                const grade::Curve curve = grade::ParseCurve(Settings().GetString(kCurveKeys[i]));
                if (i != channel_ && grade::CurveIsIdentity(curve)) continue;
                const grade::CurveSamples s = grade::SampleCurve(curve);
                const Color col = CurveColor(i).Fade(i == channel_ ? 1.0f : 0.35f);
                Point prev{};
                for (int k = 0; k <= 64; ++k) {
                    const float x = k / 64.0f;
                    const Point pt = ToPlot(x, grade::EvalSamples(s, x));
                    if (k > 0) p.Line(prev, pt, col, i == channel_ ? 2.0f : 1.0f);
                    prev = pt;
                }
                if (i == channel_)
                    for (const grade::CurvePoint& cp : Points()) {
                        const Point pt = ToPlot(cp.x, cp.y);
                        p.FillCircle(pt, 4.5f, kScreen);
                        p.StrokeCircle(pt, 4.5f, col, 1.5f);
                    }
            }
    }

    bool OnMouseDown(const MouseEvent& e) override {
        Layout();
        for (int i = 0; i < grade::kCurveCount; ++i)
            if (tabs_[i].Contains(e.x, e.y)) {
                channel_ = i;
                Invalidate();
                return true;
            }
        GradeCheckpoint();
        if (reset_.Inset(-4).Contains(e.x, e.y)) {
            Settings().Reset(kCurveKeys[channel_]);
            return true;
        }
        if (!plot_.Inset(-8).Contains(e.x, e.y)) return false;
        grade::Curve pts = Points();
        const int hit = HitPoint(pts, e.x, e.y);
        if (e.button == MouseButton::Right) {
            // Remove a point; the two ends stay.
            if (hit > 0 && hit < static_cast<int>(pts.size()) - 1) {
                pts.erase(pts.begin() + hit);
                Store(pts);
            }
            return true;
        }
        if (e.button != MouseButton::Left) return false;
        start_.Take(kCurveKeys[channel_]);
        if (hit >= 0) {
            drag_ = hit;
        } else if (pts.size() < 16) {
            // A new point on the curve where it is now.
            const float x = std::clamp((e.x - plot_.x) / plot_.w, 0.01f, 0.99f);
            const float y = grade::EvalSamples(grade::SampleCurve(pts), x);
            pts.push_back({x, y});
            std::sort(pts.begin(), pts.end(), [](const grade::CurvePoint& a, const grade::CurvePoint& b) { return a.x < b.x; });
            for (size_t i = 0; i < pts.size(); ++i)
                if (pts[i].x == x) drag_ = static_cast<int>(i);
            Store(pts);
        }
        return true;
    }

    bool OnMouseMove(const MouseEvent& e) override {
        if (drag_ < 0) return false;
        grade::Curve pts = Points();
        if (drag_ >= static_cast<int>(pts.size())) return true;
        const float y = std::clamp((plot_.Bottom() - e.y) / plot_.h, 0.0f, 1.0f);
        float x = (e.x - plot_.x) / plot_.w;
        const bool end = drag_ == 0 || drag_ == static_cast<int>(pts.size()) - 1;
        if (end) x = pts[static_cast<size_t>(drag_)].x;  // the ends move only up and down
        else x = std::clamp(x, pts[static_cast<size_t>(drag_ - 1)].x + 0.01f, pts[static_cast<size_t>(drag_ + 1)].x - 0.01f);
        pts[static_cast<size_t>(drag_)] = {x, y};
        Store(pts);
        return true;
    }

    bool OnMouseUp(const MouseEvent& e) override {
        if (drag_ < 0) return false;
        if (e.cancelled) start_.Restore();
        drag_ = -1;
        return true;
    }

private:
    void Layout() {
        const float tabW = 30, tabH = 24;
        for (int i = 0; i < grade::kCurveCount; ++i) tabs_[i] = {rect.x + i * (tabW + 4), rect.y, tabW, tabH};
        reset_ = {rect.Right() - 20, rect.y + 3, 18, 18};
        const float side = std::max(60.0f, std::min(rect.w, rect.h - tabH - 8));
        plot_ = {std::round(rect.Cx() - side / 2), rect.y + tabH + 8, side, side};
    }

    // The channel's points, the two ends always there.
    grade::Curve Points() const {
        grade::Curve pts = grade::ParseCurve(Settings().GetString(kCurveKeys[channel_]));
        if (pts.size() < 2) pts = {{0, 0}, {1, 1}};
        if (pts.front().x > 0) pts.insert(pts.begin(), {0, pts.front().y});
        if (pts.back().x < 1) pts.push_back({1, pts.back().y});
        return pts;
    }

    void Store(const grade::Curve& pts) {
        const std::string text = grade::FormatCurve(pts);
        if (text.empty()) Settings().Reset(kCurveKeys[channel_]);
        else Settings().SetString(kCurveKeys[channel_], text);
    }

    int HitPoint(const grade::Curve& pts, float x, float y) const {
        for (size_t i = 0; i < pts.size(); ++i) {
            const Point pt = ToPlot(pts[i].x, pts[i].y);
            if (std::fabs(pt.x - x) <= 8 && std::fabs(pt.y - y) <= 8) return static_cast<int>(i);
        }
        return -1;
    }

    Point ToPlot(float x, float y) const { return {plot_.x + x * plot_.w, plot_.Bottom() - y * plot_.h}; }

    int channel_ = grade::kCurveY;
    int drag_ = -1;
    Rect tabs_[grade::kCurveCount], plot_, reset_;
    DragStart start_;
};

// --- files: the input LUT and the grade saved as a LUT -------------------------------------------

std::wstring PickCube(HWND owner, bool save, const std::wstring& current) {
    gfx::ComPtr<IFileDialog> dlg;
    if (FAILED(Host::CoCreateDialog(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&dlg))))
        return {};
    const std::wstring name = Tr(L"3D LUT (.cube)");
    const COMDLG_FILTERSPEC types[] = {{name.c_str(), L"*.cube"}};
    dlg->SetFileTypes(1, types);
    dlg->SetDefaultExtension(L"cube");
    FILEOPENDIALOGOPTIONS opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | (save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST));
    if (save) dlg->SetFileName(current.c_str());
    if (FAILED(dlg->Show(owner))) return {};
    gfx::ComPtr<IShellItem> item;
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(dlg->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        out = path;
        CoTaskMemFree(path);
    }
    return out;
}

const char* const kGradeKeys[] = {"colorist.gradeLift", "colorist.gradeGamma", "colorist.gradeGain", "colorist.gradeOffset",
                                  "colorist.gradeContrast", "colorist.gradePivot", "colorist.gradeSaturation",
                                  "colorist.gradeHue", "colorist.gradeTemperature", "colorist.gradeTint",
                                  "colorist.gradeCurveY", "colorist.gradeCurveR", "colorist.gradeCurveG",
                                  "colorist.gradeCurveB"};

struct SavedLook {
    std::string name;
    json::Value values = json::Value::MakeObject();
};

std::wstring LooksPath() {
    return DataFilePath(L"grades.json");
}

std::vector<SavedLook> LoadSavedLooks() {
    std::vector<SavedLook> out;
    const std::wstring path = LooksPath();
    if (path.empty()) return out;
    std::string raw;
    if (!json::ReadFileUtf8(path, &raw)) return out;
    auto doc = json::Parse(raw);
    if (!doc || !doc->IsObject()) return out;
    const json::Value* arr = doc->Find("looks");
    if (!arr || !arr->IsArray()) return out;
    for (const json::Value& item : arr->AsArray()) {
        if (!item.IsObject()) continue;
        std::string name = item.GetString("name");
        const json::Value* vals = item.Find("values");
        if (name.empty() || !vals || !vals->IsObject()) continue;
        out.push_back({std::move(name), *vals});
    }
    return out;
}

void WriteSavedLooks(const std::vector<SavedLook>& looks) {
    const std::wstring path = LooksPath();
    if (path.empty()) return;
    json::Value arr = json::Value::MakeArray();
    for (const SavedLook& l : looks) {
        json::Value entry = json::Value::MakeObject();
        entry.Set("name", l.name);
        entry.Set("values", l.values);
        arr.Push(std::move(entry));
    }
    json::Value doc = json::Value::MakeObject();
    doc.Set("version", 1);
    doc.Set("looks", std::move(arr));
    json::WriteFileAtomic(path, json::Serialize(doc, true));
}

json::Value CaptureCurrentLookValues() {
    json::Value vals = json::Value::MakeObject();
    for (const char* k : kGradeKeys) {
        if (!Settings().IsDefault(k)) vals.Set(k, Settings().Get(k));
    }
    return vals;
}

void ApplyLookValues(const json::Value& vals) {
    GradeCheckpoint();
    Settings().SetBool("colorist.gradeOn", true);
    for (const char* k : kGradeKeys) {
        if (const json::Value* v = vals.Find(k))
            Settings().Set(k, *v);
        else
            Settings().Reset(k);
    }
}

void PromptSaveLook(Host* owner) {
    if (!owner || Host::Automation()) return;
    auto dlg = std::make_unique<Dialog>(Tr(L"Save look"), 400);
    Dialog* dlgPtr = dlg.get();
    auto* edit = dlg->Body()->Add<TextBox>(Tr(L"Look name"));
    edit->width = Length::Grow();
    edit->height = Length::Px(34);
    dlg->Footer()->Add<Spacer>();
    dlg->Footer()->Add<Button>(Tr(L"Cancel"), ButtonKind::Ghost)->onClick = [dlgPtr] { dlgPtr->Close(); };
    auto* save = dlg->Footer()->Add<Button>(Tr(L"Save"), ButtonKind::Primary);
    auto commit = [owner, edit, dlgPtr] {
        std::wstring text = edit->Text();
        while (!text.empty() && text.front() == L' ') text.erase(text.begin());
        while (!text.empty() && text.back() == L' ') text.pop_back();
        if (text.empty()) return;
        const std::string utf8 = WideToUtf8(text);
        std::vector<SavedLook> looks = LoadSavedLooks();
        json::Value vals = CaptureCurrentLookValues();
        bool replaced = false;
        for (SavedLook& l : looks) {
            if (l.name == utf8) {
                l.values = std::move(vals);
                replaced = true;
                break;
            }
        }
        if (!replaced) looks.push_back({utf8, std::move(vals)});
        WriteSavedLooks(looks);
        ShowToast(owner, Fmt(Tr(L"Saved look “{0}”"), {text}), "save");
        dlgPtr->Close();
    };
    edit->onSubmit = [commit](const std::wstring&) { commit(); };
    save->onClick = commit;
    ShowDialog(owner, std::move(dlg));
    owner->SetFocus(edit);
}

// --- the window's content ------------------------------------------------------------------------

class Card : public Widget {
public:
    explicit Card(const wchar_t* title) : title_(title) {
        dir = Dir::Column;
        pad = {12, 36, 12, 12};
        gap = 8;
    }
    void Paint(Painter& p) override {
        p.Fill(rect, P().bgPanel, kRadiusCard);
        p.Text(Tr(title_), {rect.x + 14, rect.y + 10, rect.w - 28, 18}, TextStyle::SmallMedium, P().textSecondary);
    }

private:
    const wchar_t* title_;
};

class GradeView : public Widget {
public:
    GradeView() {
        width = Length::Grow();
        height = Length::Grow();
        dir = Dir::Column;
        pad = {8, 8, 8, 8};
        gap = 8;

        // The bar: the grade on or off, before / after, reset; the LUT; save as LUT.
        auto* bar = Add<Widget>();
        bar->dir = Dir::Row;
        bar->align = Align::Center;
        bar->gap = 8;
        bar->width = Length::Grow();
        bar->height = Length::Px(36);
        on_ = bar->Add<Toggle>(Settings().GetBool("colorist.gradeOn"));
        on_->onChange = [](bool v) { Settings().SetBool("colorist.gradeOn", v); };
        on_->tooltip = WithKey(Tr(L"Apply the grade"), Action::ColoristGradeBypass);
        bar->Add<Label>(Tr(L"Grade"), TextStyle::Body, Tone::Primary);
        compare_ = bar->Add<Button>(Tr(L"Before / after"), ButtonKind::Outline);
        compare_->tooltip = WithKey(Tr(L"The picture as it was on the left, graded on the right; drag the line on the video"),
                                    Action::ColoristCompare);
        compare_->onClick = [] { Run(Action::ColoristCompare); };
        balance_ = bar->Add<Button>(Tr(L"White balance"), ButtonKind::Outline);
        balance_->tooltip = Tr(L"Then click something on the video that should be grey or white: the gain wheel takes its tint away");
        balance_->onClick = [] { Colorist::Get().SetBalancePick(!Colorist::Get().BalancePick()); };
        auto* reset = bar->Add<Button>(Tr(L"Reset all"), ButtonKind::Ghost, "refresh");
        reset->tooltip = Tr(L"Every wheel, value and curve back to neutral");
        reset->onClick = [] {
            GradeCheckpoint();
            for (const char* k : kGradeKeys) Settings().Reset(k);
        };
        auto* looks = bar->Add<Button>(Tr(L"Looks"), ButtonKind::Ghost, "colorist");
        looks->tooltip = Tr(L"Apply a starter or saved grade look");
        looks->onClick = [looks] {
            std::vector<MenuItem> items;
            struct BuiltinLook {
                const wchar_t* label;
                json::Value (*build)();
            };
            const BuiltinLook builtins[] = {
                {L"Clean Contrast",
                 [] {
                     json::Value v = json::Value::MakeObject();
                     v.Set("colorist.gradeContrast", 1.12);
                     v.Set("colorist.gradePivot", 0.435);
                     v.Set("colorist.gradeSaturation", 1.06);
                     v.Set("colorist.gradeCurveY", "0,0;0.25,0.22;0.75,0.78;1,1");
                     return v;
                 }},
                {L"Warm Film",
                 [] {
                     json::Value v = json::Value::MakeObject();
                     v.Set("colorist.gradeLift", "0,0.008,0.015,0");
                     v.Set("colorist.gradeGamma", "0.01,0,-0.01,0");
                     v.Set("colorist.gradeGain", "0.025,0.01,-0.02,0");
                     v.Set("colorist.gradeContrast", 1.08);
                     v.Set("colorist.gradeSaturation", 0.94);
                     v.Set("colorist.gradeTemperature", 14.0);
                     v.Set("colorist.gradeCurveY", "0,0.02;0.25,0.23;0.75,0.77;1,0.97");
                     return v;
                 }},
                {L"Cool Matte",
                 [] {
                     json::Value v = json::Value::MakeObject();
                     v.Set("colorist.gradeLift", "-0.01,0.005,0.02,0.02");
                     v.Set("colorist.gradeGain", "-0.01,0.005,0.015,0");
                     v.Set("colorist.gradeContrast", 0.95);
                     v.Set("colorist.gradeSaturation", 0.88);
                     v.Set("colorist.gradeTemperature", -12.0);
                     v.Set("colorist.gradeTint", -4.0);
                     v.Set("colorist.gradeCurveY", "0,0.04;0.3,0.3;0.75,0.74;1,0.94");
                     return v;
                 }},
            };
            for (const BuiltinLook& b : builtins) {
                MenuItem m{Tr(b.label)};
                m.action = [build = b.build] { ApplyLookValues(build()); };
                items.push_back(std::move(m));
            }
            const std::vector<SavedLook> saved = LoadSavedLooks();
            if (!saved.empty()) {
                items.push_back(MenuItem::Separator());
                for (const SavedLook& s : saved) {
                    MenuItem m{Utf8ToWide(s.name)};
                    m.action = [vals = s.values] { ApplyLookValues(vals); };
                    items.push_back(std::move(m));
                }
            }
            items.push_back(MenuItem::Separator());
            MenuItem save{Tr(L"Save current look…")};
            save.icon = "save";
            save.action = [h = looks->GetHost()] { PromptSaveLook(h); };
            items.push_back(std::move(save));
            if (!saved.empty()) {
                MenuItem del{Tr(L"Delete look")};
                for (size_t i = 0; i < saved.size(); ++i) {
                    MenuItem sub{Utf8ToWide(saved[i].name)};
                    sub.action = [idx = i, h = looks->GetHost()] {
                        std::vector<SavedLook> all = LoadSavedLooks();
                        if (idx >= all.size()) return;
                        const std::wstring name = Utf8ToWide(all[idx].name);
                        all.erase(all.begin() + static_cast<ptrdiff_t>(idx));
                        WriteSavedLooks(all);
                        if (h) ShowToast(h, Fmt(Tr(L"Deleted look “{0}”"), {name}), "colorist");
                    };
                    del.submenu.push_back(std::move(sub));
                }
                items.push_back(std::move(del));
            }
            if (Host* h = looks->GetHost()) ShowMenu(h, looks->rect, std::move(items), Place::Below, 220);
        };
        bar->Add<Spacer>();
        lut_ = bar->Add<Label>(L"", TextStyle::Small, Tone::Secondary);
        auto* choose = bar->Add<Button>(Tr(L"LUT…"), ButtonKind::Secondary, "folder");
        choose->tooltip = Tr(L"A .cube LUT applied before the grade (camera log to Rec.709 and the like)");
        choose->onClick = [this] {
            const std::wstring path = PickCube(GetHost() ? GetHost()->Hwnd() : nullptr, false, {});
            if (path.empty()) return;
            GradeCheckpoint();
            Settings().SetWString("colorist.lut", path);
        };
        clearLut_ = bar->Add<IconButton>("close", Tr(L"No LUT"), 32, 18);
        clearLut_->onClick = [] {
            GradeCheckpoint();
            Settings().Reset("colorist.lut");
        };
        auto* save = bar->Add<Button>(Tr(L"Save as LUT…"), ButtonKind::Secondary, "save");
        save->tooltip = Tr(L"The grade as a 33-point .cube LUT, for an editor, a camera monitor or another player");
        save->onClick = [this] { SaveLut(); };

        // The wheels with the primaries under them, the curves beside.
        auto* row = Add<Widget>();
        row->dir = Dir::Row;
        row->gap = 8;
        row->width = Length::Grow();
        row->height = Length::Grow();
        auto* primaries = row->Add<Card>(L"Primaries");
        primaries->width = Length::Grow();
        primaries->height = Length::Grow();
        auto* wheels = primaries->Add<Widget>();
        wheels->dir = Dir::Row;
        wheels->gap = 12;
        wheels->width = Length::Grow();
        wheels->height = Length::Grow();
        wheels->Add<ColorWheel>("colorist.gradeLift", L"Lift", 0.15f, 0.25f, false);
        wheels->Add<ColorWheel>("colorist.gradeGamma", L"Gamma", 0.15f, 0.25f, false);
        wheels->Add<ColorWheel>("colorist.gradeGain", L"Gain", 0.3f, 0.5f, true);
        wheels->Add<ColorWheel>("colorist.gradeOffset", L"Offset", 0.15f, 0.25f, false);
        auto* fields = primaries->Add<Widget>();
        fields->dir = Dir::Row;
        fields->gap = 8;
        fields->width = Length::Grow();
        fields->height = Length::Px(46);
        auto num = [](int d) { return [d](double v) { return Num(v, d); }; };
        fields->Add<ScrubField>(ScrubField::Def{"colorist.gradeContrast", L"Contrast", 0.004, num(3)});
        fields->Add<ScrubField>(ScrubField::Def{"colorist.gradePivot", L"Pivot", 0.002, num(3)});
        fields->Add<ScrubField>(ScrubField::Def{"colorist.gradeSaturation", L"Saturation", 0.004,
                                                [](double v) { return Num(v * 100, 1); }});
        fields->Add<ScrubField>(ScrubField::Def{"colorist.gradeHue", L"Hue rotation", 0.5,
                                                [](double v) { return Num(v, 1) + L"°"; }});
        fields->Add<ScrubField>(ScrubField::Def{"colorist.gradeTemperature", L"Temperature", 0.5, num(1)});
        fields->Add<ScrubField>(ScrubField::Def{"colorist.gradeTint", L"Tint", 0.5, num(1)});
        curves_ = row->Add<Card>(L"Curves");
        curves_->height = Length::Grow();
        curves_->Add<CurveEditor>();

        token_ = Settings().Subscribe("colorist.", [this](const std::string& key) {
            if (key == "colorist.gradeOn" && on_->Value() != Settings().GetBool(key)) on_->SetValue(Settings().GetBool(key));
            Sync();
            InvalidateTree();
        });
        coloristConn_ = ScopedConnection(Colorist::Get().changed, Colorist::Get().changed.Connect([this] { Sync(); }));
        Sync();
        onContextMenu = [this](const MouseEvent& e) {
            std::vector<MenuItem> items;
            for (Action a : {Action::ColoristGradeUndo, Action::ColoristGradeRedo}) {
                MenuItem m{Tr(Info(a).label), ShortcutText(a)};
                m.action = [a] { Run(a); };
                items.push_back(std::move(m));
            }
            items.push_back(MenuItem::Separator());
            AppendPanelWindowMenu(GetHost(), items);
            if (!items.empty()) ShowContextMenu(GetHost(), {e.x, e.y}, std::move(items));
        };
    }
    ~GradeView() override { Settings().Unsubscribe(token_); }

    void OnLayout() override {
        // The curves: a square as tall as the row.
        const float rowH = rect.h - 16 - 36 - 8;
        curves_->width = Length::Px(std::round(std::clamp(rowH - 36, 220.0f, rect.w * 0.4f)));
        Widget::OnLayout();
    }

    void Paint(Painter& p) override { p.Fill(rect, P().bgBase); }

    void DebugInfo(std::string& out) const override {
        Widget::DebugInfo(out);
        out += " grade=" + std::string(Current().Neutral() ? "neutral" : "on") + " opts=" +
               std::to_string(grade::ShaderOpts(Current(), 0).size());
    }

private:
    void Sync() {
        const std::wstring lut = Settings().GetWString("colorist.lut");
        const std::wstring name = lut.empty() ? Tr(L"No LUT") : lut.substr(lut.find_last_of(L"\\/") + 1);
        if (lut_->Text() != name) lut_->SetText(name);
        clearLut_->visible = !lut.empty();
        compare_->kind = Colorist::Get().Compare() ? ButtonKind::Primary : ButtonKind::Outline;
        balance_->kind = Colorist::Get().BalancePick() ? ButtonKind::Primary : ButtonKind::Outline;
        InvalidateLayout();
        Invalidate();
    }

    void InvalidateTree() {
        std::function<void(Widget*)> walk = [&walk](Widget* w) {
            w->Invalidate();
            for (const auto& c : w->Children()) walk(c.get());
        };
        walk(this);
    }

    void SaveLut() {
        const std::wstring path = PickCube(GetHost() ? GetHost()->Hwnd() : nullptr, true, L"Moonbow grade.cube");
        if (path.empty()) return;
        const std::string text = grade::CubeText(Current(), 33, "Moonbow grade");
        const bool ok = json::WriteFileAtomic(path, text);
        if (Host* h = GetHost())
            ShowToast(h, ok ? Fmt(Tr(L"Saved: {0}"), {path.substr(path.find_last_of(L"\\/") + 1)}) : Tr(L"Could not save the LUT"),
                      ok ? "save" : "info", 3000);
    }

    Toggle* on_ = nullptr;
    Button* compare_ = nullptr;
    Button* balance_ = nullptr;
    Label* lut_ = nullptr;
    IconButton* clearLut_ = nullptr;
    Widget* curves_ = nullptr;
    Config::Token token_ = 0;
    ScopedConnection coloristConn_;
};

// --- the undo history -----------------------------------------------------------------------------

// Everything a step puts back: the grade's values and the input LUT.
using Snapshot = std::vector<json::Value>;

Snapshot TakeSnapshot() {
    Snapshot s;
    for (const char* k : kGradeKeys) s.push_back(Settings().Get(k));
    s.push_back(Settings().Get("colorist.lut"));
    return s;
}

void PutSnapshot(const Snapshot& s) {
    size_t i = 0;
    for (const char* k : kGradeKeys) Settings().Set(k, s[i++]);
    Settings().Set("colorist.lut", s[i]);
}

std::vector<Snapshot> g_undo, g_redo;
Snapshot g_redoFrom;  // the grade as the last undo left it: redo continues only from there

}  // namespace

void GradeCheckpoint() {
    Snapshot now = TakeSnapshot();
    if (!g_undo.empty() && g_undo.back() == now) return;
    if (g_undo.size() >= 200) g_undo.erase(g_undo.begin());
    g_undo.push_back(std::move(now));
}

bool GradeUndo() {
    const Snapshot now = TakeSnapshot();
    // A press that changed nothing left a step equal to the grade as it is.
    while (!g_undo.empty() && g_undo.back() == now) g_undo.pop_back();
    if (g_undo.empty()) return false;
    if (now != g_redoFrom) g_redo.clear();
    g_redo.push_back(now);
    PutSnapshot(g_undo.back());
    g_undo.pop_back();
    g_redoFrom = TakeSnapshot();
    return true;
}

bool GradeRedo() {
    const Snapshot now = TakeSnapshot();
    if (g_redo.empty() || now != g_redoFrom) {
        g_redo.clear();
        return false;
    }
    g_undo.push_back(now);
    PutSnapshot(g_redo.back());
    g_redo.pop_back();
    g_redoFrom = TakeSnapshot();
    return true;
}

Widget* AddGradeView(Widget* parent) {
    return parent->Add<GradeView>();
}

}  // namespace app
