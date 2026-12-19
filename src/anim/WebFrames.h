#pragma once
// Frames of what only a browser draws in full: animated SVG (SMIL, CSS, scripts) and Lottie with text, expressions or
// effects (lottie-web, res/lottie.min.js). Windows' WebView2 renders them in a window that is never shown: the
// animation's clock is set to a frame's time, then the page is captured. A few pages work side by side, every frame is
// kept as a PNG, and once all are there the browser goes. The page has no network and sees only files beside its own.

#include "anim/Animation.h"

namespace anim {

// Null without WebView2 or when the page shows no animation. Block until the first page is ready.
std::unique_ptr<Source> OpenSvgInBrowser(const std::wstring& path);
std::unique_ptr<Source> OpenLottieInBrowser(const std::wstring& path, const std::string& text, const Info& info);

// At exit, after every player that may read frames is gone: closes the browser and waits for its thread.
void ShutdownBrowser();

}  // namespace anim
