#include "app/StandInArt.h"

#include "ui/Theme.h"

#include <windows.h>

#include <list>

namespace app {

using namespace ui;

namespace {

void DrawRecord(Painter& p, const Rect& r, float radius, uint32_t seed, const StandInTones& tones) {
    p.Fill(r, tones.ground, radius);
    p.PushRoundClip(r, radius);
    const Point center{r.Cx(), r.Cy()};
    const float maxR = r.w * 0.42f;
    int k = 0;
    // The seed picks which grooves are a little brighter: every record has its own pattern.
    for (float rad = maxR * 0.38f; rad < maxR; rad += r.w * 0.012f, ++k) {
        const float a = 0.025f + 0.035f * static_cast<float>((seed >> (k % 24)) & 1);
        p.StrokeCircle(center, rad, tones.ink.Fade(a));
    }
    p.StrokeCircle(center, maxR, tones.ink.Fade(0.14f), 1.5f);
    p.FillCircle(center, maxR * 0.30f, tones.ink.Fade(0.03f));
    const float icon = maxR * 0.22f;
    p.Icon("music", {center.x - icon / 2, center.y - icon / 2, icon, icon}, tones.note);
    p.PopClip();
    if (tones.border.a > 0) p.Stroke(r, tones.border, radius);
}

// Everything the picture of a record depends on, its place's fraction of a pixel included.
struct RecordKey {
    uint32_t grooves = 0;  // the seed's bits DrawRecord reads
    float w = 0, h = 0, radius = 0, scale = 0, fx = 0, fy = 0;
    uint32_t colors[4] = {};
    float alphas[4] = {};
    bool operator==(const RecordKey&) const = default;
};

struct Record {
    RecordKey key;
    gfx::ComPtr<ID2D1Bitmap> bitmap;
};

// The records drawn lately, newest first: some 25 ellipses and a clip layer for every card on every
// frame otherwise. Bounded: a grid shows a few dozen, a cover is the largest at a few MB.
constexpr size_t kRecordBytes = 16u << 20;

// `r`'s record as a bitmap at the window's pixels, drawn once; null: draw it directly.
ID2D1Bitmap* CachedRecord(Painter& p, const Rect& r, float radius, uint32_t seed, const StandInTones& tones,
                          D2D1_RECT_F* at) {
    static std::list<Record> records;
    static size_t bytes = 0;
    static uint32_t generation = 0;
    if (const uint32_t now = gfx::Gpu::Get().Generation(); now != generation) {
        records.clear();
        bytes = 0;
        generation = now;
    }
    ID2D1DeviceContext5* ctx = p.Ctx();
    float dpi = 96, dpiY = 96;
    ctx->GetDpi(&dpi, &dpiY);
    const float scale = dpi / 96;
    const float x = std::floor(r.x * scale) / scale, y = std::floor(r.y * scale) / scale;
    const D2D1_SIZE_U px = D2D1::SizeU(static_cast<UINT32>(std::ceil((r.Right() - x) * scale)),
                                       static_cast<UINT32>(std::ceil((r.Bottom() - y) * scale)));
    if (px.width == 0 || px.height == 0 || px.width * px.height * 4 > kRecordBytes / 2) return nullptr;
    RecordKey key{seed & 0xFFFFFF, r.w, r.h, Theme::Get().Radius(radius), scale, r.x - x, r.y - y, {}, {}};
    const Color colors[] = {tones.ground, tones.ink, tones.note, tones.border};
    for (int i = 0; i < 4; ++i) {
        key.colors[i] = colors[i].Rgb();
        key.alphas[i] = colors[i].a;
    }
    const D2D1_SIZE_F size = D2D1::SizeF(static_cast<float>(px.width) / scale, static_cast<float>(px.height) / scale);
    *at = D2D1::RectF(x, y, x + size.width, y + size.height);
    for (auto it = records.begin(); it != records.end(); ++it)
        if (it->key == key) {
            records.splice(records.begin(), records, it);
            return records.front().bitmap.Get();
        }
    gfx::ComPtr<ID2D1BitmapRenderTarget> target;
    gfx::ComPtr<ID2D1DeviceContext5> dc;
    gfx::ComPtr<ID2D1Bitmap> bitmap;
    if (FAILED(ctx->CreateCompatibleRenderTarget(&size, &px, nullptr, D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE,
                                                 &target)) ||
        FAILED(target.As(&dc)))
        return nullptr;
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    dc->SetTransform(D2D1::Matrix3x2F::Translation(-x, -y));
    {
        Painter record(dc.Get());
        DrawRecord(record, r, radius, seed, tones);
    }
    if (FAILED(dc->EndDraw()) || FAILED(target->GetBitmap(&bitmap))) return nullptr;
    records.push_front({key, bitmap});
    bytes += static_cast<size_t>(px.width) * px.height * 4;
    while (bytes > kRecordBytes && records.size() > 1) {
        const D2D1_SIZE_U old = records.back().bitmap->GetPixelSize();
        bytes -= static_cast<size_t>(old.width) * old.height * 4;
        records.pop_back();
    }
    return records.front().bitmap.Get();
}

}  // namespace

uint32_t ArtSeed(const std::wstring& s) {
    uint32_t h = 2166136261u;
    for (wchar_t c : s) h = (h ^ static_cast<uint32_t>(c)) * 16777619u;
    return h;
}

void PaintStandInArt(Painter& p, const Rect& r, float radius, uint32_t seed, const StandInTones& tones) {
    D2D1_RECT_F at;
    if (ID2D1Bitmap* bitmap = CachedRecord(p, r, radius, seed, tones, &at))
        p.Ctx()->DrawBitmap(bitmap, &at, p.Opacity(), D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    else
        DrawRecord(p, r, radius, seed, tones);
}

std::wstring Initials(const std::wstring& name) {
    std::wstring out;
    bool wordStart = true;
    for (wchar_t ch : name) {
        if (!IsCharAlphaNumericW(ch)) {
            wordStart = true;
            continue;
        }
        if (wordStart) out += ch;
        wordStart = false;
        if (out.size() == 2) break;
    }
    CharUpperBuffW(out.data(), static_cast<DWORD>(out.size()));  // Cyrillic too, unlike the C locale
    return out;
}

void PaintInitials(Painter& p, const Rect& r, const std::wstring& initials, Color ground, Color ink) {
    p.FillCircle({r.Cx(), r.Cy()}, r.w / 2, ground);
    // The largest face is 32 DIP: scaled about the centre, the letters take about a quarter of the circle.
    const float k = r.w * 0.26f / 32;
    ID2D1DeviceContext5* ctx = p.Ctx();
    D2D1_MATRIX_3X2_F old;
    ctx->GetTransform(&old);
    ctx->SetTransform(D2D1::Matrix3x2F::Scale(k, k, {r.Cx(), r.Cy()}) * old);
    const Rect box{r.Cx() - r.w / (2 * k), r.Cy() - r.h / (2 * k), r.w / k, r.h / k};
    p.Text(initials, box, gfx::TextStyle::Display, ink, ui::HAlign::Center, ui::VAlign::Center, 0);
    ctx->SetTransform(old);
}

}  // namespace app
