#pragma once
// For the audio and video feeds (AudioFeed, VideoFeed): whether a view of theirs is drawn.
#include "ui/Host.h"
#include "ui/Widget.h"

namespace app {

// Drawn now: every widget up to the root is visible and its window is on screen.
inline bool WidgetOnScreen(const ui::Widget* w) {
    for (const ui::Widget* x = w; x; x = x->Parent())
        if (!x->visible) return false;
    const ui::Host* host = w->GetHost();
    return host && host->Hwnd() && IsWindowVisible(host->Hwnd()) && !IsIconic(host->Hwnd());
}

}  // namespace app
