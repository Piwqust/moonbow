#include "app/player/ColorReport.h"

#include "app/Actions.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/player/ScreenColor.h"
#include "gfx/Text.h"

#include <algorithm>

namespace app {

using namespace ui;

namespace {

constexpr float kPad = 12, kLine = 18, kGap = 6, kWidth = 380;

}  // namespace

ColorReportOverlay::ColorReportOverlay(std::function<void()> repaint) : repaint_(std::move(repaint)) {
    changedConn_ = Connect(ScreenColor::Get().changed, [this] {
        dirty_ = true;
        if (shown_) repaint_();
    });
    languageConn_ = Connect(TheApp().languageChanged, [this] { dirty_ = true; });
}

void ColorReportOverlay::SetShown(bool shown) {
    if (shown == shown_) return;
    shown_ = shown;
    dirty_ = true;
    repaint_();
}

// Rows of a label and a value that may take several lines, then the decision as a paragraph.
void ColorReportOverlay::Rebuild() {
    dirty_ = false;
    const ScreenColor::Report r = ScreenColor::Get().Describe();
    gfx::Text& t = gfx::Text::Get();
    labelW_ = 0;
    for (const auto* rows : {&r.file, &r.screen})
        for (const ScreenColor::Row& row : *rows) labelW_ = std::max(labelW_, t.Measure(row.label, TextStyle::Small).width);
    labelW_ = std::min(labelW_, 150.0f);
    valueW_ = kWidth - 2 * kPad - labelW_ - 12;
    auto fill = [&](const std::vector<ScreenColor::Row>& rows, std::vector<Line>& out) {
        out.clear();
        for (const ScreenColor::Row& row : rows)
            out.push_back({row.label, row.value,
                           std::max(kLine, t.Measure(row.value, TextStyle::Small, valueW_, gfx::kTextWrap).height)});
    };
    fill(r.file, file_);
    fill(r.screen, screen_);
    result_ = r.result;
    resultH_ = result_.empty() ? 0 : t.Measure(result_, TextStyle::Small, kWidth - 2 * kPad, gfx::kTextWrap).height;
    height_ = kPad * 2 + kLine + 4 + resultH_ + (resultH_ > 0 ? kGap + 4 : 0);
    for (const auto* lines : {&file_, &screen_}) {
        if (lines->empty()) continue;
        height_ += kLine + 2;  // the section's title
        for (const Line& l : *lines) height_ += l.height;
        height_ += kGap;
    }
}

void ColorReportOverlay::Paint(Painter& p, const Rect& video, const Rect& avoid) {
    if (!shown_ || video.Empty()) return;
    if (dirty_) Rebuild();
    const float w = std::min(kWidth, video.w - 24);
    if (w < 200) return;
    Rect box{video.Right() - 12 - w, video.y + 12, w, std::min(height_, video.h - 24)};
    if (!avoid.Empty() && box.x < avoid.Right() + 12 && box.y < avoid.Bottom() + 12) box.y = avoid.Bottom() + 12;  // under it
    if (box.y + box.h > video.Bottom() - 12) box.h = std::max(0.0f, video.Bottom() - 12 - box.y);
    if (box.h < 60) return;
    p.PushClip(box);
    p.Fill(box, P().bgPanel.Fade(0.94f), 6);
    p.Stroke(box, P().line, 6);
    float y = box.y + kPad;
    p.Text(Tr(L"Color report"), {box.x + kPad, y, box.w - 2 * kPad, kLine}, TextStyle::SmallMedium, P().textPrimary);
    p.Text(ShortcutText(Action::ToggleColorReport), {box.x + kPad, y, box.w - 2 * kPad, kLine}, TextStyle::Small,
           P().textSecondary, HAlign::Trailing);
    y += kLine + 4;
    auto section = [&](const wchar_t* title, const std::vector<Line>& lines) {
        if (lines.empty()) return;
        p.Text(title, {box.x + kPad, y, box.w - 2 * kPad, kLine}, TextStyle::SmallMedium, P().textSecondary);
        y += kLine + 2;
        const float vx = box.x + kPad + labelW_ + 12;
        for (const Line& l : lines) {
            p.Text(l.label, {box.x + kPad, y, labelW_, kLine}, TextStyle::Small, P().textSecondary);
            p.Text(l.value, {vx, y, box.Right() - kPad - vx, l.height}, TextStyle::Small, P().textPrimary, HAlign::Leading,
                   VAlign::Top, gfx::kTextWrap);
            y += l.height;
        }
        y += kGap;
    };
    section(Tr(L"This file"), file_);
    section(Tr(L"This screen"), screen_);
    if (!result_.empty()) {
        p.Fill({box.x + kPad, y, box.w - 2 * kPad, 1}, P().line);
        y += 5;
        p.Text(result_, {box.x + kPad, y, box.w - 2 * kPad, resultH_}, TextStyle::Small, P().textPrimary, HAlign::Leading,
               VAlign::Top, gfx::kTextWrap);
    }
    p.PopClip();
}

}  // namespace app
