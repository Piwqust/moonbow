#pragma once
// The wire protocol between the player and its background worker (audio/WorkerClient.h): `Moonbow.exe
// --worker` decodes sound for the loudness scan and the intro finder in a process of its own and talks over
// its stdin and stdout. Header-only and free of I/O, so tests/core_tests.cpp checks it on bytes.
//
// A frame is a 16-byte header (magic, version, type, request id, payload size; little-endian) and the
// payload. The reader trusts nothing: a size is checked against its cap before anything is allocated, every
// number must be finite and in range, and a payload must be used up exactly. A worker with a bug then
// costs a song, not the player.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace audio::worker {

inline constexpr uint32_t kMagic = 0x4B57424Du;  // "MBWK"
inline constexpr uint16_t kVersion = 1;
inline constexpr size_t kHeaderSize = 16;
inline constexpr size_t kMaxPayload = 256 * 1024;  // the biggest real frame is a print: about 24 KB
inline constexpr size_t kMaxPathBytes = 32 * 1024;  // UTF-8
inline constexpr size_t kMaxPrintWords = 16384;     // 27 minutes at ten words a second; a window is ten
inline constexpr unsigned kIdleExitMs = 30000;      // the worker leaves after this long without a job
inline constexpr double kMaxSeconds = 7 * 86400.0;  // of sound: nothing longer is a song

enum class Type : uint16_t { Ready = 1, Loudness, LoudnessDone, Print, PrintDone, Last = PrintDone };

struct Header {
    Type type = Type::Ready;
    uint32_t id = 0;
    uint32_t size = 0;
};

enum class HeaderError { None, Magic, Version, Type, Size };

class Writer {
public:
    void U8(uint8_t v) { bytes_.push_back(v); }
    void U16(uint16_t v) { Put(v, 2); }
    void U32(uint32_t v) { Put(v, 4); }
    void F64(double v) {
        uint64_t u;
        std::memcpy(&u, &v, sizeof u);
        Put(u, 8);
    }
    void Str(std::string_view s) {
        U32(static_cast<uint32_t>(s.size()));
        bytes_.insert(bytes_.end(), s.begin(), s.end());
    }
    void Words(const std::vector<uint32_t>& w) {
        U32(static_cast<uint32_t>(w.size()));
        for (uint32_t v : w) U32(v);
    }
    std::vector<uint8_t> Take() { return std::move(bytes_); }

private:
    void Put(uint64_t v, int n) {
        for (int i = 0; i < n; ++i) bytes_.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
    std::vector<uint8_t> bytes_;
};

class Reader {
public:
    Reader(const uint8_t* data, size_t size) : p_(data), end_(data + size) {}
    bool U8(uint8_t* v) { return Get(v, 1); }
    bool U16(uint16_t* v) { return Get(v, 2); }
    bool U32(uint32_t* v) { return Get(v, 4); }
    bool F64(double* v) {
        uint64_t u = 0;
        if (!Get(&u, 8)) return false;
        std::memcpy(v, &u, sizeof *v);
        return std::isfinite(*v);
    }
    bool Str(std::string* s, size_t max) {
        uint32_t n = 0;
        if (!U32(&n) || n > max || n > Left()) return false;
        s->assign(reinterpret_cast<const char*>(p_), n);
        p_ += n;
        return true;
    }
    bool Words(std::vector<uint32_t>* w, size_t max) {
        uint32_t n = 0;
        if (!U32(&n) || n > max || static_cast<size_t>(n) * 4 > Left()) return false;  // before reserving anything
        w->resize(n);
        for (uint32_t& v : *w) U32(&v);
        return true;
    }
    bool AtEnd() const { return p_ == end_; }

private:
    size_t Left() const { return static_cast<size_t>(end_ - p_); }
    template <class T>
    bool Get(T* v, size_t n) {
        if (Left() < n) return false;
        uint64_t u = 0;
        for (size_t i = 0; i < n; ++i) u |= static_cast<uint64_t>(p_[i]) << (8 * i);
        p_ += n;
        *v = static_cast<T>(u);
        return true;
    }
    const uint8_t* p_;
    const uint8_t* end_;
};

// Header and payload in one buffer; empty when the payload is over the cap (a bug of the sender).
inline std::vector<uint8_t> Frame(Type type, uint32_t id, const std::vector<uint8_t>& payload) {
    if (payload.size() > kMaxPayload) return {};
    Writer w;
    w.U32(kMagic);
    w.U16(kVersion);
    w.U16(static_cast<uint16_t>(type));
    w.U32(id);
    w.U32(static_cast<uint32_t>(payload.size()));
    std::vector<uint8_t> out = w.Take();
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

// `bytes` is kHeaderSize long.
inline HeaderError ParseHeader(const uint8_t* bytes, Header* out) {
    Reader r(bytes, kHeaderSize);
    uint32_t magic = 0, id = 0, size = 0;
    uint16_t version = 0, type = 0;
    r.U32(&magic);
    r.U16(&version);
    r.U16(&type);
    r.U32(&id);
    r.U32(&size);
    if (magic != kMagic) return HeaderError::Magic;
    if (version != kVersion) return HeaderError::Version;
    if (type < static_cast<uint16_t>(Type::Ready) || type > static_cast<uint16_t>(Type::Last)) return HeaderError::Type;
    if (size > kMaxPayload) return HeaderError::Size;
    *out = {static_cast<Type>(type), id, size};
    return HeaderError::None;
}

inline bool InRange(double v, double lo, double hi) {
    return std::isfinite(v) && v >= lo && v <= hi;
}

// What the player asks, and what comes back. Paths are UTF-8.
struct Ready {
    uint32_t pid = 0;  // the worker's own, so the player can tell it from a stranger on the pipe
};

struct LoudnessJob {
    std::string path;
};

struct LoudnessDone {
    bool ok = false;  // the song could be measured; the numbers are audio::LoudnessResult's
    double lufs = -200, range = 0, peak = -200, seconds = 0;
};

struct PrintJob {
    bool credits = false;  // the last minutes of the episode, else the first
    std::string path;
};

struct PrintDone {
    bool ok = false;
    double offset = 0;            // where the window starts in the file (the credits': late)
    std::vector<uint32_t> words;  // audio/IntroPrint.h's fingerprint of the window
};

inline std::vector<uint8_t> Encode(const Ready& m) {
    Writer w;
    w.U32(m.pid);
    return w.Take();
}
inline std::vector<uint8_t> Encode(const LoudnessJob& m) {
    Writer w;
    w.Str(m.path);
    return w.Take();
}
inline std::vector<uint8_t> Encode(const LoudnessDone& m) {
    Writer w;
    w.U8(m.ok ? 1 : 0);
    w.F64(m.lufs);
    w.F64(m.range);
    w.F64(m.peak);
    w.F64(m.seconds);
    return w.Take();
}
inline std::vector<uint8_t> Encode(const PrintJob& m) {
    Writer w;
    w.U8(m.credits ? 1 : 0);
    w.Str(m.path);
    return w.Take();
}
inline std::vector<uint8_t> Encode(const PrintDone& m) {
    Writer w;
    w.U8(m.ok ? 1 : 0);
    w.F64(m.offset);
    w.Words(m.words);
    return w.Take();
}

inline bool GoodPath(const std::string& p) {
    return !p.empty() && p.find('\0') == std::string::npos;
}

inline bool Decode(const std::vector<uint8_t>& b, Ready* m) {
    Reader r(b.data(), b.size());
    return r.U32(&m->pid) && r.AtEnd();
}
inline bool Decode(const std::vector<uint8_t>& b, LoudnessJob* m) {
    Reader r(b.data(), b.size());
    return r.Str(&m->path, kMaxPathBytes) && GoodPath(m->path) && r.AtEnd();
}
inline bool Decode(const std::vector<uint8_t>& b, LoudnessDone* m) {
    Reader r(b.data(), b.size());
    uint8_t ok = 0;
    if (!r.U8(&ok) || ok > 1 || !r.F64(&m->lufs) || !r.F64(&m->range) || !r.F64(&m->peak) || !r.F64(&m->seconds) ||
        !r.AtEnd())
        return false;
    m->ok = ok == 1;
    return InRange(m->lufs, -200, 100) && InRange(m->range, 0, 400) && InRange(m->peak, -200, 20) &&
           InRange(m->seconds, 0, kMaxSeconds);
}
inline bool Decode(const std::vector<uint8_t>& b, PrintJob* m) {
    Reader r(b.data(), b.size());
    uint8_t credits = 0;
    if (!r.U8(&credits) || credits > 1 || !r.Str(&m->path, kMaxPathBytes) || !GoodPath(m->path) || !r.AtEnd()) return false;
    m->credits = credits == 1;
    return true;
}
inline bool Decode(const std::vector<uint8_t>& b, PrintDone* m) {
    Reader r(b.data(), b.size());
    uint8_t ok = 0;
    if (!r.U8(&ok) || ok > 1 || !r.F64(&m->offset) || !r.Words(&m->words, kMaxPrintWords) || !r.AtEnd()) return false;
    m->ok = ok == 1;
    return InRange(m->offset, 0, kMaxSeconds);
}

// How long a job may take before the worker is given up on: a floor for a slow start and a slow disk,
// a tenth of the sound's length on top (the real speed is some eighty times faster), and a cap so
// that one stuck file never holds the scan for long. A length that is not known counts as none.
inline unsigned DeadlineMs(double seconds) {
    constexpr double kFloorMs = 45000, kCapMs = 900000, kMsPerSecond = 100;
    if (!(seconds > 0)) seconds = 0;
    return static_cast<unsigned>(std::min(kCapMs, kFloorMs + std::min(seconds, kMaxSeconds) * kMsPerSecond));
}

// A song that took the worker down twice (or hung it) is not handed to it again in this run.
class Strikes {
public:
    static constexpr int kLimit = 2;
    // The count after this one.
    int Add(const std::wstring& path) { return ++count_[Fold(path)]; }
    bool Banned(const std::wstring& path) const {
        const auto it = count_.find(Fold(path));
        return it != count_.end() && it->second >= kLimit;
    }

private:
    static std::wstring Fold(std::wstring s) {
        for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
        return s;
    }
    std::map<std::wstring, int> count_;
};

// Test-only fault injection (`--test-crash=` and `--test-hang=` of the worker, given only to automation
// instances): whether the file name of `path` has `needle` in it, case aside.
inline bool NameHas(std::wstring_view path, std::wstring_view needle) {
    if (needle.empty()) return false;
    const size_t slash = path.find_last_of(L"\\/");
    std::wstring name(slash == std::wstring_view::npos ? path : path.substr(slash + 1));
    std::wstring n(needle);
    for (wchar_t& c : name) c = static_cast<wchar_t>(std::towlower(c));
    for (wchar_t& c : n) c = static_cast<wchar_t>(std::towlower(c));
    return name.find(n) != std::wstring::npos;
}

}  // namespace audio::worker
