#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gfx {

// The picture file at `path` as a small one: a JPEG or PNG of at most `keep` bytes as it is, anything else
// (a photo of 10 MB, WebP, BMP) as a JPEG of at most `side` pixels. Empty when it can't be read. Any thread.
std::vector<uint8_t> SmallPicture(const std::wstring& path, unsigned side, size_t keep);

}  // namespace gfx
