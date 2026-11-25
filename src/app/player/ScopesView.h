#pragma once
// The video scopes (Settings > Colorist): the frame on screen measured as in a grading suite, in
// cards like the audio meters': a waveform (luma or RGB over each other), the parade (R, G, B or
// Y, Cb, Cr side by side), the vectorscope with the colour bar targets and the skin tone line, the
// histogram, the CIE 1931 chromaticity diagram with the Rec.709, P3 and Rec.2020 triangles, and the
// frame's numbers (levels, clipping, average colour, the picker's sample). Each scope is drawn at the
// window's own pixels from a 16-bit reading of the frame. Each
// card also lives alone in a window of its own (app/player/DetachedWindows.h); all of them draw from
// the shared app::VideoFeed.

namespace ui {
class Widget;
}

namespace app {

// All the cards in a grid (the "Video scopes" window); right click chooses which show.
ui::Widget* AddScopesView(ui::Widget* parent);

enum class ScopeCard { Waveform, Parade, Vectorscope, Histogram, Info, Cie };
// One card, to fill a window by itself.
ui::Widget* AddScopeCard(ui::Widget* parent, ScopeCard card);

}  // namespace app
