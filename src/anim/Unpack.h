#pragma once
// What animation files are packed in: gzip (.tgs), a zip with its images (.lottie), images beside a .json.
// Pure, no UI (tests/anim_tests.inc).

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace json {
class Value;
}

namespace anim {

// The most an animation may unpack to: a few KB can claim gigabytes.
constexpr size_t kMaxUnpacked = 64u << 20;

bool Gunzip(std::string_view in, std::string* out);

using ZipFiles = std::vector<std::pair<std::string, std::string>>;  // name, bytes
bool Unzip(std::string_view in, ZipFiles* out);

// The animation a .lottie file opens with, its images put into it. Empty when there is none.
std::string FromDotLottie(const ZipFiles& files);

// Puts the images a Lottie names ("u" + "p") into it as data: addresses. `read` returns an image's bytes by its
// name, empty when it is not there. Names that leave the folder are not asked for.
void InlineImages(json::Value& doc, const std::function<std::string(const std::string& name)>& read);

// The start of a Lottie document, or all of it: has what every one has and other JSON does not.
bool LooksLikeLottie(std::string_view text);

// False when it can't be drawn: a composition that holds itself, or compositions in one another that a few KB
// multiply to millions of layers.
bool Unfolds(const json::Value& doc);

// Uses what rlottie doesn't draw: text, expressions, effects, layer styles.
bool NeedsLottieWeb(const json::Value& doc);

}  // namespace anim
