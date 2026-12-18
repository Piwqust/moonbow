#include "app/dialogs/MiniWindow.h"

#include "app/I18n.h"
#include "gfx/Picture.h"
#include "gfx/Text.h"
#include "ui/Accessibility.h"

#include <cmath>

namespace app {

using namespace ui;

namespace {

ID2D1Bitmap* Sheet(ID2D1DeviceContext5* ctx) {
    static const gfx::Pixels pixels = gfx::ResourcePicture(L"MOONBOW_ONBOARDING");
    static gfx::ComPtr<ID2D1Bitmap> bitmap;
    static uint32_t generation = 0;
    if (!pixels.w) return nullptr;
    if (!bitmap || generation != gfx::Gpu::Get().Generation()) {
        bitmap.Reset();
        generation = gfx::Gpu::Get().Generation();
        const D2D1_BITMAP_PROPERTIES props =
            D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        ctx->CreateBitmap(D2D1::SizeU(pixels.w, pixels.h), pixels.data.data(), pixels.w * 4, &props, &bitmap);
    }
    return bitmap.Get();
}

constexpr Still Wide(int i) { return {i * 420.0f, 0, 420, 227}; }
constexpr Still Square(int i) { return {i * 200.0f, 227, 200, 200}; }

// Blender's open movies, whose frames the stills are (tools/dev/example-pictures.py).
constexpr const wchar_t* kFilms[] = {L"Big Buck Bunny", L"Caminandes: Llamigos", L"Cosmos Laundromat"};

constexpr float kTitleH = 40, kBarH = 56, kSideW = 200, kItemH = 46;

}  // namespace

void PaintStill(Painter& p, const Still& s, const Rect& to, float radius) {
    ID2D1Bitmap* sheet = Sheet(p.Ctx());
    if (!sheet) return p.Fill(to, P().bgCard, radius);
    gfx::ComPtr<ID2D1ImageBrush> brush;
    const D2D1_IMAGE_BRUSH_PROPERTIES image =
        D2D1::ImageBrushProperties(D2D1::RectF(s.x, s.y, s.x + s.w, s.y + s.h), D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP,
                                   D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
    const D2D1_BRUSH_PROPERTIES props =
        D2D1::BrushProperties(p.Opacity(), D2D1::Matrix3x2F::Scale(to.w / s.w, to.h / s.h) * D2D1::Matrix3x2F::Translation(to.x, to.y));
    if (FAILED(p.Ctx()->CreateImageBrush(sheet, &image, &props, &brush))) return;
    p.Ctx()->FillRoundedRectangle(D2D1::RoundedRect(to.D2D(), radius, radius), brush.Get());
}

// Draws in the DIPs of the pretended window. Its texts go past Painter::Text, which would list them as this
// window's own for screen readers.
class MiniWindow::Canvas {
public:
    explicit Canvas(Painter& painter) : p(painter) { p.Ctx()->CreateSolidColorBrush(D2D1::ColorF(0), &brush_); }
    Painter& p;

    void Text(const std::wstring& text, const Rect& r, TextStyle style, Color c, HAlign h = HAlign::Leading) {
        IDWriteTextLayout* layout = gfx::Text::Get().Layout(text, style, r.w, r.h, h, VAlign::Center, gfx::kTextEllipsis);
        if (!layout || !brush_) return;
        c.a *= p.Opacity();
        brush_->SetColor(c.D2D());
        p.Ctx()->DrawTextLayout({r.x, r.y}, layout, brush_.Get());
    }
    void Clip(const Rect& r) { p.Ctx()->PushAxisAlignedClip(r.D2D(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE); }
    void PopClip() { p.Ctx()->PopAxisAlignedClip(); }

private:
    gfx::ComPtr<ID2D1SolidColorBrush> brush_;
};

void MiniWindow::Show(const parts::Set& set, bool animate) {
    auto go = [animate](Fade& f, bool on) {
        if (animate) f.To(on ? 1.0f : 0.0f, 420, Ease::InOut);
        else f.Set(on ? 1.0f : 0.0f);
    };
    for (int i = 0; i < parts::kCount; ++i) go(on_[static_cast<size_t>(i)], set[i]);
    go(library_, parts::Library(set));
    Invalidate();
}

void MiniWindow::Describe(A11y& a) {
    a.role = Role::Skip;
}

void MiniWindow::Paint(Painter& p) {
    const Palette& c = P();
    const float radius = std::max(6.0f, 12 * scale_), w = rect.w / scale_, h = rect.h / scale_;
    p.PushRoundClip(rect, radius);
    D2D1_MATRIX_3X2_F old;
    p.Ctx()->GetTransform(&old);
    p.Ctx()->SetTransform(D2D1::Matrix3x2F::Scale(scale_, scale_) * D2D1::Matrix3x2F::Translation(rect.x, rect.y) * old);
    Canvas canvas(p);
    const float library = library_;
    p.Fill({0, 0, w, h}, c.bgBase);
    if (library < 1) {
        p.PushOpacity(1 - library);
        PaintPlayer(canvas, w, h);
        p.PopOpacity();
    }
    if (library > 0) {
        p.PushOpacity(library);
        p.Fill({0, kTitleH, w, h - kTitleH}, c.bgBase);
        PaintLibrary(canvas, w, h);
        p.PopOpacity();
    }
    p.Fill({0, 0, w, kTitleH}, c.bgChrome);
    p.Icon("moonbow", {14, 10, 20, 20}, c.textPrimary);
    if (library > 0) p.Icon("collapse-sidebar", {54, 10, 20, 20}, c.textSecondary.Fade(library));
    canvas.Text(L"Moonbow", {0, 0, w, kTitleH}, TextStyle::Body, c.textSecondary, HAlign::Center);
    p.Icon("close", {w - 34, 10, 20, 20}, c.textSecondary);
    p.Icon("maximize", {w - 80, 10, 20, 20}, c.textSecondary);
    p.Icon("minimize", {w - 126, 10, 20, 20}, c.textSecondary);
    p.Ctx()->SetTransform(old);
    p.PopClip();
    p.Stroke(rect, c.line, radius);
}

void MiniWindow::PaintLibrary(Canvas& c, float w, float h) const {
    const Palette& pal = P();
    Painter& p = c.p;
    auto on = [this](parts::Part part) { return on_[static_cast<size_t>(part)].Get(); };
    const float side = kSideW * library_.Get();
    p.Fill({8, kTitleH + 8, side, h - kTitleH - 16}, pal.bgPanel, 6);
    c.Clip({8, kTitleH, side, h - kTitleH});
    float y = kTitleH + 8;
    auto item = [&](const wchar_t* name, const char* icon, float k, bool current = false) {
        if (k <= 0) return;
        p.PushOpacity(k);
        const Rect row{8 - (1 - k) * 14, y - (1 - k) * kItemH / 2, side, 40};
        if (current) p.Fill(row, pal.bgSelected, 4);
        p.Icon(icon, {row.x + 14, row.y + 9, 22, 22}, current ? pal.textPrimary : pal.textSecondary);
        c.Text(Tr(name), {row.x + 50, row.y, kSideW - 56, row.h}, TextStyle::Body, current ? pal.textPrimary : pal.textSecondary);
        p.PopOpacity();
        y += kItemH * k;
    };
    item(L"Home", "home_active", 1, true);
    item(L"Videos", "videos", on(parts::Videos));
    item(L"Music", "songs", on(parts::Music));
    item(L"Network", "streaming", on(parts::Online));
    item(L"Torrents", "torrent", on(parts::Torrents));
    item(L"Playlists", "playlist", on(parts::Playlists));
    item(L"History", "recent", 1);
    item(L"Add", "add", 1);
    c.PopClip();

    const float x = 8 + side + 28;
    p.Icon("arrow_left", {x, 65, 20, 20}, pal.textTertiary);
    p.Icon("arrow_right", {x + 36, 65, 20, 20}, pal.textTertiary);
    c.Text(Tr(L"Home"), {x + 76, 60, 240, 30}, TextStyle::Large, pal.textPrimary);
    const Rect search{w - 22 - 36 - 324, 59, 324, 32};
    p.Stroke(search, pal.lineControl, 4);
    p.Icon("search", {search.x + 10, 65, 20, 20}, pal.textTertiary);
    c.Text(Tr(L"Search library"), {search.x + 40, search.y, search.w - 50, search.h}, TextStyle::Body, pal.textTertiary);
    p.Icon("more", {w - 42, 65, 20, 20}, pal.textSecondary);
    p.Fill({x - 20, 110, w - x + 4, 1}, pal.lineSubtle);

    y = 110;
    // One row of cards under its title; `k` of its height while it comes or goes.
    auto row = [&](const wchar_t* title, float k, float cardH, float labelH, auto&& cards) {
        if (k <= 0) return;
        const float full = 26 + 24 + 14 + cardH + labelH;
        p.PushOpacity(k);
        c.Clip({x - 4, y, w - x + 4, full * k});
        c.Text(Tr(title), {x, y + 26, 600, 24}, TextStyle::Section, pal.textPrimary);
        cards(y + 64);
        c.PopClip();
        p.PopOpacity();
        y += full * k;
    };
    auto label = [&](float left, float top, float wide, const std::wstring& title, const std::wstring& below) {
        c.Text(title, {left, top + 10, wide, 20}, TextStyle::Body, pal.textPrimary);
        if (!below.empty()) c.Text(below, {left, top + 31, wide, 20}, TextStyle::Body, pal.textTertiary);
    };
    row(L"Continue Watching", on(parts::Videos), 172, 52, [&](float top) {
        const std::pair<const wchar_t*, const wchar_t*> films[] = {
            {kFilms[0], L"6:12"}, {kFilms[1], L"1:29"}, {kFilms[2], L"7:40"}};
        for (int i = 0; i < 3; ++i) {
            const Rect card{x + static_cast<float>(i) * 338, top, 318, 172};
            PaintStill(p, Wide(i), card, 7);
            label(card.x, card.Bottom(), card.w, films[i].first, Fmt(Tr(L"{0} left"), {films[i].second}));
        }
    });
    row(L"Listen Again", on(parts::Music), 150, 52, [&](float top) {
        const wchar_t* songs[] = {L"Two Rabbits", L"Night Crows", L"Kingfisher in the Snow", L"Goose Upside Down", L"Duck Duet", L"Monkey Waltz"};
        for (int i = 0; i < 6; ++i) {
            const Rect card{x + static_cast<float>(i) * 170, top, 150, 150};
            PaintStill(p, Square(i), card, 7);
            label(card.x, card.Bottom(), card.w, Tr(songs[i]), Tr(L"Moonlight Zoo"));
        }
    });
    auto tiles = [&](const char* icon, std::initializer_list<const wchar_t*> names) {
        return [&, icon, names = std::vector<const wchar_t*>(names)](float top) {
            float left = x;
            for (const wchar_t* name : names) {
                const Rect card{left, top, 150, 96};
                p.Fill(card, pal.bgCard, 7);
                p.Icon(icon, card.Center(30, 30), pal.textSecondary);
                label(card.x, card.Bottom(), card.w, Tr(name), {});
                left += 170;
            }
        };
    };
    row(L"Radio and podcasts", on(parts::Online), 96, 32,
        tiles("streaming", {L"Jazz", L"News", L"Ambient", L"Cinema", L"Classical"}));
    row(L"Torrents", on(parts::Torrents), 96, 32, tiles("torrent", {kFilms[1], kFilms[2]}));
    row(L"Playlists", on(parts::Playlists), 96, 32, tiles("playlist", {L"For the evening", L"On the road", L"With the kids"}));
}

void MiniWindow::PaintPlayer(Canvas& c, float w, float h) const {
    const Palette& pal = P();
    Painter& p = c.p;
    p.Fill({0, kTitleH, w, h - kTitleH}, pal.bgChrome);
    const Rect view{10, kTitleH, w - 20, h - kTitleH - kBarH};
    p.Fill(view, pal.bgBase);
    float y = view.Cy() - 216;
    p.Icon("moonbow", {view.Cx() - 36, y, 72, 72}, pal.textTertiary);
    c.Text(Tr(L"Drop a video or music here"), {view.x, y + 88, view.w, 34}, TextStyle::Title, pal.textPrimary, HAlign::Center);
    c.Text(Tr(L"or open a file, a folder or a link"), {view.x, y + 128, view.w, 22}, TextStyle::Body, pal.textTertiary, HAlign::Center);
    auto button = [&](float left, float wide, const wchar_t* text, const char* icon, Color fill, Color fg) {
        p.Fill({left, y + 172, wide, 36}, fill, 4);
        p.Icon(icon, {left + 16, y + 180, 20, 20}, fg);
        c.Text(Tr(text), {left + 44, y + 172, wide - 52, 36}, TextStyle::BodyStrong, fg);
    };
    button(view.Cx() - 168, 163, L"Open file", "file", pal.accent, pal.onAccent);
    button(view.Cx() + 5, 163, L"Open folder", "folder", pal.bgCard, pal.textPrimary);
    const float seen[] = {0.3f, 0.4f, 0.6f};
    for (int i = 0; i < 3; ++i) {
        const Rect card{view.Cx() - 310 + static_cast<float>(i) * 213, y + 244, 193, 109};
        PaintStill(p, Wide(i), card, 7);
        p.Fill({card.x, card.Bottom() - 3, card.w * seen[i], 3}, Color::Hex(0xFFFFFF));
        c.Text(kFilms[i], {card.x, card.Bottom() + 10, card.w, 20}, TextStyle::Body, pal.textPrimary);
    }
    const float cy = h - kBarH / 2;
    p.Icon("previous", {28, cy - 10, 20, 20}, pal.textSecondary);
    p.Fill({66, cy - 14, 54, 28}, pal.accent, 4);
    p.Icon("play", {84, cy - 9, 18, 18}, pal.onAccent);
    p.Icon("next", {138, cy - 10, 20, 20}, pal.textSecondary);
    p.Fill({250, cy - 13, w - 730, 26}, pal.bgDeep, 3);
    p.Icon("volume_value-high", {w - 370, cy - 10, 20, 20}, pal.textSecondary);
    p.Fill({w - 338, cy - 3, 86, 6}, pal.lineStrong, 3);
    float x = w - 228;
    for (const char* icon : {"audio-tracks", "subtitles", "playback-settings", "list", "fullscreen"}) {
        p.Icon(icon, {x, cy - 10, 20, 20}, pal.textSecondary);
        x += 42;
    }
}

}  // namespace app
