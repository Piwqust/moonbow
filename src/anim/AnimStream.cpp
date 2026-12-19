#include "anim/AnimStream.h"

#include "anim/Animation.h"
#include "core/Json.h"
#include "library/MediaTypes.h"

#include <mpv/stream_cb.h>

#include <compressapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "cabinet.lib")

namespace anim {

namespace {

constexpr std::wstring_view kScheme = L"anim://";
constexpr std::string_view kFrame = "FRAME\n";

// shortcut: one limit for all open animations (a sticker of 3 s takes 100 MB at 1080 x 1080, 16 MB in a grid's cell);
// what is over it is drawn again every time round.
constexpr size_t kMostKept = size_t{256} << 20;
std::atomic<size_t> g_kept{0};

// Windows' own quick packer (XPRESS): a frame comes back in a tenth of the time it takes to draw. One per thread.
class Packer {
public:
    Packer() {
        if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS | COMPRESS_RAW, nullptr, &pack_)) pack_ = nullptr;
        if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS | COMPRESS_RAW, nullptr, &unpack_)) unpack_ = nullptr;
    }
    ~Packer() {
        if (pack_) CloseCompressor(pack_);
        if (unpack_) CloseDecompressor(unpack_);
    }
    Packer(const Packer&) = delete;
    Packer& operator=(const Packer&) = delete;
    std::vector<uint8_t> Pack(const uint8_t* data, size_t size) {  // empty when that saves little
        buffer_.resize(size);
        SIZE_T n = 0;
        if (!pack_ || !unpack_ || !Compress(pack_, data, size, buffer_.data(), size, &n) || n > size / 2) return {};
        return {buffer_.begin(), buffer_.begin() + static_cast<ptrdiff_t>(n)};
    }
    bool Unpack(const std::vector<uint8_t>& packed, uint8_t* out, size_t size) {
        SIZE_T n = 0;
        return Decompress(unpack_, packed.data(), packed.size(), out, size, &n) && n == size;
    }

private:
    COMPRESSOR_HANDLE pack_ = nullptr;
    DECOMPRESSOR_HANDLE unpack_ = nullptr;
    std::vector<uint8_t> buffer_;
};

// Complex animations take longer to draw than a frame lasts, so a few threads draw the next frames while mpv shows
// this one, each with an animation of its own. After the last frame they go on with the first: animations repeat, and
// from the second time round the frames come from memory.
class Stream {
public:
    Stream(std::unique_ptr<Source> source, std::wstring path, int side, bool flat)
        : path_(std::move(path)), side_(side), flat_(flat), info_(source->Get()) {
        const size_t pixels = static_cast<size_t>(info_.w) * static_cast<size_t>(info_.h);
        char text[160];
        snprintf(text, sizeof(text), "YUV4MPEG2 W%d H%d F%ld:1000 Ip A1:1 %s XCOLORRANGE=FULL\n", info_.w, info_.h,
                 std::lround(info_.fps * 1000), flat ? "C444" : "C444alpha");
        header_ = text;
        frameSize_ = kFrame.size() + pixels * (flat ? 3 : 4);
        const int cores = static_cast<int>(std::thread::hardware_concurrency());
        const int threads = std::min(info_.frames, pixels < 400 * 400 ? 2 : std::clamp(cores / 4, 1, 4));
        slots_.resize(static_cast<size_t>(std::min(info_.frames, threads + 2)));
        kept_.resize(static_cast<size_t>(info_.frames));
        for (int i = 0; i < threads; ++i)
            threads_.emplace_back([this, own = i == 0 ? std::shared_ptr<Source>(std::move(source)) : nullptr] { Draw(own); });
    }
    ~Stream() {
        Cancel();
        for (std::thread& t : threads_) t.join();
        for (const auto& k : kept_) g_kept -= k.size();
    }

    int64_t Size() const { return static_cast<int64_t>(header_.size() + frameSize_ * static_cast<size_t>(info_.frames)); }

    int64_t Seek(int64_t to) {
        if (to < 0 || to > Size()) return -1;
        return at_ = to;
    }

    int64_t Read(char* out, uint64_t bytes) {
        if (at_ >= Size()) return 0;
        const size_t at = static_cast<size_t>(at_);
        size_t n = 0;
        if (at < header_.size()) {
            n = static_cast<size_t>(std::min<uint64_t>(bytes, header_.size() - at));
            std::memcpy(out, header_.data() + at, n);
        } else {
            const int frame = static_cast<int>((at - header_.size()) / frameSize_);
            const size_t inside = (at - header_.size()) % frameSize_;
            std::unique_lock lock(mutex_);
            if (wanted_ != frame) {
                wanted_ = frame;
                changed_.notify_all();
            }
            const Slot* slot = nullptr;
            changed_.wait(lock, [&] {
                slot = Find(frame);
                return cancel_ || (slot && slot->state != Slot::Drawing);
            });
            if (cancel_ || slot->state == Slot::Failed) return -1;
            n = static_cast<size_t>(std::min<uint64_t>(bytes, frameSize_ - inside));
            std::memcpy(out, slot->bytes.data() + inside, n);
        }
        at_ += static_cast<int64_t>(n);
        return static_cast<int64_t>(n);
    }

    void Cancel() {
        std::lock_guard lock(mutex_);
        cancel_ = true;
        changed_.notify_all();
    }

private:
    struct Slot {
        int frame = -1;
        enum : uint8_t { Drawing, Done, Failed } state = Done;
        std::vector<uint8_t> bytes;
    };

    const Slot* Find(int frame) const {
        for (const Slot& s : slots_)
            if (s.frame == frame) return &s;
        return nullptr;
    }
    // How soon a frame is needed: 0 = now.
    int Distance(int frame) const { return (frame - wanted_ + info_.frames) % info_.frames; }

    // The next frame to draw, in the slot of one no longer needed. Null when all are there.
    Slot* Take() {
        for (int i = 0; i < static_cast<int>(slots_.size()); ++i) {
            const int frame = (wanted_ + i) % info_.frames;
            if (Find(frame)) continue;
            for (Slot& s : slots_)
                if (s.state != Slot::Drawing && (s.frame < 0 || Distance(s.frame) >= static_cast<int>(slots_.size()))) {
                    s.frame = frame;
                    s.state = Slot::Drawing;
                    return &s;
                }
            return nullptr;
        }
        return nullptr;
    }

    void Draw(std::shared_ptr<Source> source) {
        if (!source) source = Open(path_, side_);
        std::vector<uint32_t> px(static_cast<size_t>(info_.w) * static_cast<size_t>(info_.h));
        Packer packer;
        std::unique_lock lock(mutex_);
        for (;;) {
            Slot* slot = nullptr;
            changed_.wait(lock, [&] { return cancel_ || (slot = Take()) != nullptr; });
            if (cancel_) return;
            const int frame = slot->frame;
            std::vector<uint8_t>& kept = kept_[static_cast<size_t>(frame)];  // set once, by the thread that has the frame
            const bool hurry = Distance(frame) < 2;                        // mpv is waiting: packed another time
            lock.unlock();
            slot->bytes.resize(frameSize_);
            std::memcpy(slot->bytes.data(), kFrame.data(), kFrame.size());
            uint8_t* planes = slot->bytes.data() + kFrame.size();
            const size_t size = frameSize_ - kFrame.size();
            bool ok = !kept.empty() && packer.Unpack(kept, planes, size);
            if (!ok) {
                // The file can change under the player: another size would not fit.
                ok = source && source->Get().w == info_.w && source->Get().h == info_.h && source->Frame(frame, px.data(), cancel_);
                if (ok) ToPlanes(px.data(), info_.w, info_.h, flat_, planes);
                if (ok && !hurry && kept.empty() && g_kept < kMostKept) {
                    kept = packer.Pack(planes, size);
                    g_kept += kept.size();
                }
            }
            lock.lock();
            slot->state = ok ? Slot::Done : Slot::Failed;
            changed_.notify_all();
        }
    }

    const std::wstring path_;
    const int side_;
    const bool flat_;
    const Info info_;
    std::string header_;
    size_t frameSize_ = 0;
    int64_t at_ = 0;

    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<Slot> slots_;
    std::vector<std::vector<uint8_t>> kept_;  // by frame, packed
    int wanted_ = 0;
    std::atomic<bool> cancel_{false};
    std::vector<std::thread> threads_;
};

Stream* Of(void* cookie) { return static_cast<Stream*>(cookie); }

}  // namespace

int OpenStream(void*, char* uri, mpv_stream_cb_info* info) {
    const std::wstring url = json::ToWide(uri);
    const size_t bar = url.find(L'|');
    if (bar == std::wstring::npos) return MPV_ERROR_LOADING_FAILED;
    std::wstring how = url.substr(kScheme.size(), bar - kScheme.size());
    const bool flat = how.starts_with(L"flat");
    if (flat) how.erase(0, 4);
    const int side = how.empty() ? kFullSide : std::clamp(_wtoi(how.c_str()), 64, kFullSide);
    const std::wstring path = url.substr(bar + 1);
    auto source = Open(path, side);
    if (!source) return MPV_ERROR_LOADING_FAILED;
    info->cookie = new Stream(std::move(source), path, side, flat);
    info->read_fn = [](void* c, char* buffer, uint64_t bytes) { return Of(c)->Read(buffer, bytes); };
    info->seek_fn = [](void* c, int64_t offset) -> int64_t {
        const int64_t at = Of(c)->Seek(offset);
        return at < 0 ? MPV_ERROR_GENERIC : at;
    };
    info->size_fn = [](void* c) { return Of(c)->Size(); };
    info->close_fn = [](void* c) { delete Of(c); };
    info->cancel_fn = [](void* c) { Of(c)->Cancel(); };
    return 0;
}

bool RegisterMpvProtocol(HMODULE libmpv, mpv_handle* mpv) {
    const auto add = reinterpret_cast<decltype(&::mpv_stream_cb_add_ro)>(GetProcAddress(libmpv, "mpv_stream_cb_add_ro"));
    return add && add(mpv, "anim", nullptr, OpenStream) >= 0;
}

std::wstring MpvPath(const std::wstring& path, bool flat, int side) {
    if (!library::IsAnimationPath(path)) return library::LongPath(path);
    // "|" is in no file name.
    return std::wstring(kScheme) + (flat ? L"flat" : L"") + (side > 0 ? std::to_wstring(side) : L"") + L"|" + path;
}

std::wstring PlainPath(const std::wstring& mpvPath) {
    if (mpvPath.starts_with(kScheme))
        if (const size_t bar = mpvPath.find(L'|'); bar != std::wstring::npos) return mpvPath.substr(bar + 1);
    return library::PlainPath(mpvPath);
}

void ToPlanes(const uint32_t* px, int w, int h, bool flat, uint8_t* out) {
    // mpv's own rule for a video that doesn't name its colours (mp_csp_guess_colorspace).
    const bool hd = w >= 1280 || h > 576;
    const double kr = hd ? 0.2126 : 0.299, kb = hd ? 0.0722 : 0.114, kg = 1 - kr - kb;
    auto fix = [](double v) { return static_cast<int>(std::lround(v * 65536)); };
    const int yr = fix(kr), yb = fix(kb), yg = 65536 - yr - yb;
    const int ur = fix(-kr / (2 * (1 - kb))), ug = fix(-kg / (2 * (1 - kb))), ub = 32768;
    const int vr = 32768, vg = fix(-kg / (2 * (1 - kr))), vb = fix(-kb / (2 * (1 - kr)));
    constexpr int kHalf = 1 << 15, kMid = (128 << 16) + kHalf;
    static const std::array<int, 256> kUnmultiply = [] {
        std::array<int, 256> t{};
        for (int a = 1; a < 256; ++a) t[static_cast<size_t>(a)] = (255 * 65536 + a / 2) / a;
        return t;
    }();

    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    uint8_t *y = out, *u = y + n, *v = u + n, *alpha = v + n;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t p = px[i];
        const int a = static_cast<int>(p >> 24);
        int r = p >> 16 & 255, g = p >> 8 & 255, b = p & 255;
        if (flat) {
            r += 255 - a, g += 255 - a, b += 255 - a;
        } else {
            alpha[i] = static_cast<uint8_t>(a);
            if (a != 255) {
                const int k = kUnmultiply[static_cast<size_t>(a)];
                r = (r * k + kHalf) >> 16, g = (g * k + kHalf) >> 16, b = (b * k + kHalf) >> 16;
            }
        }
        r = std::min(r, 255), g = std::min(g, 255), b = std::min(b, 255);
        y[i] = static_cast<uint8_t>((yr * r + yg * g + yb * b + kHalf) >> 16);
        u[i] = static_cast<uint8_t>(std::min((ur * r + ug * g + ub * b + kMid) >> 16, 255));
        v[i] = static_cast<uint8_t>(std::min((vr * r + vg * g + vb * b + kMid) >> 16, 255));
    }
}

}  // namespace anim
