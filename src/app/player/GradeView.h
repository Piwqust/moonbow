#pragma once
// The Color grading window (Settings > Colorist > Color grading window, Ctrl+Shift+A): primary
// correction as on a grading suite's colour page. Four colour wheels (lift, gamma, gain, offset), each
// with its master under it and its Y R G B numbers; contrast, pivot, saturation, hue, temperature and
// tint as fields you drag; custom curves for luma and each channel; the input LUT, before / after, and
// the grade saved as a .cube LUT. Every change goes straight to the GPU (res/shaders/moonbow-grade.glsl
// through settings colorist.grade*), so the picture and the scopes follow while you drag.

namespace ui {
class Widget;
}

namespace app {

ui::Widget* AddGradeView(ui::Widget* parent);

}  // namespace app
