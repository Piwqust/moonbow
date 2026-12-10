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

constexpr float kPad = 12, kLine = 18, kGap = 6, kWidth = 380, kMinWidth = 300;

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

// Rows of a label and a value that may take several lines, then the decision as a paragraph; measured
// once for a width, not on every frame of the video.
void ColorReportOverlay::Rebuild(float width) {
    dirty_ = false;
    builtWidth_ = width;
    const ScreenColor::Report r = ScreenColor::Get().Describe();
    gfx::Text& t = gfx::Text::Get();
    labelW_ = 0;
    for (const auto* rows : {&r.file, &r.screen, &r.picture})
        for (const ScreenColor::Row& row : *rows) labelW_ = std::max(labelW_, t.Measure(row.label, TextStyle::Small).width);
    labelW_ = std::min(labelW_, 150.0f);
    valueW_ = width - 2 * kPad - labelW_ - 12;
    auto fill = [&](const std::vector<ScreenColor::Row>& rows, std::vector<Line>& out) {
        out.clear();
        for (const ScreenColor::Row& row : rows)
            out.push_back({row.label, row.value,
                           std::max(kLine, t.Measure(row.value, TextStyle::Small, valueW_, gfx::kTextWrap).height)});
    };
    fill(r.file, file_);
    fill(r.screen, screen_);
    fill(r.picture, picture_);
    result_ = r.result;
    resultH_ = result_.empty() ? 0 : t.Measure(result_, TextStyle::Small, width - 2 * kPad, gfx::kTextWrap).height;
    height_ = kPad * 2 + kLine + 4 + resultH_ + (resultH_ > 0 ? kGap + 4 : 0);
    for (const auto* lines : {&file_, &screen_, &picture_}) {
        if (lines->empty()) continue;
        height_ += kLine + 2;  // the section's title
        for (const Line& l : *lines) height_ += l.height;
        height_ += kGap;
    }
}

void ColorReportOverlay::Paint(Painter& p, const Rect& video, const Rect& avoid) {
    if (!shown_ || video.Empty()) return;
    float w = std::min(kWidth, video.w - 24);
    float x = video.Right() - 12 - w, y = video.y + 12;
    if (!avoid.Empty() && x < avoid.Right() + 12) {
        const float room = video.Right() - 12 - (avoid.Right() + 12);  // beside the statistics, if it fits there
        if (room >= kMinWidth) {
            w = room;
            x = avoid.Right() + 12;
        } else {
            y = avoid.Bottom() + 12;  // else below them
        }
    }
    if (w < kMinWidth - 60) return;
    if (dirty_ || std::abs(w - builtWidth_) > 0.5f) Rebuild(w);
    const Rect box{x, y, w, std::min(height_, video.Bottom() - 12 - y)};
    if (box.h < 90) return;
    p.PushClip(box);
    p.Fill(box, P().bgPanel.Fade(0.94f), 6);
    p.Stroke(box, P().line, 6);
    float cy = box.y + kPad;
    const float bottom = box.Bottom() - kPad;
    p.Text(Tr(L"Color report"), {box.x + kPad, cy, box.w - 2 * kPad, kLine}, TextStyle::SmallMedium, P().textPrimary);
    p.Text(ShortcutText(Action::ToggleColorReport), {box.x + kPad, cy, box.w - 2 * kPad, kLine}, TextStyle::Small,
           P().textSecondary, HAlign::Trailing);
    cy += kLine + 4;
    // A row that does not fit whole is not drawn half: the panel ends on a complete line.
    auto section = [&](const wchar_t* title, const std::vector<Line>& lines) {
        if (lines.empty() || cy + kLine > bottom) return;
        p.Text(title, {box.x + kPad, cy, box.w - 2 * kPad, kLine}, TextStyle::SmallMedium, P().textSecondary);
        cy += kLine + 2;
        const float vx = box.x + kPad + labelW_ + 12;
        for (const Line& l : lines) {
            if (cy + l.height > bottom) return;
            p.Text(l.label, {box.x + kPad, cy, labelW_, kLine}, TextStyle::Small, P().textSecondary);
            p.Text(l.value, {vx, cy, box.Right() - kPad - vx, l.height}, TextStyle::Small, P().textPrimary, HAlign::Leading,
                   VAlign::Top, gfx::kTextWrap);
            cy += l.height;
        }
        cy += kGap;
    };
    section(Tr(L"This file"), file_);
    section(Tr(L"This screen"), screen_);
    section(Tr(L"Your picture settings"), picture_);
    if (!result_.empty() && cy + 5 + resultH_ <= bottom + kPad / 2) {
        p.Fill({box.x + kPad, cy, box.w - 2 * kPad, 1}, P().line);
        cy += 5;
        p.Text(result_, {box.x + kPad, cy, box.w - 2 * kPad, resultH_}, TextStyle::Small, P().textPrimary, HAlign::Leading,
               VAlign::Top, gfx::kTextWrap);
    }
    p.PopClip();
}

}  // namespace app
