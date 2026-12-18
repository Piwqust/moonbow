#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gfx {

// The picture file at `path` as a small one: a JPEG or PNG of at most `keep` bytes as it is, anything else
// (a photo of 10 MB, WebP, BMP) as a JPEG of at most `side` pixels. Empty when it can't be read. Any thread.
std::vector<uint8_t> SmallPicture(const std::wstring& path, unsigned side, size_t keep);

struct Pixels {  // premultiplied BGRA, rows of w * 4 bytes
    unsigned w = 0, h = 0;
    std::vector<uint8_t> data;
};

// A picture built into the exe (an RCDATA of res/app.rc); w = 0 when it can't be read. COM must be started.
Pixels ResourcePicture(const wchar_t* name);

}  // namespace gfx
