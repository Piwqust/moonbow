#include "anim/Animation.h"

#include "anim/Unpack.h"
#include "anim/WebFrames.h"
#include "core/Json.h"
#include "library/MediaTypes.h"

#include <rlottie.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace anim {

namespace {

class LottieSource : public Source {
public:
    LottieSource(std::unique_ptr<rlottie::Animation> a, int side) : a_(std::move(a)) {
        size_t w = 0, h = 0;
        a_->size(w, h);
        FitSide(static_cast<double>(w), static_cast<double>(h), side, &info_);
        count_ = static_cast<int>(std::clamp<size_t>(a_->totalFrame(), 1, 100000));
        info_.fps = std::clamp(a_->frameRate(), 1.0, 240.0);
        info_.frames = count_;
        if (count_ == 1) ShowStill();
    }
    bool Frame(int n, uint32_t* px, const std::atomic<bool>&) override {
        const size_t w = static_cast<size_t>(info_.w), h = static_cast<size_t>(info_.h);
        std::memset(px, 0, w * h * 4);
        a_->renderSync(static_cast<size_t>(std::min(n, count_ - 1)), rlottie::Surface(px, w, h, w * 4));
        return true;
    }

private:
    std::unique_ptr<rlottie::Animation> a_;
    int count_ = 1;
};

std::unique_ptr<Source> OpenLottie(std::string text, const std::wstring& path, int side, bool browser) {
    auto doc = json::Parse(text);
    if (!doc || !doc->Find("layers") || doc->GetNumber("w") < 1 || doc->GetNumber("h") < 1 || doc->GetNumber("fr") <= 0 || !Unfolds(*doc)) return nullptr;
    const std::wstring folder = library::ParentFolder(path) + L"\\";
    bool images = false;
    InlineImages(*doc, [&](const std::string& name) {
        std::string bytes;
        images |= json::ReadFileUtf8(library::LongPath(library::NormalizePath(folder + json::ToWide(name))), &bytes);
        return bytes;
    });
    if (images) text = json::Serialize(*doc);
    if (browser && NeedsLottieWeb(*doc)) {
        Info info;
        FitSide(doc->GetNumber("w"), doc->GetNumber("h"), kFullSide, &info);
        info.fps = std::clamp(doc->GetNumber("fr"), 1.0, 240.0);
        info.frames = static_cast<int>(std::clamp(doc->GetNumber("op") - doc->GetNumber("ip"), 1.0, 100000.0));
        if (auto web = OpenLottieInBrowser(path, text, info)) return web;
        // No WebView2 on this PC: without the text or the effects, but the rest is there.
    }
    auto a = rlottie::Animation::loadFromData(std::move(text), "", "", false);
    return a ? std::make_unique<LottieSource>(std::move(a), side) : nullptr;
}

}  // namespace

void FitSide(double w, double h, int side, Info* info) {
    const double k = std::min(side / std::min(w, h), side * 16.0 / 9 / std::max(w, h));
    info->w = std::max(16, static_cast<int>(std::lround(w * k)));
    info->h = std::max(16, static_cast<int>(std::lround(h * k)));
    // mpv takes the colours of these heights for old TV standards.
    if (info->h == 480 || info->h == 486 || info->h == 576) info->h += 2;
}

std::unique_ptr<Source> Open(const std::wstring& path, int side, bool browser) {
    std::string text, unpacked;
    if (!json::ReadFileUtf8(library::LongPath(path), &text) || text.size() > kMaxUnpacked) return nullptr;
    if (text.starts_with("\x1F\x8B")) {
        if (!Gunzip(text, &unpacked)) return nullptr;
        text = std::move(unpacked);
    } else if (text.starts_with("PK")) {
        ZipFiles files;
        if (!Unzip(text, &files)) return nullptr;
        text = FromDotLottie(files);
    }
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return nullptr;
    if (text[first] == '<') {
        const bool svg = text.find("<svg") != std::string::npos || text.find(":svg") != std::string::npos;
        return svg && browser ? OpenSvgInBrowser(path) : nullptr;
    }
    return OpenLottie(std::move(text), path, side, browser);
}

bool IsAnimationFile(const std::wstring& path) {
    if (!library::IsAnimationPath(path)) return false;
    if (path.size() < 5 || _wcsicmp(path.c_str() + path.size() - 5, L".json") != 0) return true;
    std::string text;
    return json::ReadFileUtf8(library::LongPath(path), &text) && LooksLikeLottie(text);
}

}  // namespace anim
