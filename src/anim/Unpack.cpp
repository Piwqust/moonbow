#include "anim/Unpack.h"

#include "core/Json.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>

// From the stb_image inside rlottie: raw deflate into a buffer of a known size, -1 when it doesn't fit or is broken.
extern "C" int stbi_zlib_decode_noheader_buffer(char* out, int outLen, const char* in, int inLen);

namespace anim {

namespace {

uint32_t U16(std::string_view s, size_t at) {
    return static_cast<uint8_t>(s[at]) | static_cast<uint32_t>(static_cast<uint8_t>(s[at + 1])) << 8;
}
uint32_t U32(std::string_view s, size_t at) { return U16(s, at) | U16(s, at + 2) << 16; }

bool Inflate(std::string_view in, size_t size, std::string* out) {
    if (size > kMaxUnpacked || in.size() > kMaxUnpacked) return false;
    out->assign(size, '\0');
    if (size == 0) return true;
    return stbi_zlib_decode_noheader_buffer(out->data(), static_cast<int>(size), in.data(), static_cast<int>(in.size())) ==
           static_cast<int>(size);
}

std::string Base64(std::string_view in) {
    static constexpr char kAbc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    for (size_t i = 0; i < in.size(); i += 3) {
        uint32_t v = 0;
        for (size_t k = 0; k < 3; ++k) v = v << 8 | (i + k < in.size() ? static_cast<uint8_t>(in[i + k]) : 0u);
        for (size_t k = 0; k < 4; ++k) out += i + k > in.size() ? '=' : kAbc[v >> (18 - 6 * k) & 63];
    }
    return out;
}

const char* ImageType(std::string_view bytes) {
    if (bytes.starts_with("\xFF\xD8")) return "jpeg";
    if (bytes.starts_with("GIF8")) return "gif";
    if (bytes.size() > 12 && bytes.substr(8, 4) == "WEBP") return "webp";
    if (bytes.find("<svg") < 1024) return "svg+xml";
    return "png";
}

}  // namespace

bool Gunzip(std::string_view in, std::string* out) {
    if (in.size() < 18 || !in.starts_with("\x1F\x8B\x08")) return false;
    const int flags = static_cast<uint8_t>(in[3]);
    size_t at = 10;
    if (flags & 4) at += 2 + U16(in, at);  // extra field
    for (const int text : {8, 16})  // file name, comment: up to a zero
        if (flags & text) {
            const size_t end = at < in.size() ? in.find('\0', at) : std::string_view::npos;
            if (end == std::string_view::npos) return false;
            at = end + 1;
        }
    if (flags & 2) at += 2;  // header checksum
    if (at + 8 >= in.size()) return false;
    return Inflate(in.substr(at, in.size() - 8 - at), U32(in, in.size() - 4), out);
}

bool Unzip(std::string_view in, ZipFiles* out) {
    out->clear();
    // The end record is the last 22 bytes, or before a comment of up to 64 KB.
    const size_t end = in.size() < 22 ? std::string_view::npos : in.rfind("PK\5\6", in.size() - 22);
    if (end == std::string_view::npos) return false;
    const size_t count = U16(in, end + 10);
    size_t at = U32(in, end + 16), total = 0;
    for (size_t i = 0; i < count; ++i) {
        if (at > in.size() || in.size() - at < 46 || in.substr(at, 4) != "PK\1\2") return false;
        const uint32_t method = U16(in, at + 10);
        const size_t packed = U32(in, at + 20), size = U32(in, at + 24), nameLen = U16(in, at + 28);
        const size_t local = U32(in, at + 42), next = at + 46 + nameLen + U16(in, at + 30) + U16(in, at + 32);
        if (in.size() - at - 46 < nameLen || local > in.size() || in.size() - local < 30) return false;
        const std::string_view name = in.substr(at + 46, nameLen);
        const size_t data = local + 30 + U16(in, local + 26) + U16(in, local + 28);
        if (data > in.size() || in.size() - data < packed) return false;
        total += size;
        if (total > kMaxUnpacked) return false;
        std::string bytes;
        if (method == 0 && packed == size) bytes = in.substr(data, size);
        else if (method != 8 || !Inflate(in.substr(data, packed), size, &bytes)) return false;
        out->emplace_back(name, std::move(bytes));
        at = next;
    }
    return true;
}

void InlineImages(json::Value& doc, const std::function<std::string(const std::string&)>& read) {
    json::Value* assets = doc.Find("assets");
    if (!assets || !assets->IsArray()) return;
    for (json::Value& a : assets->MutArray()) {
        if (!a.IsObject() || a.Find("layers")) continue;
        const std::string p = a.GetString("p");
        if (p.empty() || p.starts_with("data:")) continue;
        const std::string name = a.GetString("u") + p;
        if (name.find("..") != std::string::npos || name.find(':') != std::string::npos || name[0] == '/' || name[0] == '\\') continue;
        const std::string bytes = read(name);
        if (bytes.empty()) continue;
        a.Set("p", "data:image/" + std::string(ImageType(bytes)) + ";base64," + Base64(bytes));
        a.Set("u", "");
        a.Set("e", 1);
    }
}

std::string FromDotLottie(const ZipFiles& files) {
    auto find = [&](const std::string& name) -> const std::string* {
        for (const auto& [n, bytes] : files)
            if (n == name) return &bytes;
        return nullptr;
    };
    // Version 1 has "animations/" and "images/", version 2 "a/" and "i/".
    const std::string* text = nullptr;
    if (const std::string* manifest = find("manifest.json"))
        if (const auto m = json::Parse(*manifest)) {
            std::string id = m->GetString("activeAnimationId");
            if (const json::Value* first = m->Find("initial"); id.empty() && first) id = first->GetString("animation");
            if (const json::Value* list = m->Find("animations"); id.empty() && list) id = (*list)[0].GetString("id");
            for (const char* dir : {"animations/", "a/"})
                if (!text) text = find(dir + id + ".json");
        }
    for (const auto& [name, bytes] : files)
        if (!text && (name.starts_with("animations/") || name.starts_with("a/")) && name.ends_with(".json")) text = &bytes;
    auto doc = text ? json::Parse(*text) : std::nullopt;
    if (!doc) return {};
    InlineImages(*doc, [&](const std::string& name) {
        const std::string leaf = name.substr(name.find_last_of('/') + 1);
        for (const std::string& n : {name, "images/" + leaf, "i/" + leaf})
            if (const std::string* bytes = find(n)) return *bytes;
        return std::string();
    });
    return json::Serialize(*doc);
}

bool LooksLikeLottie(std::string_view text) {
    const size_t start = text.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
    if (start == std::string_view::npos || text[start] != '{') return false;
    for (const char* key : {"\"fr\"", "\"ip\"", "\"op\"", "\"layers\""})
        if (text.find(key) == std::string_view::npos) return false;
    return true;
}

bool Unfolds(const json::Value& doc) {
    constexpr double kMost = 100000;
    std::map<std::string, const json::Value*> comps;
    if (const json::Value* assets = doc.Find("assets"); assets && assets->IsArray())
        for (const json::Value& a : assets->AsArray())
            if (const json::Value* layers = a.IsObject() ? a.Find("layers") : nullptr; layers && layers->IsArray()) comps[a.GetString("id")] = layers;
    std::map<const json::Value*, double> known;  // infinite while it is being counted
    std::function<double(const json::Value&)> count = [&](const json::Value& layers) {
        const auto [at, fresh] = known.try_emplace(&layers, HUGE_VAL);
        if (!fresh) return at->second;
        double n = 0;
        for (const json::Value& l : layers.AsArray()) {
            const auto comp = l.IsObject() ? comps.find(l.GetString("refId")) : comps.end();
            n += comp != comps.end() ? 1 + count(*comp->second) : 1;
        }
        return at->second = n;
    };
    const json::Value* layers = doc.Find("layers");
    return layers && layers->IsArray() && count(*layers) <= kMost;
}

bool NeedsLottieWeb(const json::Value& v) {
    if (v.IsArray()) return std::any_of(v.AsArray().begin(), v.AsArray().end(), NeedsLottieWeb);
    if (!v.IsObject()) return false;
    if (const json::Value* t = v.Find("t"); v.GetInt("ty", -1) == 5 && t && t->IsObject()) return true;  // a text layer
    if (const json::Value* x = v.Find("x"); x && x->IsString() && v.Find("k")) return true;              // an expression
    for (const char* list : {"ef", "sy"})
        if (const json::Value* e = v.Find(list); e && e->IsArray() && e->size() > 0) return true;
    return std::any_of(v.AsObject().begin(), v.AsObject().end(), [](const json::Member& m) { return NeedsLottieWeb(m.value); });
}

}  // namespace anim
