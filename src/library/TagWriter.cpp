#include "TagWriter.h"  // relative: the unit tests build without /I src

#include "MediaTypes.h"
#include "../core/Json.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace library {

namespace {

using Bytes = std::vector<uint8_t>;

constexpr uint64_t kMaxTag = 64ull << 20;   // a tag or an MP4 index larger than this is left alone
constexpr uint64_t kMaxOgg = 256ull << 20;  // an Ogg file is rebuilt in memory
constexpr size_t kRoom = 4096;              // padding after a tag that had to grow: the next edit fits it

uint32_t Be24(const uint8_t* p) { return (uint32_t{p[0]} << 16) | (uint32_t{p[1]} << 8) | p[2]; }
uint32_t Be32(const uint8_t* p) { return (uint32_t{p[0]} << 24) | Be24(p + 1); }
uint32_t Le32(const uint8_t* p) { return uint32_t{p[0]} | (uint32_t{p[1]} << 8) | (uint32_t{p[2]} << 16) | (uint32_t{p[3]} << 24); }
uint32_t Syncsafe(const uint8_t* p) {
    return (uint32_t{p[0] & 0x7Fu} << 21) | (uint32_t{p[1] & 0x7Fu} << 14) | (uint32_t{p[2] & 0x7Fu} << 7) | (p[3] & 0x7Fu);
}

void Put(Bytes& b, const void* p, size_t n) {
    const auto* s = static_cast<const uint8_t*>(p);
    b.insert(b.end(), s, s + n);
}
void Put(Bytes& b, const Bytes& x) { b.insert(b.end(), x.begin(), x.end()); }
void Put(Bytes& b, std::string_view s) { Put(b, s.data(), s.size()); }
void PutBe32(Bytes& b, size_t v) {
    for (int s = 24; s >= 0; s -= 8) b.push_back(static_cast<uint8_t>(v >> s));
}
void PutLe32(Bytes& b, size_t v) {
    for (int s = 0; s < 32; s += 8) b.push_back(static_cast<uint8_t>(v >> s));
}

bool ReadAll(ByteSource& src, uint64_t at, uint64_t n, Bytes* out) {
    if (at > src.Size() || n > src.Size() - at) return false;
    out->resize(static_cast<size_t>(n));
    return src.Read(at, out->data(), out->size()) == out->size();
}

bool IsPng(const Bytes& p) { return p.size() > 8 && memcmp(p.data(), "\x89PNG", 4) == 0; }
bool IsPicture(const Bytes& p) { return IsPng(p) || (p.size() > 4 && p[0] == 0xFF && p[1] == 0xD8); }

std::wstring Pair(int n, int total) {
    if (n <= 0 && total <= 0) return {};
    return std::to_wstring(std::max(n, 0)) + (total > 0 ? L"/" + std::to_wstring(total) : std::wstring());
}

// The edit with both halves of "3/12" known, as ID3 and MP4 keep them in one field.
struct Edit {
    const TagEdit& e;
    bool track, disc;
    int trackNo, trackTotal, discNo, discTotal;
    Edit(const TagEdit& edit, const TagInfo& old)
        : e(edit), track(edit.track || edit.trackTotal), disc(edit.disc || edit.discTotal),
          trackNo(edit.track.value_or(old.track)), trackTotal(edit.trackTotal.value_or(old.trackTotal)),
          discNo(edit.disc.value_or(old.disc)), discTotal(edit.discTotal.value_or(old.discTotal)) {}
    std::wstring Year() const { return e.year && *e.year > 0 ? std::to_wstring(*e.year) : std::wstring(); }
};

// --- ID3 -----------------------------------------------------------------------------------------------

struct Frame {
    std::string id;
    uint16_t flags = 0;
    Bytes data;
};

// ID3v2.2 (old iTunes): the same frames under three-letter names, the picture's type aside.
std::string FromV22(const std::string& id) {
    static const char* const map[][2] = {
        {"TT1", "TIT1"}, {"TT2", "TIT2"}, {"TT3", "TIT3"}, {"TP1", "TPE1"}, {"TP2", "TPE2"}, {"TP3", "TPE3"}, {"TP4", "TPE4"},
        {"TAL", "TALB"}, {"TRK", "TRCK"}, {"TPA", "TPOS"}, {"TYE", "TYER"}, {"TCO", "TCON"}, {"TCM", "TCOM"}, {"TCP", "TCMP"},
        {"TBP", "TBPM"}, {"TCR", "TCOP"}, {"TEN", "TENC"}, {"TSS", "TSSE"}, {"TOR", "TORY"}, {"TLA", "TLAN"}, {"TPB", "TPUB"},
        {"TRC", "TSRC"}, {"TXT", "TEXT"}, {"TS2", "TSO2"}, {"TSA", "TSOA"}, {"TSC", "TSOC"}, {"TSP", "TSOP"}, {"TST", "TSOT"},
        {"TXX", "TXXX"}, {"WXX", "WXXX"}, {"COM", "COMM"}, {"ULT", "USLT"}, {"SLT", "SYLT"}, {"UFI", "UFID"}, {"PIC", "APIC"},
        {"POP", "POPM"}, {"CNT", "PCNT"},
    };
    for (const auto& m : map)
        if (id == m[0]) return m[1];
    return {};
}

bool IsFrameId(const uint8_t* p, size_t n) {
    return std::all_of(p, p + n, [](uint8_t c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); });
}

// The frames of a whole tag (header included). False for one that doesn't parse to its end: rewriting it
// would lose what follows.
bool ReadFrames(const Bytes& tag, int* major, std::vector<Frame>* out) {
    *major = tag[3];
    Bytes body(tag.begin() + 10, tag.begin() + 10 + std::min<size_t>(Syncsafe(tag.data() + 6), tag.size() - 10));
    if ((tag[5] & 0x80) && *major < 4) {  // whole-tag unsynchronisation
        size_t w = 0;
        for (size_t i = 0; i < body.size(); ++i) {
            body[w++] = body[i];
            if (body[i] == 0xFF && i + 1 < body.size() && body[i + 1] == 0) ++i;
        }
        body.resize(w);
    }
    size_t pos = 0;
    if ((tag[5] & 0x40) && *major >= 3) {
        if (body.size() < 4) return false;
        pos = *major == 4 ? Syncsafe(body.data()) : size_t{Be32(body.data())} + 4;
        if (pos > body.size()) return false;
    }
    const size_t name = *major == 2 ? 3 : 4, head = *major == 2 ? 6 : 10;
    while (pos + head <= body.size() && body[pos] != 0) {
        const uint8_t* h = body.data() + pos;
        if (!IsFrameId(h, name)) return false;
        size_t size = *major == 2 ? Be24(h + 3) : *major == 3 ? Be32(h + 4) : Syncsafe(h + 4);
        if (*major == 4 && Be32(h + 4) >= 0x80) {  // iTunes' plain sizes in 2.4, told apart as TagReader does
            const size_t plain = Be32(h + 4);
            auto follows = [&](size_t s) {
                const size_t next = pos + head + s;
                if (next >= body.size()) return next == body.size();
                return body[next] == 0 || (next + 4 <= body.size() && IsFrameId(body.data() + next, 4));
            };
            if (((h[4] | h[5] | h[6] | h[7]) & 0x80) || (!follows(size) && follows(plain))) size = plain;
        }
        if (size > body.size() - pos - head) return false;
        Frame f;
        f.id.assign(reinterpret_cast<const char*>(h), name);
        if (*major >= 3) f.flags = static_cast<uint16_t>((h[8] << 8) | h[9]);
        f.data.assign(h + head, h + head + size);
        pos += head + size;
        if (*major == 2) {
            const bool picture = f.id == "PIC";
            f.id = FromV22(f.id);
            if (f.id.empty()) continue;
            if (picture && f.data.size() > 4) {  // "JPG" where 2.3 has a MIME type
                const std::string_view mime = memcmp(f.data.data() + 1, "PNG", 3) == 0 ? "image/png" : "image/jpeg";
                f.data.erase(f.data.begin() + 1, f.data.begin() + 4);
                f.data.insert(f.data.begin() + 1, 1, 0);
                f.data.insert(f.data.begin() + 1, mime.begin(), mime.end());
            }
        }
        out->push_back(std::move(f));
    }
    if (*major == 2) *major = 3;
    return true;
}

Frame TextFrame(const char* id, const std::wstring& text, int major) {
    Frame f;
    f.id = id;
    if (major == 4) {
        f.data.push_back(3);
        Put(f.data, json::ToUtf8(text));
    } else if (std::all_of(text.begin(), text.end(), [](wchar_t c) { return c < 0x80; })) {
        f.data.push_back(0);
        for (wchar_t c : text) f.data.push_back(static_cast<uint8_t>(c));
    } else {
        f.data = {1, 0xFF, 0xFE};
        Put(f.data, text.data(), text.size() * 2);
    }
    return f;
}

// TXXX frames that hold the album artist, as TagReader takes them.
bool IsAlbumArtistTxxx(const Frame& f) {
    if (f.id != "TXXX") return false;
    std::string key;
    for (size_t i = 1; i < f.data.size() && key.size() < 16; ++i)  // any encoding: the name is ASCII
        if (f.data[i] > ' ' && f.data[i] < 0x7F && f.data[i] != '_') key += static_cast<char>(f.data[i] & ~0x20);
        else if (f.data[0] != 1 && f.data[0] != 2 && f.data[i] == 0) break;
        else if (f.data[i] == 0 && i + 1 < f.data.size() && f.data[i + 1] == 0 && !key.empty()) break;
    return key.rfind("ALBUMARTIST", 0) == 0;
}

int PictureType(const Frame& f) {
    if (f.data.size() < 4) return -1;
    const auto nul = std::find(f.data.begin() + 1, f.data.end(), uint8_t{0});  // after the MIME type
    return nul == f.data.end() || nul + 1 == f.data.end() ? -1 : *(nul + 1);
}

void EditFrames(std::vector<Frame>& frames, const Edit& x, int major) {
    auto set = [&](std::initializer_list<const char*> ids, const char* id, const std::wstring& text) {
        // In the place of the old one; a frame of the same name that stays would win over it.
        auto at = std::find_if(frames.begin(), frames.end(), [&](const Frame& f) { return f.id == id; });
        const size_t index = static_cast<size_t>(at - frames.begin());
        size_t gone = 0;
        for (size_t i = 0; i < frames.size() && i < index; ++i)
            gone += std::any_of(ids.begin(), ids.end(), [&](const char* d) { return frames[i].id == d; });
        std::erase_if(frames, [&](const Frame& f) {
            return std::any_of(ids.begin(), ids.end(), [&](const char* d) { return f.id == d; });
        });
        if (!text.empty()) frames.insert(frames.begin() + static_cast<ptrdiff_t>(std::min(index - gone, frames.size())), TextFrame(id, text, major));
    };
    const TagEdit& e = x.e;
    if (e.title) set({"TIT2"}, "TIT2", *e.title);
    if (e.artist) set({"TPE1"}, "TPE1", *e.artist);
    if (e.album) set({"TALB"}, "TALB", *e.album);
    if (e.albumArtist) {
        std::erase_if(frames, IsAlbumArtistTxxx);
        set({"TPE2"}, "TPE2", *e.albumArtist);
    }
    if (e.genre) set({"TCON"}, "TCON", *e.genre);
    if (e.year) set({"TYER", "TDRC", "TDAT", "TIME", "TRDA"}, major == 4 ? "TDRC" : "TYER", x.Year());
    if (x.track) set({"TRCK"}, "TRCK", Pair(x.trackNo, x.trackTotal));
    if (x.disc) set({"TPOS"}, "TPOS", Pair(x.discNo, x.discTotal));
    if (e.cover == TagEdit::Cover::Keep) return;
    const bool remove = e.cover == TagEdit::Cover::Remove;
    std::erase_if(frames, [&](const Frame& f) {  // a back cover or a booklet stays when only the front is replaced
        const int type = f.id == "APIC" ? PictureType(f) : -1;
        return f.id == "APIC" && (remove || type <= 0 || type == 3);
    });
    if (remove) return;
    Frame f;
    f.id = "APIC";
    f.data.push_back(0);
    Put(f.data, IsPng(e.picture) ? "image/png" : "image/jpeg");
    Put(f.data, std::string_view("\0\x03\0", 3));  // end of the type, front cover, no description
    Put(f.data, e.picture);
    frames.push_back(std::move(f));
}

// The whole tag, padded to `room` bytes when it fits.
bool BuildId3(const std::vector<Frame>& frames, int major, size_t room, Bytes* out) {
    Bytes body;
    for (const Frame& f : frames) {
        if (f.data.size() >= (1u << 28)) return false;
        Put(body, f.id);
        const size_t n = f.data.size();
        if (major == 4)
            for (int s = 21; s >= 0; s -= 7) body.push_back(static_cast<uint8_t>((n >> s) & 0x7F));
        else
            PutBe32(body, n);
        body.push_back(static_cast<uint8_t>(f.flags >> 8));
        body.push_back(static_cast<uint8_t>(f.flags));
        Put(body, f.data);
    }
    // A cover that is gone must not leave megabytes of nothing behind.
    const bool fits = body.size() + 10 <= room && room - body.size() - 10 <= (1u << 20);
    body.resize(fits ? room - 10 : (body.size() + 10 + kRoom + 1023) / 1024 * 1024 - 10);
    if (body.size() >= (1u << 28)) return false;
    *out = {'I', 'D', '3', static_cast<uint8_t>(major), 0, 0};
    for (int s = 21; s >= 0; s -= 7) out->push_back(static_cast<uint8_t>((body.size() >> s) & 0x7F));
    Put(*out, body);
    return true;
}

// The size of an ID3v2 tag at the start, 0 when there is none.
uint64_t Id3Size(ByteSource& src) {
    uint8_t h[10];
    if (src.Read(0, h, 10) != 10 || memcmp(h, "ID3", 3) != 0 || h[3] < 2 || h[3] > 4) return 0;
    return 10 + uint64_t{Syncsafe(h + 6)} + (h[3] == 4 && (h[5] & 0x10) ? 10 : 0);
}

// The 128-byte copy at the end, which old players and car stereos still read.
void EditId3v1(ByteSource& src, const Edit& x, FilePatch* patch) {
    Bytes b;
    if (src.Size() < 128 || !ReadAll(src, src.Size() - 128, 128, &b) || memcmp(b.data(), "TAG", 3) != 0) return;
    const Bytes old = b;
    auto text = [&](size_t at, size_t n, const std::wstring& s) {
        std::string c(s.size() * 4 + 1, '\0');
        const int len = WideCharToMultiByte(json::LegacyCodePage(), 0, s.c_str(), static_cast<int>(s.size()), c.data(),
                                            static_cast<int>(c.size()), nullptr, nullptr);
        memset(b.data() + at, 0, n);
        memcpy(b.data() + at, c.data(), std::min<size_t>(n, static_cast<size_t>(std::max(len, 0))));
    };
    if (x.e.title) text(3, 30, *x.e.title);
    if (x.e.artist) text(33, 30, *x.e.artist);
    if (x.e.album) text(63, 30, *x.e.album);
    if (x.e.year) text(93, 4, x.Year());
    if (x.track) b[125] = 0, b[126] = static_cast<uint8_t>(x.trackNo > 0 && x.trackNo < 256 ? x.trackNo : 0);
    if (x.e.genre) {
        b[127] = 0xFF;
        for (int i = 0; i < 192; ++i)
            if (_wcsicmp(Id3GenreName(i).c_str(), x.e.genre->c_str()) == 0 && !x.e.genre->empty()) b[127] = static_cast<uint8_t>(i);
    }
    if (b != old) patch->parts.push_back({src.Size() - 128, 128, std::move(b)});
}

bool PlanMp3(ByteSource& src, const Edit& x, FilePatch* patch) {
    const uint64_t size = Id3Size(src);
    if (size > kMaxTag || size > src.Size()) return false;
    int major = 3;  // what every player and Windows read
    std::vector<Frame> frames;
    if (size > 0) {
        Bytes tag;
        if (!ReadAll(src, 0, size, &tag) || !ReadFrames(tag, &major, &frames)) return false;
    }
    EditFrames(frames, x, major);
    FilePatch::Part part{0, size, {}};
    if (!BuildId3(frames, major, static_cast<size_t>(size), &part.put)) return false;
    patch->parts.push_back(std::move(part));
    EditId3v1(src, x, patch);
    return true;
}

// --- FLAC and Vorbis comments ---------------------------------------------------------------------------

Bytes FlacPictureBlock(const Bytes& picture) {  // sizes 0: "not known", as the format allows
    const std::string_view mime = IsPng(picture) ? "image/png" : "image/jpeg";
    Bytes b;
    PutBe32(b, 3);
    PutBe32(b, mime.size());
    Put(b, mime);
    for (int i = 0; i < 5; ++i) PutBe32(b, 0);  // description, width, height, depth, colours
    PutBe32(b, picture.size());
    Put(b, picture);
    return b;
}

std::string Base64(const Bytes& b) {
    static const char kSet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string s;
    s.reserve((b.size() + 2) / 3 * 4);
    for (size_t i = 0; i < b.size(); i += 3) {
        const uint32_t v = (uint32_t{b[i]} << 16) | (i + 1 < b.size() ? uint32_t{b[i + 1]} << 8 : 0) | (i + 2 < b.size() ? b[i + 2] : 0);
        s += kSet[v >> 18];
        s += kSet[(v >> 12) & 63];
        s += i + 1 < b.size() ? kSet[(v >> 6) & 63] : '=';
        s += i + 2 < b.size() ? kSet[v & 63] : '=';
    }
    return s;
}

// The comment block at p[0..n): the new one, and how much of `n` the old one took. `pictures`: the cover
// is a comment too (Ogg).
bool EditComments(const uint8_t* p, size_t n, const Edit& x, bool pictures, Bytes* out, size_t* used) {
    if (n < 8 || Le32(p) > n - 8) return false;
    size_t i = 4 + Le32(p);
    out->assign(p, p + i);  // the encoder's name
    const uint32_t count = Le32(p + i);
    i += 4;
    std::vector<std::string> list;
    for (uint32_t k = 0; k < count; ++k) {
        if (i + 4 > n || Le32(p + i) > n - i - 4) return false;
        list.emplace_back(reinterpret_cast<const char*>(p + i + 4), Le32(p + i));
        i += 4 + list.back().size();
    }
    *used = i;
    auto set = [&](std::initializer_list<const char*> keys, const std::wstring& value) {
        size_t at = list.size();
        for (size_t k = list.size(); k-- > 0;) {
            const std::string key = list[k].substr(0, list[k].find('='));
            if (std::any_of(keys.begin(), keys.end(), [&](const char* d) { return _stricmp(key.c_str(), d) == 0; })) {
                list.erase(list.begin() + static_cast<ptrdiff_t>(k));
                at = k;
            }
        }
        if (!value.empty())
            list.insert(list.begin() + static_cast<ptrdiff_t>(std::min(at, list.size())), std::string(*keys.begin()) + "=" + json::ToUtf8(value));
    };
    auto number = [](int v) { return v > 0 ? std::to_wstring(v) : std::wstring(); };
    const TagEdit& e = x.e;
    if (e.title) set({"TITLE"}, *e.title);
    if (e.artist) set({"ARTIST"}, *e.artist);
    if (e.album) set({"ALBUM"}, *e.album);
    if (e.albumArtist) set({"ALBUMARTIST", "ALBUM ARTIST", "ALBUM_ARTIST"}, *e.albumArtist);
    if (e.genre) set({"GENRE"}, *e.genre);
    if (e.year) set({"DATE", "YEAR"}, x.Year());
    if (x.track) {
        set({"TRACKNUMBER"}, number(x.trackNo));
        set({"TRACKTOTAL", "TOTALTRACKS"}, number(x.trackTotal));
    }
    if (x.disc) {
        set({"DISCNUMBER"}, number(x.discNo));
        set({"DISCTOTAL", "TOTALDISCS"}, number(x.discTotal));
    }
    if (pictures && e.cover != TagEdit::Cover::Keep) {
        set({"METADATA_BLOCK_PICTURE", "COVERART", "COVERARTMIME"}, {});
        if (e.cover == TagEdit::Cover::Set) list.push_back("METADATA_BLOCK_PICTURE=" + Base64(FlacPictureBlock(e.picture)));
    }
    PutLe32(*out, list.size());
    for (const std::string& s : list) {
        PutLe32(*out, s.size());
        Put(*out, s);
    }
    return true;
}

bool PlanFlac(ByteSource& src, const Edit& x, FilePatch* patch) {
    const uint64_t begin = Id3Size(src) + 4;  // after "fLaC"
    struct Block {
        uint8_t type;
        Bytes data;
    };
    std::vector<Block> blocks;
    uint64_t pos = begin;
    bool comments = false;
    for (bool last = false; !last;) {
        uint8_t h[4];
        if (src.Read(pos, h, 4) != 4 || (h[0] & 0x7F) == 127 || pos - begin > kMaxTag) return false;
        last = (h[0] & 0x80) != 0;
        Block b{static_cast<uint8_t>(h[0] & 0x7F), {}};
        if (b.type != 1 && !ReadAll(src, pos + 4, Be24(h + 1), &b.data)) return false;
        pos += 4 + uint64_t{Be24(h + 1)};
        if (b.type == 1) continue;  // padding: made anew
        if (b.type == 4 && !comments) {
            Bytes edited;
            size_t used = 0;
            if (!EditComments(b.data.data(), b.data.size(), x, false, &edited, &used)) return false;
            b.data = std::move(edited);
            comments = true;
        }
        if (b.type == 6 && x.e.cover != TagEdit::Cover::Keep) {
            const uint32_t type = b.data.size() >= 4 ? Be32(b.data.data()) : 0;
            if (x.e.cover == TagEdit::Cover::Remove || type == 0 || type == 3) continue;
        }
        blocks.push_back(std::move(b));
    }
    if (blocks.empty() || blocks[0].type != 0 || pos > src.Size()) return false;
    if (!comments) {
        Bytes none, edited;
        size_t used = 0;
        PutLe32(none, 0);
        PutLe32(none, 0);
        if (!EditComments(none.data(), none.size(), x, false, &edited, &used)) return false;
        blocks.insert(blocks.begin() + 1, {4, std::move(edited)});
    }
    if (x.e.cover == TagEdit::Cover::Set) blocks.push_back({6, FlacPictureBlock(x.e.picture)});
    FilePatch::Part part{begin, pos - begin, {}};
    auto add = [&](uint8_t type, const Bytes& data, size_t size) {
        PutBe32(part.put, (size_t{type} << 24) | size);
        Put(part.put, data);
    };
    for (const Block& b : blocks) {
        if (b.data.size() >= (1u << 24)) return false;
        add(b.type, b.data, b.data.size());
    }
    const size_t room = static_cast<size_t>(part.cut), need = part.put.size();
    const size_t padding = room >= need + 4 && room - need - 4 <= (1u << 20) ? room - need - 4 : kRoom;
    if (need != room) {
        add(0x80 | 1, {}, padding);
        part.put.resize(part.put.size() + padding);
    } else {  // exactly as long as it was: the last block carries the mark
        size_t at = 0;
        for (size_t i = 0; i + 1 < blocks.size(); ++i) at += 4 + blocks[i].data.size();
        part.put[at] |= 0x80;
    }
    patch->parts.push_back(std::move(part));
    return true;
}

// --- Ogg ------------------------------------------------------------------------------------------------

uint32_t OggCrc(const uint8_t* p, size_t n) {
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t r = i << 24;
            for (int k = 0; k < 8; ++k) r = (r << 1) ^ ((r & 0x80000000u) ? 0x04C11DB7u : 0);
            t[i] = r;
        }
        return t;
    }();
    uint32_t crc = 0;
    for (size_t i = 0; i < n; ++i) crc = (crc << 8) ^ table[(crc >> 24) ^ p[i]];
    return crc;
}

void SealPage(uint8_t* page, size_t size, uint32_t sequence) {
    auto put = [&](size_t at, uint32_t v) {
        for (size_t i = 0; i < 4; ++i) page[at + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    put(18, sequence);
    put(22, 0);
    put(22, OggCrc(page, size));
}

bool PlanOgg(ByteSource& src, const Edit& x, bool opus, FilePatch* patch) {
    Bytes f;
    if (src.Size() > kMaxOgg || !ReadAll(src, 0, src.Size(), &f)) return false;
    // The page at `at`: its size, 0 when there is none (or it is cut off).
    auto pageAt = [&](size_t at) -> size_t {
        if (at + 27 > f.size() || memcmp(f.data() + at, "OggS", 4) != 0 || at + 27 + f[at + 26] > f.size()) return 0;
        size_t size = 27 + size_t{f[at + 26]};
        for (int i = 0; i < f[at + 26]; ++i) size += f[at + 27 + static_cast<size_t>(i)];
        return at + size <= f.size() ? size : 0;
    };
    const size_t first = pageAt(0);
    if (!first) return false;
    const uint32_t serial = Le32(f.data() + 14);
    // The comment header, and Vorbis' setup header after it, end with a page of their own.
    std::vector<Bytes> packets(opus ? 1 : 2);
    size_t pos = first, packet = 0;
    uint32_t pages = 0;
    while (packet < packets.size()) {
        const size_t size = pageAt(pos);
        if (!size || Le32(f.data() + pos + 14) != serial) return false;  // another stream in between: a video
        size_t body = pos + 27 + f[pos + 26];
        for (int i = 0; i < f[pos + 26]; ++i) {
            if (packet >= packets.size()) return false;  // sound on a header page
            const uint8_t seg = f[pos + 27 + static_cast<size_t>(i)];
            Put(packets[packet], f.data() + body, seg);
            body += seg;
            if (seg < 255) ++packet;
        }
        pos += size;
        ++pages;
    }
    const std::string_view magic = opus ? std::string_view("OpusTags") : std::string_view("\x03vorbis");
    Bytes& old = packets[0];
    if (old.size() < magic.size() || memcmp(old.data(), magic.data(), magic.size()) != 0) return false;
    Bytes comments;
    size_t used = 0;
    if (!EditComments(old.data() + magic.size(), old.size() - magic.size(), x, true, &comments, &used)) return false;
    comments.insert(comments.begin(), magic.begin(), magic.end());
    comments.insert(comments.end(), old.begin() + static_cast<ptrdiff_t>(magic.size() + used), old.end());  // the framing bit, Opus' own extra data
    old = std::move(comments);

    Bytes lacing, data;
    std::vector<bool> ends;
    for (const Bytes& p : packets) {
        for (size_t left = p.size();; left -= 255) {
            lacing.push_back(static_cast<uint8_t>(std::min<size_t>(left, 255)));
            ends.push_back(left < 255);
            if (left < 255) break;
        }
        Put(data, p);
    }
    FilePatch::Part part{first, pos - first, {}};
    uint32_t made = 0;
    for (size_t s = 0, d = 0; s < lacing.size(); ++made) {
        const size_t n = std::min<size_t>(255, lacing.size() - s), at = part.put.size();
        size_t body = 0;
        bool anyEnd = false;
        for (size_t i = s; i < s + n; ++i) body += lacing[i], anyEnd = anyEnd || ends[i];
        Put(part.put, std::string_view("OggS\0", 5));
        part.put.push_back(s > 0 && !ends[s - 1] ? 1 : 0);  // goes on from the page before
        for (int i = 0; i < 8; ++i) part.put.push_back(anyEnd ? 0 : 0xFF);
        PutLe32(part.put, serial);
        part.put.resize(part.put.size() + 8);  // number and checksum
        part.put.push_back(static_cast<uint8_t>(n));
        Put(part.put, lacing.data() + s, n);
        Put(part.put, data.data() + d, body);
        SealPage(part.put.data() + at, part.put.size() - at, made + 1);
        s += n, d += body;
    }
    if (made != pages) {  // the sound's pages get new numbers
        Put(part.put, f.data() + pos, f.size() - pos);
        const size_t shift = part.put.size() - f.size();  // from a file offset to one in `put` (wraps, as both do)
        for (size_t at = pos; at < f.size();) {
            const size_t size = pageAt(at);
            if (!size) {
                if (f.size() - at > 65307) return false;  // not a cut-off last page
                break;
            }
            if (Le32(f.data() + at + 14) == serial) SealPage(part.put.data() + at + shift, size, Le32(f.data() + at + 18) + made - pages);
            at += size;
        }
        part.cut = f.size() - first;
    }
    patch->parts.push_back(std::move(part));
    return true;
}

// --- MP4 ------------------------------------------------------------------------------------------------

struct Atom {
    uint64_t at = 0, size = 0;
    uint32_t head = 8;
    char type[5] = {};
    bool toEnd = false;
    bool Is(const char* t) const { return memcmp(type, t, 4) == 0; }
};

bool AtomAt(ByteSource& src, uint64_t at, uint64_t end, Atom* a) {
    uint8_t h[16];
    if (at + 8 > end || src.Read(at, h, 8) != 8) return false;
    *a = Atom{at, Be32(h), 8, {}, false};
    memcpy(a->type, h + 4, 4);
    if (a->size == 1) {
        if (src.Read(at + 8, h + 8, 8) != 8) return false;
        a->size = (uint64_t{Be32(h + 8)} << 32) | Be32(h + 12);
        a->head = 16;
    } else if (a->size == 0) {
        a->size = end - at;
        a->toEnd = true;
    }
    return a->size >= a->head && a->size <= end - at;
}

// The first child `type` of m[from..to), and where the children end. `ok` false when they don't add up.
bool Child(const Bytes& m, size_t from, size_t to, const char* type, Atom* found, size_t* end, bool* ok) {
    MemorySource src(m.data(), to);
    bool have = false;
    *end = from;
    while (*end + 8 <= to) {  // less is QuickTime's closing zeros
        Atom a;
        if (!AtomAt(src, *end, to, &a) || a.toEnd) return *ok = false;
        if (!have && a.Is(type)) *found = a, have = true;
        *end = static_cast<size_t>(a.at + a.size);
    }
    return have;
}

void PutAtom(Bytes& out, const char* type, const Bytes& body) {
    PutBe32(out, body.size() + 8);
    Put(out, type, 4);
    Put(out, body);
}

void PutItem(Bytes& out, const char* type, uint8_t kind, const Bytes& value) {
    Bytes data{0, 0, 0, kind, 0, 0, 0, 0};
    Put(data, value);
    Bytes item;
    PutAtom(item, "data", data);
    PutAtom(out, type, item);
}

// The items of an "ilst" (p[0..n), its header left out) with the edit applied.
bool EditItems(const uint8_t* p, size_t n, const Edit& x, Bytes* out) {
    const TagEdit& e = x.e;
    auto replaced = [&](const Atom& a) {
        return (e.title && a.Is("\xA9nam")) || (e.artist && a.Is("\xA9" "ART")) || (e.album && a.Is("\xA9" "alb")) ||
               (e.albumArtist && a.Is("aART")) || (e.genre && (a.Is("\xA9gen") || a.Is("gnre"))) || (e.year && a.Is("\xA9" "day")) ||
               (x.track && a.Is("trkn")) || (x.disc && a.Is("disk")) || (e.cover != TagEdit::Cover::Keep && a.Is("covr"));
    };
    MemorySource src(p, n);
    for (uint64_t pos = 0; pos < n;) {
        Atom a;
        if (!AtomAt(src, pos, n, &a) || a.toEnd) return false;
        if (!replaced(a)) Put(*out, p + pos, static_cast<size_t>(a.size));
        pos += a.size;
    }
    auto text = [&](const char* type, const std::wstring& s) {
        const std::string u = json::ToUtf8(s);
        if (!u.empty()) PutItem(*out, type, 1, Bytes(u.begin(), u.end()));
    };
    auto pair = [&](const char* type, int a, int b, bool tail) {
        if (a <= 0 && b <= 0) return;
        a = std::clamp(a, 0, 0xFFFF), b = std::clamp(b, 0, 0xFFFF);
        Bytes v{0, 0, static_cast<uint8_t>(a >> 8), static_cast<uint8_t>(a), static_cast<uint8_t>(b >> 8), static_cast<uint8_t>(b)};
        if (tail) v.resize(8);
        PutItem(*out, type, 0, v);
    };
    if (e.title) text("\xA9nam", *e.title);
    if (e.artist) text("\xA9" "ART", *e.artist);
    if (e.album) text("\xA9" "alb", *e.album);
    if (e.albumArtist) text("aART", *e.albumArtist);
    if (e.genre) text("\xA9gen", *e.genre);
    if (e.year) text("\xA9" "day", x.Year());
    if (x.track) pair("trkn", x.trackNo, x.trackTotal, true);
    if (x.disc) pair("disk", x.discNo, x.discTotal, false);
    if (e.cover == TagEdit::Cover::Set) PutItem(*out, "covr", IsPng(e.picture) ? 14 : 13, e.picture);
    return true;
}

bool PlanMp4(ByteSource& src, const Edit& x, FilePatch* patch) {
    Atom moov;
    bool have = false;
    for (uint64_t pos = 0; pos < src.Size();) {
        Atom a;
        if (!AtomAt(src, pos, src.Size(), &a) || a.toEnd) return false;  // an atom "to the end" would swallow a new index
        uint8_t brand[4];
        if (a.Is("ftyp") && src.Read(a.at + a.head, brand, 4) == 4 && memcmp(brand, "qt  ", 4) == 0) return false;  // QuickTime keeps tags elsewhere
        if (a.Is("moov") && !have) moov = a, have = true;
        pos = a.at + a.size;
    }
    Bytes m;
    if (!have || moov.head != 8 || moov.size > kMaxTag || !ReadAll(src, moov.at, moov.size, &m)) return false;

    // moov > udta > meta > ilst, as far as they exist; `chain`: whose sizes grow along.
    bool ok = true;
    std::vector<Atom> chain{Atom{0, moov.size, 8, {}, false}};
    Atom a;
    size_t insertAt = 0, room = 0;
    Bytes items;
    if (Child(m, 8, m.size(), "udta", &a, &insertAt, &ok)) {
        chain.push_back(a);
        if (Child(m, static_cast<size_t>(a.at + 8), static_cast<size_t>(a.at + a.size), "meta", &a, &insertAt, &ok)) {
            if (a.size < 20) return false;
            chain.push_back(a);
            const size_t inner = static_cast<size_t>(a.at + 8) + (memcmp(m.data() + a.at + 12, "hdlr", 4) == 0 ? 0 : 4);
            const size_t end = static_cast<size_t>(a.at + a.size);
            Atom ilst;
            if (Child(m, inner, end, "ilst", &ilst, &insertAt, &ok)) {
                insertAt = static_cast<size_t>(ilst.at);
                room = static_cast<size_t>(ilst.size);
                if (!EditItems(m.data() + ilst.at + 8, room - 8, x, &items)) return false;
                MemorySource ms(m.data(), end);
                Atom next;
                if (insertAt + room < end && AtomAt(ms, insertAt + room, end, &next) && next.Is("free")) room += static_cast<size_t>(next.size);
            }
        }
    }
    if (!ok) return false;
    if (!room && !EditItems(nullptr, 0, x, &items)) return false;
    Bytes fresh;
    PutAtom(fresh, "ilst", items);
    if (room && (fresh.size() == room || fresh.size() + 8 <= room) && room - fresh.size() <= (1u << 20)) {
        if (const size_t spare = room - fresh.size()) PutAtom(fresh, "free", Bytes(spare - 8));
        patch->parts.push_back({moov.at + insertAt, room, std::move(fresh)});
        return true;
    }
    PutAtom(fresh, "free", Bytes(kRoom));
    if (chain.size() < 3) {  // no "meta" yet
        Bytes meta(4);
        Bytes handler(4 + 4);
        Put(handler, std::string_view("mdirappl", 8));
        handler.resize(handler.size() + 9);
        PutAtom(meta, "hdlr", handler);
        Put(meta, fresh);
        fresh.clear();
        PutAtom(fresh, "meta", meta);
        if (chain.size() < 2) {
            Bytes udta;
            PutAtom(udta, "udta", fresh);
            fresh = std::move(udta);
        }
    }
    const size_t grows = fresh.size() - room;  // may wrap: so does the sum below
    for (const Atom& c : chain) {
        const uint32_t size = static_cast<uint32_t>(c.size + grows);
        for (int i = 0; i < 4; ++i) m[static_cast<size_t>(c.at) + static_cast<size_t>(i)] = static_cast<uint8_t>(size >> (24 - 8 * i));
    }
    m.erase(m.begin() + static_cast<ptrdiff_t>(insertAt), m.begin() + static_cast<ptrdiff_t>(insertAt + room));
    m.insert(m.begin() + static_cast<ptrdiff_t>(insertAt), fresh.begin(), fresh.end());
    patch->parts.push_back({moov.at + 4, 4, {'f', 'r', 'e', 'e'}});  // the sound and the picture stay where they are
    patch->parts.push_back({src.Size(), 0, std::move(m)});
    return true;
}

// --- checking and writing -------------------------------------------------------------------------------

// The patched file reads as asked: the same sound, the new values.
bool ReadsBack(ByteSource& src, const FilePatch& patch, const TagEdit& e, const TagInfo& before) {
    PatchedSource after(src, patch);
    TagInfo t;
    if (!ReadTags(after, &t) || t.format != before.format || t.damaged || std::abs(t.duration - before.duration) > 0.1) return false;
    auto text = [](const std::optional<std::wstring>& want, const std::wstring& got) { return !want || want->empty() || *want == got; };
    auto number = [](const std::optional<int>& want, int got) { return !want || *want <= 0 || *want == got; };
    return text(e.title, t.title) && text(e.artist, t.artist) && text(e.album, t.album) && text(e.albumArtist, t.albumArtist) &&
           text(e.genre, t.genre) && number(e.year, t.year) && number(e.track, t.track) && number(e.trackTotal, t.trackTotal) &&
           number(e.disc, t.disc) && number(e.discTotal, t.discTotal) && (e.cover != TagEdit::Cover::Set || t.hasCover);
}

struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    ~Handle() { Close(); }
    void Close() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
    }
};

bool WriteAt(HANDLE h, uint64_t at, const Bytes& b) {
    OVERLAPPED o{};
    o.Offset = static_cast<DWORD>(at);
    o.OffsetHigh = static_cast<DWORD>(at >> 32);
    DWORD done = 0;
    return b.empty() || (WriteFile(h, b.data(), static_cast<DWORD>(b.size()), &done, &o) && done == b.size());
}

bool WriteInPlace(const std::wstring& path, ByteSource& src, const FilePatch& patch) {
    Handle f;
    f.h = CreateFileW(LongPath(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                      OPEN_EXISTING, 0, nullptr);
    if (f.h == INVALID_HANDLE_VALUE) return false;
    std::vector<Bytes> old(patch.parts.size());
    for (size_t i = 0; i < old.size(); ++i)
        if (!ReadAll(src, patch.parts[i].at, patch.parts[i].cut, &old[i])) return false;
    // From the end: an MP4's new index is on the disk before the old one is retired.
    size_t i = old.size();
    while (i > 0 && WriteAt(f.h, patch.parts[i - 1].at, patch.parts[i - 1].put) && (i == 1 || FlushFileBuffers(f.h))) --i;
    if (i == 0) return true;
    for (size_t k = i - 1; k < old.size(); ++k) WriteAt(f.h, patch.parts[k].at, old[k]);  // a full disk: as it was
    LARGE_INTEGER end;
    end.QuadPart = static_cast<LONGLONG>(src.Size());
    if (SetFilePointerEx(f.h, end, nullptr, FILE_BEGIN)) SetEndOfFile(f.h);
    return false;
}

bool WriteCopy(const std::wstring& path, ByteSource& src, const FilePatch& patch) {
    const std::wstring to = LongPath(path), temp = to + L".moonbow-tmp";
    PatchedSource after(src, patch);
    Handle f;
    f.h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f.h == INVALID_HANDLE_VALUE) return false;
    Bytes buf(static_cast<size_t>(std::min<uint64_t>(1u << 20, std::max<uint64_t>(after.Size(), 1))));
    bool ok = true;
    for (uint64_t pos = 0; ok && pos < after.Size();) {
        buf.resize(static_cast<size_t>(std::min<uint64_t>(buf.capacity(), after.Size() - pos)));
        ok = after.Read(pos, buf.data(), buf.size()) == buf.size() && WriteAt(f.h, pos, buf);
        pos += buf.size();
    }
    ok = ok && FlushFileBuffers(f.h);
    f.Close();
    // Keeps the creation date, the attributes and the permissions of the old file.
    ok = ok && ReplaceFileW(to.c_str(), temp.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr);
    if (!ok) DeleteFileW(temp.c_str());
    return ok;
}

}  // namespace

bool FilePatch::InPlace(uint64_t fileSize) const {
    return std::all_of(parts.begin(), parts.end(), [&](const Part& p) { return p.put.size() == p.cut || (!p.cut && p.at == fileSize); });
}

PatchedSource::PatchedSource(ByteSource& src, const FilePatch& patch) : src_(src) {
    uint64_t from = 0;
    auto add = [&](uint64_t size, uint64_t at, const uint8_t* put) {
        if (size) pieces_.push_back({size_, size, at, put});
        size_ += size;
    };
    for (const FilePatch::Part& p : patch.parts) {
        add(p.at - from, from, nullptr);
        add(p.put.size(), 0, p.put.data());
        from = p.at + p.cut;
    }
    add(src.Size() - from, from, nullptr);
}

size_t PatchedSource::Read(uint64_t offset, void* buf, size_t n) {
    size_t done = 0;
    for (const Piece& p : pieces_) {
        if (done == n || offset + done >= p.to + p.size) continue;
        if (offset + done < p.to) break;
        const uint64_t in = offset + done - p.to;
        const size_t take = static_cast<size_t>(std::min<uint64_t>(n - done, p.size - in));
        uint8_t* to = static_cast<uint8_t*>(buf) + done;
        if (p.put) memcpy(to, p.put + in, take);
        else if (src_.Read(p.from + in, to, take) != take) break;
        done += take;
    }
    return done;
}

bool WritesTags(std::wstring_view path) {
    const size_t dot = path.find_last_of(L".\\/");
    if (dot == std::wstring_view::npos || path[dot] != L'.') return false;
    const std::wstring ext(path.substr(dot));
    for (const wchar_t* known : {L".mp3", L".flac", L".m4a", L".m4b", L".mp4", L".m4v", L".ogg", L".oga", L".opus"})
        if (_wcsicmp(ext.c_str(), known) == 0) return true;
    return false;
}

bool PlanTags(ByteSource& src, const TagEdit& edit, FilePatch* patch) {
    patch->parts.clear();
    TagInfo before;
    if (edit.Empty() || (edit.cover == TagEdit::Cover::Set && !IsPicture(edit.picture)) || !ReadTags(src, &before) || before.damaged)
        return false;
    const Edit x(edit, before);
    bool ok = false;
    switch (before.format) {
        case TagFormat::Mp3: ok = PlanMp3(src, x, patch); break;
        case TagFormat::Flac: ok = PlanFlac(src, x, patch); break;
        case TagFormat::Ogg:
        case TagFormat::Opus: ok = PlanOgg(src, x, before.format == TagFormat::Opus, patch); break;
        case TagFormat::Mp4: ok = PlanMp4(src, x, patch); break;
        default: break;
    }
    return ok && ReadsBack(src, *patch, edit, before);
}

TagWrite WriteTags(const std::wstring& path, const TagEdit& edit) {
    FilePatch patch;
    FileSource src(path);
    if (!src.Ok()) return TagWrite::Failed;
    if (!PlanTags(src, edit, &patch)) return TagWrite::Unsupported;
    return (patch.InPlace(src.Size()) ? WriteInPlace(path, src, patch) : WriteCopy(path, src, patch)) ? TagWrite::Ok : TagWrite::Failed;
}

}  // namespace library
