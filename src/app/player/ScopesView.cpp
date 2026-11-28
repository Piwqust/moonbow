#include "app/player/ScopesView.h"

#include "Util.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/player/Colorist.h"
#include "app/player/DetachedWindows.h"
#include "app/player/VideoFeed.h"
#include "core/SettingsSchema.h"
#include "gfx/Gpu.h"
#include "ui/Controls.h"
#include "ui/Host.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>

namespace app {

using namespace ui;

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr const char* kCardKeys[] = {"colorist.showWaveform", "colorist.showParade", "colorist.showVector",
                                     "colorist.showHistogram", "colorist.showInfo", "colorist.showCie"};
constexpr int kCards = 6;

Config& Settings() {
    return TheApp().config();
}

settings::Lang SchemaLang() {
    return CurrentLanguage() == Language::Russian ? settings::Lang::Ru : settings::Lang::En;
}

// The scope's screen: near black in both themes, like a hardware scope, so the traces' colours read
// true. Its graticule: thin lines at the window's own pixels, major and minor, and quiet labels.
constexpr Color kScreen{0.027f, 0.029f, 0.034f, 1};
constexpr Color kMinor{1, 1, 1, 0.055f};
constexpr Color kMajor{1, 1, 1, 0.13f};
constexpr Color kEdge{1, 1, 1, 0.26f};
constexpr Color kLabel{1, 1, 1, 0.5f};
constexpr Color kTarget{1, 1, 1, 0.55f};
constexpr Color kMark{1, 0.82f, 0.30f, 0.95f};  // the picker's sample on a scope

// --- menus straight from the settings (as the audio meters do) --------------------------------

std::wstring ShortLabel(std::wstring label) {
    const size_t open = label.find(L" (");
    if (open != std::wstring::npos && label.find(L' ', open + 2) != std::wstring::npos) label.resize(open);
    return label;
}

MenuItem CheckItem(const char* key, bool enabled = true) {
    const settings::Item* item = settings::FindItem(key);
    MenuItem m;
    m.label = item ? item->Label(SchemaLang()) : std::wstring();
    m.checked = Settings().GetBool(key);
    m.enabled = enabled;
    const std::string k = key;
    m.action = [k] { Settings().SetBool(k, !Settings().GetBool(k)); };
    return m;
}

MenuItem RadioItem(const char* key) {
    const settings::Item* item = settings::FindItem(key);
    MenuItem m;
    if (!item) return m;
    m.label = item->Label(SchemaLang());
    const std::string cur = Settings().GetString(key), k = key;
    for (const settings::Choice& c : item->choices) {
        MenuItem sub;
        sub.label = c.Label(SchemaLang());
        sub.radio = true;
        sub.checked = c.value == cur;
        sub.action = [k, v = c.value] { Settings().SetString(k, v); };
        if (sub.checked) m.shortcut = ShortLabel(sub.label);
        m.submenu.push_back(std::move(sub));
    }
    return m;
}

void RadioRows(const char* key, std::vector<MenuItem>& items) {
    MenuItem m = RadioItem(key);
    for (MenuItem& sub : m.submenu) items.push_back(std::move(sub));
}

MenuItem ActionItem(std::wstring label, std::function<void()> fn, std::string icon = {}) {
    MenuItem m;
    m.label = std::move(label);
    m.icon = std::move(icon);
    m.action = std::move(fn);
    return m;
}

void CommonOptions(std::vector<MenuItem>& items) {
    items.push_back(RadioItem("colorist.units"));
    items.push_back(RadioItem("colorist.matrix"));
    items.push_back(RadioItem("colorist.rate"));
    items.push_back(ActionItem(Tr(L"Colorist settings…"), [] { TheApp().OpenSettings("colorist"); }, "settings"));
}

// --- pixels ---------------------------------------------------------------------------------------

// Rectangles and lines on whole device pixels, so a 1-pixel line is one pixel, not two half ones.
struct Pixels {
    float s = 1;  // device pixels per DIP
    float Px(float dip) const { return std::round(dip * s); }
    float Dip(float px) const { return px / s; }
    Rect Snap(const Rect& r) const {
        const float x0 = Px(r.x), y0 = Px(r.y), x1 = Px(r.Right()), y1 = Px(r.Bottom());
        return {x0 / s, y0 / s, (x1 - x0) / s, (y1 - y0) / s};
    }
    // A horizontal or vertical hairline through device pixel row / column `px`.
    void HLine(Painter& p, float x, float w, float ypx, Color c) const { p.Fill({x, ypx / s, w, 1 / s}, c); }
    void VLine(Painter& p, float xpx, float y, float h, Color c) const { p.Fill({xpx / s, y, 1 / s, h}, c); }
};

// One bitmap per card, refilled when `serial` changes (a new analysis; its pixels may sit where the
// old ones did) and made again for a new device; drawn pixel for pixel when its size is the target's.
class ScopeBitmap {
public:
    void Draw(Painter& p, const scopes::Image& img, const Rect& dst, bool exact, uint64_t serial) {
        if (img.w <= 0 || img.h <= 0 || img.px.empty()) return;
        ID2D1DeviceContext5* ctx = p.Ctx();
        const uint32_t gen = gfx::Gpu::Get().Generation();
        if (gen != gen_ || w_ != img.w || h_ != img.h) {
            bmp_.Reset();
            gen_ = gen;
            w_ = img.w;
            h_ = img.h;
        }
        if (!bmp_) {
            const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            if (FAILED(ctx->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(img.w), static_cast<UINT32>(img.h)), img.px.data(),
                                         static_cast<UINT32>(img.w * 4), props, &bmp_)))
                return;
            serial_ = serial;
        } else if (serial_ != serial) {
            bmp_->CopyFromMemory(nullptr, img.px.data(), static_cast<UINT32>(img.w * 4));
            serial_ = serial;
        }
        const D2D1_RECT_F r = D2D1::RectF(dst.x, dst.y, dst.Right(), dst.Bottom());
        ctx->DrawBitmap(bmp_.Get(), &r, p.Opacity(),
                        exact ? D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR : D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC,
                        nullptr, nullptr);
    }

private:
    gfx::ComPtr<ID2D1Bitmap1> bmp_;
    uint32_t gen_ = 0;
    uint64_t serial_ = 0;
    int w_ = 0, h_ = 0;
};

// Lines and polylines straight to the context (anti-aliased, for circles and curves).
class Ink {
public:
    explicit Ink(Painter& p) : p_(p) { p.Ctx()->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush_); }
    void Line(Point a, Point b, Color c, float width = 1) {
        if (!brush_) return;
        brush_->SetColor(c.D2D());
        brush_->SetOpacity(p_.Opacity());
        p_.Ctx()->DrawLine({a.x, a.y}, {b.x, b.y}, brush_.Get(), width);
    }
    void Poly(const std::vector<Point>& pts, Color c, float width, bool closed, bool fill = false, Color fillColor = {}) {
        if (pts.size() < 2 || !brush_) return;
        gfx::ComPtr<ID2D1Factory> factory;
        p_.Ctx()->GetFactory(&factory);
        gfx::ComPtr<ID2D1PathGeometry> g;
        gfx::ComPtr<ID2D1GeometrySink> sink;
        if (!factory || FAILED(factory->CreatePathGeometry(&g)) || FAILED(g->Open(&sink))) return;
        sink->BeginFigure({pts[0].x, pts[0].y}, fill ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
        for (size_t i = 1; i < pts.size(); ++i) sink->AddLine({pts[i].x, pts[i].y});
        sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        if (FAILED(sink->Close())) return;
        if (fill) p_.FillGeometry(g.Get(), fillColor);
        if (width > 0) {
            brush_->SetColor(c.D2D());
            brush_->SetOpacity(p_.Opacity());
            p_.Ctx()->DrawGeometry(g.Get(), brush_.Get(), width);
        }
    }

private:
    Painter& p_;
    gfx::ComPtr<ID2D1SolidColorBrush> brush_;
};

// --- a card ------------------------------------------------------------------------------------

class Card : public Widget {
public:
    Card(const wchar_t* title, const char* panelId, VideoFeed::Needs needs) : title_(title), panelId_(panelId), needs_(needs) {
        width = Length::Grow();
        height = Length::Grow();
        feed_.Attach(this, needs_);
        onContextMenu = [this](const MouseEvent& e) {
            std::vector<MenuItem> items;
            Menu(items);
            if (common) {
                if (!items.empty()) items.push_back(MenuItem::Separator());
                const std::string id = panelId_;
                MenuItem own = ActionItem(Tr(L"Open in a separate window"), [id] { TogglePanelWindow(id); }, "open");
                own.checked = PanelWindowOpen(id);
                items.push_back(std::move(own));
                items.push_back(MenuItem::Separator());
                common(items);
            } else {
                if (!items.empty()) items.push_back(MenuItem::Separator());
                CommonOptions(items);
            }
            AppendPanelWindowMenu(GetHost(), items);
            ShowContextMenu(GetHost(), {e.x, e.y}, std::move(items));
        };
        colorist_ = ScopedConnection(Colorist::Get().changed, Colorist::Get().changed.Connect([this] { Invalidate(); }));
        sampled_ = ScopedConnection(Colorist::Get().sampled, Colorist::Get().sampled.Connect([this] { Invalidate(); }));
    }
    ~Card() override { feed_.Detach(this); }

    std::function<void(std::vector<MenuItem>&)> common;  // set by the grid: its entries under the card's

    void Paint(Painter& p) override {
        feed_.Pull(this);
        px_.s = GetHost() ? GetHost()->Scale() : 1.0f;
        p.Fill(rect, P().bgPanel, kRadiusCard);
        const Rect head{rect.x + 14, rect.y + 10, rect.w - 28, 18};
        const std::wstring note = Note();
        const float noteW = note.empty() ? 0 : std::min(head.w * 0.6f, p.Measure(note, TextStyle::Small).width + 12);
        p.Text(Tr(title_), {head.x, head.y, head.w - noteW, head.h}, TextStyle::SmallMedium, P().textSecondary);
        if (!note.empty()) p.Text(note, {head.Right() - noteW, head.y, noteW, head.h}, TextStyle::Small, P().textTertiary, HAlign::Trailing);
        const Rect body{rect.x + 10, rect.y + 36, rect.w - 20, rect.h - 36 - 10};
        if (body.w < 40 || body.h < 30) return;
        // The scope at the size it is drawn: the feed makes its image that size.
        VideoFeed::Needs n = needs_;
        ScopeSize(body, n);
        if (!(n == needs_)) {
            needs_ = n;
            feed_.Attach(this, needs_);
        }
        serial_ = feed_.Frames();  // before the result: at worst the same pixels are copied twice
        const auto r = feed_.Latest();
        if (!r || !feed_.Live() || !Colorist::Get().HasPicture()) {
            PaintEmpty(p, body);
            return;
        }
        PaintBody(p, body, *r);
    }

protected:
    virtual std::wstring Note() const { return {}; }
    // The scope's size in pixels for `body`.
    virtual void ScopeSize(const Rect& /*body*/, VideoFeed::Needs& /*n*/) {}
    virtual void PaintBody(Painter& p, const Rect& r, const scopes::Result& res) = 0;
    virtual void PaintEmpty(Painter& p, const Rect& body) {
        p.Fill(body, kScreen, kRadiusSmall);
        p.Text(Empty(), body, TextStyle::Small, kLabel, HAlign::Center);
    }
    virtual void Menu(std::vector<MenuItem>& /*items*/) {}
    std::wstring Empty() const {
        if (!Colorist::Get().Enabled()) return Tr(L"Turn on Colorist tools in Settings");
        const PlayerState& s = TheApp().player().State();
        if (!s.fileLoaded || !s.hasVideo) return Tr(L"Play a video to measure it");
        return Tr(L"Reading the frame…");
    }
    static int Units() { return VideoFeed::Get().Opt().units; }

    VideoFeed& feed_ = VideoFeed::Get();
    uint64_t serial_ = 0;  // which analysis PaintBody draws
    ScopeBitmap bitmap_;
    Pixels px_;
    VideoFeed::Needs needs_;

private:
    const wchar_t* title_;
    const char* panelId_;
    ScopedConnection colorist_, sampled_;
};

// --- the level scale (waveform, parade, histogram) -----------------------------------------------

struct Tick {
    double v;    // 0..1
    bool major;
    bool label;
};

// Lines of the chosen scale: 10-bit every 128 (minor every 64), percent every 10 (minor every 5),
// video levels every 10 % with their ends and middle labelled.
std::vector<Tick> Ticks(int units) {
    std::vector<Tick> t;
    if (units == 3) {
        for (int c = 0; c <= 1024; c += 64) {
            const int code = std::min(c, 1023);
            t.push_back({code / 1023.0, c % 128 == 0, c % 128 == 0});
        }
        return t;
    }
    for (int i = 0; i <= 20; ++i) {
        const bool major = i % 2 == 0;
        const bool label = units == 0 ? i % 4 == 0 : (i == 0 || i == 10 || i == 20);
        t.push_back({i / 20.0, major, major && label});
    }
    return t;
}

std::wstring TickLabel(double v, int units) {
    std::wstring t = Colorist::Level(v, units, false);
    if (units == 0 && t.size() > 2 && t.compare(t.size() - 2, 2, L".0") == 0) t.resize(t.size() - 2);
    return t;
}

// The waveform's and parade's area: a label column, then the screen; inside it the trace's rows in
// whole pixels (level 1 on the top row, 0 on the bottom one).
struct LevelPlot {
    Rect screen;          // DIPs, snapped
    float left = 0, top = 0, w = 0, h = 0;  // the trace, device pixels
    float RowPx(double v) const { return top + std::round(static_cast<float>(1 - v) * (h - 1)); }
};

LevelPlot MakeLevelPlot(const Rect& body, const Pixels& px, int units) {
    const float labelW = units == 0 ? 30.0f : 36.0f;
    LevelPlot lp;
    lp.screen = px.Snap({body.x + labelW, body.y, body.w - labelW, body.h});
    lp.left = px.Px(lp.screen.x) + 2;
    lp.w = std::max(8.0f, px.Px(lp.screen.Right()) - 2 - lp.left);
    lp.top = px.Px(lp.screen.y + 8);
    lp.h = std::max(16.0f, px.Px(lp.screen.Bottom() - 8) - lp.top + 1);
    return lp;
}

void PaintLevelGrid(Painter& p, const Pixels& px, const LevelPlot& lp, const Rect& body, int units, bool labels = true) {
    p.Fill(lp.screen, kScreen, kRadiusSmall);
    const float labelW = units == 0 ? 30.0f : 36.0f;
    for (const Tick& t : Ticks(units)) {
        const float y = lp.RowPx(t.v);
        const bool edge = t.v <= 0 || t.v >= 0.999;
        px.HLine(p, lp.screen.x, lp.screen.w, y, edge ? kEdge : t.major ? kMajor : kMinor);
        if (labels && t.label)
            p.Text(TickLabel(t.v, units), {body.x, px.Dip(y) - 8, labelW - 6, 16}, TextStyle::Micro, P().textTertiary, HAlign::Trailing);
    }
}

// --- waveform and parade ------------------------------------------------------------------------

class WaveformCard : public Card {
public:
    explicit WaveformCard(bool parade)
        : Card(parade ? L"Parade" : L"Waveform monitor", parade ? "parade" : "waveform",
               VideoFeed::Needs{!parade, parade, false, false}),
          parade_(parade) {}

protected:
    std::wstring Note() const override {
        const VideoFeed::Options& o = feed_.Opt();
        if (parade_) return o.paradeMode == scopes::WaveMode::ParadeYcc ? L"Y · Cb · Cr" : L"R · G · B";
        if (o.waveMode == scopes::WaveMode::Rgb) return Tr(L"RGB overlay");
        return std::wstring(Tr(o.waveMode == scopes::WaveMode::Color ? L"Luma in colour" : L"Luma")) + L" · " +
               Colorist::Get().MatrixName();
    }

    void Menu(std::vector<MenuItem>& items) override { RadioRows(parade_ ? "colorist.paradeMode" : "colorist.waveformMode", items); }

    void ScopeSize(const Rect& body, VideoFeed::Needs& n) override {
        const LevelPlot lp = MakeLevelPlot(body, px_, Units());
        (parade_ ? n.paradeW : n.waveW) = static_cast<int>(lp.w);
        (parade_ ? n.paradeH : n.waveH) = static_cast<int>(lp.h);
    }

    void PaintEmpty(Painter& p, const Rect& body) override {
        const LevelPlot lp = MakeLevelPlot(body, px_, Units());
        PaintLevelGrid(p, px_, lp, body, Units());
        p.Text(Empty(), lp.screen, TextStyle::Small, kLabel, HAlign::Center);
    }

    void PaintBody(Painter& p, const Rect& body, const scopes::Result& res) override {
        const int units = Units();
        const LevelPlot lp = MakeLevelPlot(body, px_, units);
        PaintLevelGrid(p, px_, lp, body, units);
        const scopes::Image& img = parade_ ? res.parade : res.waveform;
        const Rect dst{px_.Dip(lp.left), px_.Dip(lp.top), px_.Dip(lp.w), px_.Dip(lp.h)};
        p.PushClip(lp.screen);
        bitmap_.Draw(p, img, dst, img.w == static_cast<int>(lp.w) && img.h == static_cast<int>(lp.h), serial_);
        p.PopClip();
        const bool ycc = feed_.Opt().paradeMode == scopes::WaveMode::ParadeYcc;
        // The parade's thirds, as the image has them (a third of its width each).
        const float band = img.w > 0 ? std::floor(static_cast<float>(img.w) / 3) : std::floor(lp.w / 3);
        if (parade_) {
            const wchar_t* names[3] = {ycc ? L"Y" : L"R", ycc ? L"Cb" : L"G", ycc ? L"Cr" : L"B"};
            for (int c = 0; c < 3; ++c) {
                const float x = lp.left + band * c;
                if (c > 0) px_.VLine(p, x, lp.screen.y, lp.screen.h, kEdge);
                p.Text(names[c], {px_.Dip(x) + 6, lp.screen.y + 10, 30, 14}, TextStyle::Micro, kLabel);
                if (ycc && c > 0) px_.HLine(p, px_.Dip(x), px_.Dip(band), lp.RowPx(0.5), kEdge);
            }
        }
        // The picker's sample: where it is across the frame, and its levels.
        const Colorist::Sample& s = Colorist::Get().Picked();
        if (Colorist::Get().Picker() && s.valid) {
            const scopes::Ycc y = scopes::ToYcc(s.rgb.r, s.rgb.g, s.rgb.b, scopes::CoeffsOf(feed_.Opt().matrix));
            auto mark = [&](float x0, float w, double level) {
                const float x = std::round(x0 + w * static_cast<float>(s.fx));
                px_.VLine(p, x, lp.screen.y + 2, lp.screen.h - 4, kMark.Fade(0.4f));
                p.Fill({px_.Dip(x) - 5, px_.Dip(lp.RowPx(level)), 11, 1 / px_.s}, kMark);
            };
            if (!parade_) {
                if (feed_.Opt().waveMode == scopes::WaveMode::Rgb)
                    for (const double v : {s.rgb.r, s.rgb.g, s.rgb.b}) mark(lp.left, lp.w, v);
                else
                    mark(lp.left, lp.w, y.y);
            } else {
                const double v[3] = {ycc ? y.y : s.rgb.r, ycc ? y.cb + 0.5 : s.rgb.g, ycc ? y.cr + 0.5 : s.rgb.b};
                for (int c = 0; c < 3; ++c) mark(lp.left + band * c, band, v[c]);
            }
        }
    }

private:
    bool parade_;
};

// --- vectorscope ----------------------------------------------------------------------------------

class VectorCard : public Card {
public:
    VectorCard() : Card(L"Vectorscope", "vectorscope", VideoFeed::Needs{false, false, true, false}) {}

protected:
    std::wstring Note() const override {
        const VideoFeed::Options& o = feed_.Opt();
        std::wstring n = Colorist::Get().MatrixName();
        if (o.vectorZoom > 1) n += L" · " + std::to_wstring(static_cast<int>(o.vectorZoom)) + L"×";
        return n;
    }

    void Menu(std::vector<MenuItem>& items) override {
        RadioRows("colorist.vectorZoom", items);
        items.push_back(MenuItem::Separator());
        items.push_back(RadioItem("colorist.vectorTargets"));
        items.push_back(CheckItem("colorist.skinLine"));
        items.push_back(CheckItem("colorist.vectorColor"));
    }

    Rect Square(const Rect& r) const {
        const float side = std::floor(std::min(r.w, r.h));
        return px_.Snap({r.Cx() - side / 2, r.Cy() - side / 2, side, side});
    }

    void ScopeSize(const Rect& body, VideoFeed::Needs& n) override {
        n.vectorSize = static_cast<int>(px_.Px(Square(body).w));
    }

    void PaintEmpty(Painter& p, const Rect& body) override {
        const Rect sq = Square(body);
        PaintGraticule(p, sq, nullptr);
        p.Text(Empty(), sq, TextStyle::Small, kLabel, HAlign::Center);
    }

    void PaintBody(Painter& p, const Rect& body, const scopes::Result& res) override {
        const Rect sq = Square(body);
        PaintGraticule(p, sq, &res);
    }

private:
    void PaintGraticule(Painter& p, const Rect& sq, const scopes::Result* res) {
        const VideoFeed::Options& o = feed_.Opt();
        p.Fill(sq, kScreen, kRadiusSmall);
        const float side = sq.w;
        const Point c{sq.Cx(), sq.Cy()};
        const float full = side / 2 * scopes::kVectorReach * o.vectorZoom;  // radius of chroma 0.5
        auto at = [&](float cb, float cr) {
            const scopes::Point v = scopes::VectorPos(cb, cr, side, o.vectorZoom);
            return Point{sq.x + v.x, sq.y + v.y};
        };
        Ink ink(p);
        p.PushClip(sq);
        // Rings, the axes and ticks every 10 degrees on the outer ring, as on a hardware scope.
        for (const float k : {0.25f, 0.5f, 0.75f, 1.0f}) p.StrokeCircle(c, full * k, k == 1.0f ? kEdge : kMinor, 1 / px_.s);
        ink.Line({sq.x, c.y}, {sq.Right(), c.y}, kMinor, 1 / px_.s);
        ink.Line({c.x, sq.y}, {c.x, sq.Bottom()}, kMinor, 1 / px_.s);
        for (int deg = 0; deg < 360; deg += 2) {
            const float a = deg * kPi / 180, len = deg % 10 == 0 ? 7.0f : 3.0f;
            ink.Line({c.x + std::cos(a) * full, c.y - std::sin(a) * full}, {c.x + std::cos(a) * (full - len), c.y - std::sin(a) * (full - len)},
                     deg % 10 == 0 ? kMajor : kMinor, 1);
        }
        if (o.skinLine) {
            const float a = scopes::kSkinLineDeg * kPi / 180;
            ink.Line(c, {c.x + std::cos(a) * full, c.y - std::sin(a) * full}, Color{1, 0.78f, 0.6f, 0.45f}, 1);
        }
        if (res) bitmap_.Draw(p, res->vector, sq, res->vector.w == static_cast<int>(px_.Px(side)), serial_);
        // The colour bar targets: a box at the chosen level, a small mark at the other.
        const scopes::Coeffs k = scopes::CoeffsOf(o.matrix);
        const float other = o.targets >= 1 ? 0.75f : 1.0f;
        const auto main = scopes::BarTargets(k, o.targets), alt = scopes::BarTargets(k, other);
        for (size_t i = 0; i < main.size(); ++i) {
            const Point pt = at(main[i].cb, main[i].cr), q = at(alt[i].cb, alt[i].cr);
            const float b = std::max(5.0f, side * 0.018f);
            p.Stroke({pt.x - b, pt.y - b, 2 * b, 2 * b}, kTarget, 0, 1 / px_.s);
            ink.Line({q.x - 3, q.y}, {q.x + 3, q.y}, kTarget.Fade(0.6f), 1);
            ink.Line({q.x, q.y - 3}, {q.x, q.y + 3}, kTarget.Fade(0.6f), 1);
            const float dx = pt.x - c.x, dy = pt.y - c.y, d = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
            const Point lp{pt.x + dx / d * (b + 10), pt.y + dy / d * (b + 10)};
            p.Text(Utf8ToWide(main[i].name), {lp.x - 12, lp.y - 7, 24, 14}, TextStyle::Micro, kLabel, HAlign::Center);
        }
        if (res) {
            // The frame's average colour and the picker's sample.
            const Point avg = at(res->stats.avgCb, res->stats.avgCr);
            p.StrokeCircle(avg, 3, Color{1, 1, 1, 0.6f});
            const Colorist::Sample& s = Colorist::Get().Picked();
            if (Colorist::Get().Picker() && s.valid) {
                const scopes::Ycc y = scopes::ToYcc(s.rgb.r, s.rgb.g, s.rgb.b, k);
                const Point pt = at(y.cb, y.cr);
                p.StrokeCircle(pt, 6, kScreen, 3);
                p.StrokeCircle(pt, 6, kMark, 1.5f);
            }
        }
        p.PopClip();
    }
};

// --- CIE 1931 chromaticity ----------------------------------------------------------------------------

class CieCard : public Card {
public:
    CieCard() : Card(L"CIE chromaticity", "cie", VideoFeed::Needs{false, false, false, true}) {}

protected:
    std::wstring Note() const override { return L"CIE 1931 xy"; }

    void Menu(std::vector<MenuItem>& items) override { RadioRows("colorist.cieGamuts", items); }

    Rect Square(const Rect& r) const {
        const float side = std::floor(std::min(r.w, r.h));
        return px_.Snap({r.Cx() - side / 2, r.Cy() - side / 2, side, side});
    }

    void ScopeSize(const Rect& body, VideoFeed::Needs& n) override { n.cieSize = static_cast<int>(px_.Px(Square(body).w)); }

    void PaintEmpty(Painter& p, const Rect& body) override {
        const Rect sq = Square(body);
        PaintDiagram(p, sq, nullptr);
        p.Text(Empty(), {sq.x, sq.Bottom() - 40, sq.w, 20}, TextStyle::Small, kLabel, HAlign::Center);
    }

    void PaintBody(Painter& p, const Rect& body, const scopes::Result& res) override { PaintDiagram(p, Square(body), &res); }

private:
    void PaintDiagram(Painter& p, const Rect& sq, const scopes::Result* res) {
        p.Fill(sq, kScreen, kRadiusSmall);
        const float side = sq.w;
        const int sizePx = static_cast<int>(px_.Px(side));
        auto at = [&](scopes::Xy c) {
            const scopes::Point v = scopes::CiePos(c, side);
            return Point{sq.x + v.x, sq.y + v.y};
        };
        p.PushClip(sq);
        Ink ink(p);
        // Grid every 0.1.
        for (int i = 1; i <= 8; ++i) {
            const Point a = at({i / 10.0f, 0}), b = at({0, i / 10.0f});
            px_.VLine(p, px_.Px(a.x), sq.y, sq.h, kMinor);
            if (i <= 9) px_.HLine(p, sq.x, sq.w, px_.Px(b.y), kMinor);
        }
        // The horseshoe in its colours, dim, and its outline with the purple line.
        background_.Draw(p, scopes::CieBackground(sizePx), sq, true, 0);  // changes only with its size
        std::vector<Point> locus;
        for (const scopes::Xy& c : scopes::SpectralLocus()) locus.push_back(at(c));
        ink.Poly(locus, kEdge, 1, true);
        // Wavelengths along the edge.
        for (const int nm : {470, 480, 490, 500, 520, 540, 560, 580, 600, 620}) {
            const Point pt = at(scopes::LocusAt(nm));
            const Point ctr = at(scopes::kD65);
            const float dx = pt.x - ctr.x, dy = pt.y - ctr.y, d = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
            p.Text(std::to_wstring(nm), {pt.x + dx / d * 14 - 16, pt.y + dy / d * 14 - 7, 32, 14}, TextStyle::Micro,
                   kLabel.Fade(0.8f), HAlign::Center);
        }
        // Gamut triangles: Rec.709, P3, Rec.2020 (or only the video's), and D65.
        struct G {
            scopes::Primaries p;
            const wchar_t* name;
            Color c;
        };
        const G gamuts[] = {{scopes::Primaries::Bt709, L"709", Color{1, 1, 1, 0.75f}},
                            {scopes::Primaries::P3, L"P3", Color{1, 0.8f, 0.35f, 0.7f}},
                            {scopes::Primaries::Bt2020, L"2020", Color{0.45f, 0.8f, 1, 0.7f}}};
        const VideoColor& vc = Colorist::Get().Video();
        const scopes::Primaries own = vc.primaries == "bt.2020"                                   ? scopes::Primaries::Bt2020
                                      : vc.primaries == "display-p3" || vc.primaries == "dci-p3" ? scopes::Primaries::P3
                                                                                                  : scopes::Primaries::Bt709;
        const bool onlyOwn = Settings().GetString("colorist.cieGamuts") == "video";
        for (const G& g : gamuts) {
            if (onlyOwn && g.p != own) continue;
            const auto prim = scopes::PrimariesXy(g.p);
            std::vector<Point> tri = {at(prim[0]), at(prim[1]), at(prim[2])};
            ink.Poly(tri, g.c, g.p == own ? 1.5f : 1.0f, true);
            // Left of the green corner, where the three triangles are farthest apart and the locus' own
            // labels are not.
            p.Text(g.name, {tri[1].x - 44, tri[1].y + 2, 40, 14}, TextStyle::Micro, g.c, HAlign::Trailing);
        }
        if (res) bitmap_.Draw(p, res->cie, sq, res->cie.w == sizePx, serial_);
        const Point w = at(scopes::kD65);
        ink.Line({w.x - 4, w.y}, {w.x + 4, w.y}, Color{1, 1, 1, 0.9f}, 1);
        ink.Line({w.x, w.y - 4}, {w.x, w.y + 4}, Color{1, 1, 1, 0.9f}, 1);
        p.PopClip();
    }

    ScopeBitmap background_;
};

// --- histogram ------------------------------------------------------------------------------------

class HistogramCard : public Card {
public:
    HistogramCard() : Card(L"Histogram", "histogram", VideoFeed::Needs{}) {}

protected:
    std::wstring Note() const override { return feed_.Opt().histLog ? Tr(L"logarithmic") : std::wstring(); }

    void Menu(std::vector<MenuItem>& items) override {
        RadioRows("colorist.histogramMode", items);
        items.push_back(MenuItem::Separator());
        items.push_back(CheckItem("colorist.histogramLog"));
    }

    Rect Plot(const Rect& r) const { return px_.Snap({r.x, r.y, r.w, r.h - 16}); }

    void PaintEmpty(Painter& p, const Rect& body) override {
        const Rect plot = Plot(body);
        PaintGrid(p, plot);
        p.Text(Empty(), plot, TextStyle::Small, kLabel, HAlign::Center);
    }

    void PaintBody(Painter& p, const Rect& r, const scopes::Result& res) override {
        const VideoFeed::Options& o = feed_.Opt();
        const Rect plot = Plot(r);
        PaintGrid(p, plot);
        struct Plane {
            int index;
            Color fill, line;
        };
        std::vector<Plane> planes;
        if (o.histMode == 0) planes = {{0, Color{0.9f, 0.93f, 1, 0.55f}, Color{0.95f, 0.97f, 1, 0.95f}}};
        else
            planes = {{1, Color{1, 0.26f, 0.22f, 0.42f}, Color{1, 0.4f, 0.35f, 0.95f}},
                      {2, Color{0.28f, 1, 0.34f, 0.42f}, Color{0.4f, 1, 0.45f, 0.95f}},
                      {3, Color{0.32f, 0.5f, 1, 0.42f}, Color{0.45f, 0.6f, 1, 0.95f}}};
        const bool apart = o.histMode == 2;
        const int rows = apart ? 3 : 1;
        const int wpx = std::max(8, static_cast<int>(px_.Px(plot.w)) - 4);
        ID2D1DeviceContext5* ctx = p.Ctx();
        Ink ink(p);
        for (size_t i = 0; i < planes.size(); ++i) {
            const auto& h = res.hist[static_cast<size_t>(planes[i].index)];
            if (h.size() < static_cast<size_t>(scopes::kHistBins)) continue;
            const float rowH = (plot.h - 8) / rows;
            const Rect band{plot.x + 2 / px_.s, plot.y + 4 + (apart ? rowH * i : 0), px_.Dip(static_cast<float>(wpx)), rowH};
            // One value per pixel column: the bins under it, averaged. The tallest column but the two
            // ends sets the height; a clipped pile at either end runs off the top and is marked.
            std::vector<float> col(static_cast<size_t>(wpx), 0.0f);
            for (int x = 0; x < wpx; ++x) {
                const int b0 = x * scopes::kHistBins / wpx, b1 = std::max(b0 + 1, (x + 1) * scopes::kHistBins / wpx);
                double sum = 0;
                for (int b = b0; b < b1; ++b) sum += h[static_cast<size_t>(b)];
                col[static_cast<size_t>(x)] = static_cast<float>(sum / (b1 - b0));
            }
            float peak = 1;
            for (int x = 2; x < wpx - 2; ++x) peak = std::max(peak, col[static_cast<size_t>(x)]);
            auto barH = [&](float v) {
                const double k = o.histLog ? std::log1p(static_cast<double>(v)) / std::log1p(static_cast<double>(peak)) : v / peak;
                return static_cast<float>(std::min(1.0, k * 0.95)) * band.h;
            };
            std::vector<Point> pts;
            pts.push_back({band.x, band.Bottom()});
            for (int x = 0; x < wpx; ++x)
                pts.push_back({band.x + px_.Dip(x + 0.5f), band.Bottom() - barH(col[static_cast<size_t>(x)])});
            pts.push_back({band.Right(), band.Bottom()});
            // Light adds on the dark screen: overlapping channels go white.
            ctx->SetPrimitiveBlend(apart ? D2D1_PRIMITIVE_BLEND_SOURCE_OVER : D2D1_PRIMITIVE_BLEND_ADD);
            ink.Poly(pts, planes[i].line, 0, false, true, planes[i].fill);
            ctx->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
            pts.erase(pts.begin());
            pts.pop_back();
            ink.Poly(pts, planes[i].line, 1, false);
        }
        // Clipping at either end: a red edge when more than 0.1 % of the frame sits there.
        const float n = static_cast<float>(std::max(1, res.stats.samples));
        const Color red = Color::Hex(0xFF5A4E);
        for (const auto& plane : planes) {
            const auto& h = res.hist[static_cast<size_t>(plane.index)];
            if (h.empty()) continue;
            if (h.back() / n > 0.001f) p.Fill({plot.Right() - 3, plot.y + 2, 2, plot.h - 4}, red);
            if (h.front() / n > 0.001f) p.Fill({plot.x + 1, plot.y + 2, 2, plot.h - 4}, red.Fade(0.8f));
        }
        const Colorist::Sample& s = Colorist::Get().Picked();
        if (Colorist::Get().Picker() && s.valid) {
            const scopes::Ycc y = scopes::ToYcc(s.rgb.r, s.rgb.g, s.rgb.b, scopes::CoeffsOf(o.matrix));
            std::vector<std::pair<double, Color>> marks;
            if (o.histMode == 0) marks = {{y.y, kMark}};
            else marks = {{s.rgb.r, planes[0].line}, {s.rgb.g, planes[1].line}, {s.rgb.b, planes[2].line}};
            for (const auto& [v, col] : marks)
                px_.VLine(p, px_.Px(plot.x) + 2 + std::round((wpx - 1) * static_cast<float>(v)), plot.y + 2, plot.h - 4, col);
        }
    }

private:
    void PaintGrid(Painter& p, const Rect& plot) {
        const int units = Units();
        p.Fill(plot, kScreen, kRadiusSmall);
        const float x0 = px_.Px(plot.x) + 2, wpx = px_.Px(plot.w) - 4;
        for (const Tick& t : Ticks(units)) {
            if (!t.major) continue;
            const float x = x0 + std::round(static_cast<float>(t.v) * (wpx - 1));
            px_.VLine(p, x, plot.y, plot.h, t.v <= 0 || t.v >= 0.999 ? kEdge : kMinor);
            if (!t.label) continue;
            const float xd = px_.Dip(x);
            const Rect box = t.v <= 0 ? Rect{xd, plot.Bottom() + 2, 40, 14}
                             : t.v >= 0.999 ? Rect{xd - 40, plot.Bottom() + 2, 40, 14}
                                            : Rect{xd - 20, plot.Bottom() + 2, 40, 14};
            p.Text(TickLabel(t.v, units), box, TextStyle::Micro, P().textTertiary,
                   t.v <= 0 ? HAlign::Leading : t.v >= 0.999 ? HAlign::Trailing : HAlign::Center);
        }
    }
};

// --- the frame's numbers ------------------------------------------------------------------------

class InfoCard : public Card {
public:
    InfoCard() : Card(L"Frame", "frameinfo", VideoFeed::Needs{}) {}

protected:
    std::wstring Note() const override { return Colorist::Get().SourceText(); }

    void PaintEmpty(Painter& p, const Rect& body) override { p.Text(Empty(), body, TextStyle::Small, P().textTertiary); }

    void PaintBody(Painter& p, const Rect& r, const scopes::Result& res) override {
        const int units = Units();
        const scopes::Stats& st = res.stats;
        auto pct = [](float v) {
            wchar_t t[24];
            swprintf_s(t, v > 0 && v < 0.001f ? L"< 0.1 %%" : L"%.1f %%", v * 100);
            return std::wstring(t);
        };
        struct Cell {
            std::wstring head, value;
            Color c;
        };
        const Color primary = P().textPrimary, red = Color::Hex(Theme::Get().Mode() == ThemeMode::Light ? 0xD93025 : 0xFF5A4E);
        std::vector<Cell> cells = {
            {Tr(L"Luma min"), Colorist::Level(st.yMin, units), primary},
            {Tr(L"Average"), Colorist::Level(st.yAvg, units), primary},
            {Tr(L"Luma max"), Colorist::Level(st.yMax, units), primary},
            {Tr(L"Clipped highlights"), pct(st.clipped), st.clipped > 0.005f ? red : primary},
            {Tr(L"Crushed shadows"), pct(st.crushed), st.crushed > 0.005f ? red : primary},
        };
        const Colorist::Sample& s = Colorist::Get().Picked();
        const bool picked = Colorist::Get().Picker() && s.valid;
        const float swatchW = 150;
        const float cellW = std::max(90.0f, (r.w - swatchW - 12) / static_cast<float>(cells.size()));
        const int perRow = std::max(1, static_cast<int>((r.w - swatchW - 12) / cellW));
        for (size_t i = 0; i < cells.size(); ++i) {
            const int row = static_cast<int>(i) / perRow, col = static_cast<int>(i) % perRow;
            const Rect cell{r.x + cellW * col, r.y + row * 44.0f, cellW - 8, 40};
            if (cell.Bottom() > r.Bottom() + 2) break;
            p.Text(cells[i].head, {cell.x, cell.y, cell.w, 16}, TextStyle::Micro, P().textTertiary);
            p.Text(cells[i].value, {cell.x, cell.y + 16, cell.w, 22}, TextStyle::Mono, cells[i].c);
        }
        const scopes::Rgb c = picked ? s.rgb : scopes::Rgb{st.avgR, st.avgG, st.avgB};
        const Rect sw{r.Right() - swatchW, r.y, swatchW, std::min(r.h, 40.0f)};
        p.Fill({sw.x, sw.y + 2, 30, 34}, Color{c.r, c.g, c.b, 1}, kRadiusSmall);
        p.Stroke({sw.x, sw.y + 2, 30, 34}, P().line, kRadiusSmall);
        p.Text(picked ? Tr(L"Picker") : Tr(L"Average colour"), {sw.x + 38, sw.y, sw.w - 38, 16}, TextStyle::Micro,
               P().textTertiary);
        const std::wstring rgb = Colorist::Level(c.r, units, false) + L"  " + Colorist::Level(c.g, units, false) + L"  " +
                                 Colorist::Level(c.b, units, false);
        p.Text(rgb, {sw.x + 38, sw.y + 16, sw.w - 38, 22}, TextStyle::MonoSmall, primary);

        std::wstring how;
        wchar_t t[160];
        swprintf_s(t, L"%d × %d · %s", res.frameW, res.frameH, res.deep ? L"16 bit" : L"8 bit");
        how = t;
        if (res.stepX > 1) how += L" · " + Fmt(Tr(L"1 pixel in {0}×{0}"), {std::to_wstring(res.stepX)});
        else how += L" · " + std::wstring(Tr(L"every pixel"));
        swprintf_s(t, L" · %.0f + %.0f %s", feed_.GrabMs(), feed_.AnalyzeMs(), Tr(L"ms"));
        how += t;
        const PlayerState& ps = TheApp().player().State();
        if (!ps.paused && feed_.Slowed()) how += L" · " + std::wstring(Tr(L"fewer updates, so that playback stays smooth"));
        std::wstring warn;
        if (Colorist::Get().View() != ColoristView::None)
            warn = Tr(L"A view is on the picture: the scopes read the decoded frame, without the picture settings");
        else if (Colorist::Get().Video().Hdr())
            warn = Tr(L"HDR: levels are the PQ or HLG signal, not the display's brightness");
        const float y = r.Bottom() - 18;
        if (y > r.y + 44) {
            p.Text(how, {r.x, y, r.w * 0.5f, 16}, TextStyle::Micro, P().textTertiary);
            if (!warn.empty()) p.Text(warn, {r.x + r.w * 0.5f, y, r.w * 0.5f, 16}, TextStyle::Micro, P().textSecondary, HAlign::Trailing);
        }
    }
};

// --- the grid ---------------------------------------------------------------------------------------

class ScopesView : public Widget {
public:
    ScopesView() {
        width = Length::Grow();
        height = Length::Grow();
        dir = Dir::Column;
        pad = {8, 8, 8, 8};
        gap = 8;
        top_ = Add<Widget>();
        top_->dir = Dir::Row;
        top_->gap = 8;
        top_->width = Length::Grow();
        top_->height = Length::Grow();
        cards_[0] = top_->Add<WaveformCard>(false);
        cards_[2] = top_->Add<VectorCard>();
        cards_[5] = top_->Add<CieCard>();
        bottom_ = Add<Widget>();
        bottom_->dir = Dir::Row;
        bottom_->gap = 8;
        bottom_->width = Length::Grow();
        bottom_->height = Length::Grow();
        cards_[1] = bottom_->Add<WaveformCard>(true);
        cards_[3] = bottom_->Add<HistogramCard>();
        cards_[4] = Add<InfoCard>();
        cards_[4]->height = Length::Px(112);
        for (Card* c : cards_) c->common = [this](std::vector<MenuItem>& items) { CommonMenu(items); };
        onContextMenu = [this](const MouseEvent& e) {
            std::vector<MenuItem> items;
            CommonMenu(items);
            AppendPanelWindowMenu(GetHost(), items);
            ShowContextMenu(GetHost(), {e.x, e.y}, std::move(items));
        };
        Load();
        options_ = Settings().Subscribe("colorist.show", [this](const std::string&) {
            Load();
            InvalidateLayout();
            Invalidate();
        });
    }
    ~ScopesView() override { Settings().Unsubscribe(options_); }

    void OnLayout() override {
        // The square scopes keep a column as wide as their row is tall; alone in a row a card takes it all.
        const float rowH = (rect.h - 16 - (cards_[4]->visible ? 112 + 8 : 0) - (top_->visible && bottom_->visible ? 8 : 0)) /
                           ((top_->visible ? 1.0f : 0.0f) + (bottom_->visible ? 1.0f : 0.0f) + 0.0001f);
        const float side = std::round(std::clamp(rowH - 26, 200.0f, std::max(200.0f, rect.w * 0.4f)));
        const bool waveTop = cards_[0]->visible;
        cards_[2]->width = waveTop || cards_[5]->visible ? Length::Px(side) : Length::Grow();
        cards_[5]->width = waveTop || cards_[2]->visible ? Length::Px(side) : Length::Grow();
        cards_[3]->width = cards_[1]->visible ? Length::Px(side) : Length::Grow();
        Widget::OnLayout();
    }

    void Paint(Painter& p) override { p.Fill(rect, P().bgBase); }

    void DebugInfo(std::string& out) const override {
        Widget::DebugInfo(out);
        const VideoFeed& f = VideoFeed::Get();
        const auto r = f.Latest();
        char text[320];
        snprintf(text, sizeof text,
                 " frames=%llu live=%d grab=%.1fms analyze=%.1fms rate=%.1f size=%dx%d step=%d deep=%d wave=%dx%d parade=%dx%d "
                 "vector=%d cie=%d ymin=%.3f yavg=%.3f ymax=%.3f",
                 static_cast<unsigned long long>(f.Frames()), f.Live() ? 1 : 0, f.GrabMs(), f.AnalyzeMs(), f.Rate(),
                 r ? r->frameW : 0, r ? r->frameH : 0, r ? r->stepX : 0, r && r->deep ? 1 : 0, r ? r->waveform.w : 0,
                 r ? r->waveform.h : 0, r ? r->parade.w : 0, r ? r->parade.h : 0, r ? r->vector.w : 0, r ? r->cie.w : 0,
                 r ? r->stats.yMin : 0, r ? r->stats.yAvg : 0, r ? r->stats.yMax : 0);
        out += text;
    }

private:
    void Load() {
        bool on[kCards];
        for (int i = 0; i < kCards; ++i) on[i] = Settings().GetBool(kCardKeys[i]);
        for (int i = 0; i < kCards; ++i) cards_[i]->visible = on[i];
        top_->visible = on[0] || on[2] || on[5];
        bottom_->visible = on[1] || on[3];
        cards_[4]->height = top_->visible || bottom_->visible ? Length::Px(112) : Length::Grow();
    }

    void CommonMenu(std::vector<MenuItem>& items) {
        MenuItem show;
        show.label = Tr(L"Show");
        int shown = 0;
        for (Card* c : cards_) shown += c->visible;
        for (int i : {0, 1, 2, 5, 3, 4}) show.submenu.push_back(CheckItem(kCardKeys[i], !(cards_[i]->visible && shown == 1)));
        items.push_back(std::move(show));
        items.push_back(MenuItem::Separator());
        CommonOptions(items);
    }

    Widget* top_ = nullptr;
    Widget* bottom_ = nullptr;
    Card* cards_[kCards] = {};  // kCardKeys order: waveform, parade, vectorscope, histogram, numbers, CIE
    Config::Token options_ = 0;
};

}  // namespace

Widget* AddScopesView(Widget* parent) {
    return parent->Add<ScopesView>();
}

Widget* AddScopeCard(Widget* parent, ScopeCard card) {
    switch (card) {
        case ScopeCard::Waveform: return parent->Add<WaveformCard>(false);
        case ScopeCard::Parade: return parent->Add<WaveformCard>(true);
        case ScopeCard::Vectorscope: return parent->Add<VectorCard>();
        case ScopeCard::Histogram: return parent->Add<HistogramCard>();
        case ScopeCard::Info: return parent->Add<InfoCard>();
        case ScopeCard::Cie: return parent->Add<CieCard>();
    }
    return nullptr;
}

}  // namespace app
