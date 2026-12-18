#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>

#include "cast/CastServer.h"

#include "MpvApi.h"
#include "Player.h"
#include "Util.h"
#include "audio/PcmPipe.h"
#include "core/Json.h"
#include "core/Log.h"
#include "library/MediaTypes.h"
#include "library/TagReader.h"

#include <algorithm>

namespace cast {

namespace {

bool SendAll(SOCKET s, const char* data, size_t n) {
    while (n > 0) {
        const int sent = send(s, data, static_cast<int>(std::min<size_t>(n, 1u << 20)), 0);
        if (sent <= 0) return false;
        data += sent;
        n -= static_cast<size_t>(sent);
    }
    return true;
}

bool SendHead(SOCKET s, const std::string& status, const Offer& o, const std::string& more) {
    const std::string head = "HTTP/1.1 " + status + "\r\nContent-Type: " + o.mime + "\r\n" + more +
                             "Connection: close\r\nAccess-Control-Allow-Origin: *\r\ntransferMode.dlna.org: " +
                                 (o.cover ? "Interactive" : "Streaming") +
                             "\r\ncontentFeatures.dlna.org: " + DlnaFeatures(o.convert) + "\r\n\r\n";
    return SendAll(s, head.data(), head.size());
}

std::string RandomKey() {
    uint8_t b[16];
    BCryptGenRandom(nullptr, b, sizeof(b), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    std::string key;
    for (uint8_t v : b) key += "0123456789abcdef"[v >> 4], key += "0123456789abcdef"[v & 15];
    return key;
}

struct Encoder {
    const char* name;
    const char* options;
};
// The graphics card's own, then the processor. One that isn't there fails within a tenth of a second.
constexpr Encoder kEncoders[] = {{"h264_nvenc", "preset=p4,rc=vbr,b=10M,maxrate=14M,bufsize=20M,bf=0,rc-lookahead=0,surfaces=8"},
                                 {"h264_amf", "rc=vbr_peak,b=10M,maxrate=14M,bufsize=20M"},
                                 {"h264_qsv", "b=10M,maxrate=14M,bufsize=20M"},
                                 {"libx264", "preset=veryfast,crf=20,maxrate=12M,bufsize=24M"}};
std::atomic<size_t> g_encoder{0};  // the first one that works on this PC

// Full HD, 8 bits, even sides. HDR is brought down to what any TV shows: on the graphics card, or (without
// Vulkan) on the processor, after the picture got small.
constexpr char kPlain[] = "lavfi=[scale=w='min(1920,iw)':h=-2:flags=bicubic,scale=h='min(1080,ih)':w=-2,format=yuv420p]";
constexpr char kToneGpu[] = "lavfi=[libplacebo=w='min(1920,iw)':h=-2:colorspace=bt709:color_primaries=bt709:color_trc=bt709:range=tv:format=yuv420p]";
constexpr char kToneCpu[] = "lavfi=[scale=w='min(1920,iw)':h=-2:flags=bilinear,format=yuv420p10le,zscale=t=linear:npl=203,format=gbrpf32le,tonemap=mobius,"
                            "zscale=p=bt709:t=bt709:m=bt709:r=tv,format=yuv420p]";

}  // namespace

Server::Server(const MpvApi& api, const std::string& address) : api_(api), address_(address), listen_(INVALID_SOCKET) {
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in own{};
    own.sin_family = AF_INET;
    int n = sizeof(own);
    if (s == INVALID_SOCKET || InetPtonA(AF_INET, address.c_str(), &own.sin_addr) != 1 ||
        bind(s, reinterpret_cast<sockaddr*>(&own), sizeof(own)) != 0 ||
        listen(s, 8) != 0 || getsockname(s, reinterpret_cast<sockaddr*>(&own), &n) != 0) {
        if (s != INVALID_SOCKET) closesocket(s);
        return;
    }
    listen_ = s;
    port_ = ntohs(own.sin_port);
    thread_ = std::thread([this] { Accept(); });
}

Server::~Server() {
    stop_ = true;
    if (listen_ != INVALID_SOCKET) closesocket(listen_);
    if (thread_.joinable()) thread_.join();
    {
        std::lock_guard lock(mutex_);
        for (Client& c : clients_)
            if (!c.done) shutdown(c.socket, SD_BOTH);  // ends a send that waits for a paused TV
    }
    for (Client& c : clients_) c.thread.join();
}

std::string Server::Put(Offer offer) {
    const std::string key = RandomKey();
    // TVs look at the end of the address to tell what it is.
    static constexpr std::pair<const char*, const char*> kNames[] = {
        {"video/x-matroska", "video.mkv"}, {"video/mpeg", "video.ts"},      {"video/mp2t", "video.ts"},
        {"video/webm", "video.webm"},      {"video/x-msvideo", "video.avi"}, {"audio/mpeg", "audio.mp3"},
        {"audio/flac", "audio.flac"},      {"audio/mp4", "audio.m4a"},       {"audio/wav", "audio.wav"},
        {"image/jpeg", "cover.jpg"}};
    const char* name = offer.video ? "video.mp4" : "audio";
    for (const auto& [mime, as] : kNames)
        if (offer.mime == mime) name = as;
    std::lock_guard lock(mutex_);
    offers_.emplace_back(key, std::make_shared<const Offer>(std::move(offer)));
    if (offers_.size() > 3) offers_.erase(offers_.begin());
    return "http://" + address_ + ":" + std::to_string(port_) + "/" + key + "/" + name;
}

void Server::Accept() {
    while (!stop_) {
        const SOCKET s = accept(listen_, nullptr, nullptr);
        if (s == INVALID_SOCKET) {
            if (stop_) return;
            Sleep(50);
            continue;
        }
        const DWORD yes = 1, buffer = 1u << 20;
        setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&yes), sizeof(yes));  // a TV that lost its power
        setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buffer), sizeof(buffer));
        std::lock_guard lock(mutex_);
        for (auto it = clients_.begin(); it != clients_.end();) {
            if (it->done) {
                it->thread.join();
                it = clients_.erase(it);
            } else {
                ++it;
            }
        }
        if (clients_.size() >= 12) {
            closesocket(s);
            continue;
        }
        Client& c = clients_.emplace_back();
        c.socket = s;
        c.thread = std::thread([this, &c] {
            Serve(c.socket);
            std::lock_guard inner(mutex_);  // the destructor must not shut down a number that is somebody else's by now
            closesocket(c.socket);
            c.done = true;
        });
    }
}

void Server::Serve(uintptr_t s) {
    const DWORD patience = 10000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&patience), sizeof(patience));
    std::string request;
    char buf[4096];
    while (request.find("\r\n\r\n") == std::string::npos) {
        const int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0 || request.size() > 16384) return;
        request.append(buf, static_cast<size_t>(n));
    }
    const size_t a = request.find(' '), b = request.find(' ', a + 1);
    if (a == std::string::npos || b == std::string::npos) return;
    const std::string method = request.substr(0, a), path = request.substr(a + 1, b - a - 1);
    std::string range;
    for (size_t at = request.find("\r\n"); at + 2 < request.size(); at = request.find("\r\n", at + 2))
        if (_strnicmp(request.c_str() + at + 2, "range:", 6) == 0) {
            const size_t from = request.find_first_not_of(" \t", at + 8);
            range = request.substr(from, request.find("\r\n", from) - from);
        }
    std::shared_ptr<const Offer> offer;
    {
        std::lock_guard lock(mutex_);
        for (const auto& [key, o] : offers_)
            if (path.compare(0, key.size() + 2, "/" + key + "/") == 0) offer = o;
    }
    const bool head = method == "HEAD";
    if (!offer || (!head && method != "GET")) {
        constexpr char kNo[] = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        SendAll(s, kNo, sizeof(kNo) - 1);
        return;
    }
    if (!offer->cover) reached_ = true;
    offer->convert ? SendConverted(s, *offer, head) : SendFile(s, *offer, head, range);
    shutdown(s, SD_SEND);
}

void Server::SendFile(uintptr_t s, const Offer& offer, bool head, const std::string& range) {
    Offer o = offer;
    HANDLE f = INVALID_HANDLE_VALUE;
    library::TagInfo tags;
    if (o.cover) {
        library::TagOptions want;
        want.cover = true;
        if (library::ReadTagsFromFile(o.file, &tags, want) && !tags.coverMime.empty()) o.mime = tags.coverMime;
    }
    uint64_t size = tags.cover.size();
    if (!o.cover) {
        f = CreateFileW(library::LongPath(o.file).c_str(), GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                        FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        LARGE_INTEGER n{};
        if (f != INVALID_HANDLE_VALUE) GetFileSizeEx(f, &n);
        size = static_cast<uint64_t>(n.QuadPart);
    }
    uint64_t first = 0, last = size ? size - 1 : 0;
    const bool part = ReadRange(range, size, &first, &last);
    const uint64_t length = size ? last - first + 1 : 0;
    const std::string more = "Accept-Ranges: bytes\r\nContent-Length: " + std::to_string(length) + "\r\n" +
                             (part ? "Content-Range: bytes " + std::to_string(first) + "-" + std::to_string(last) +
                              "/" + std::to_string(size) + "\r\n" : "");
    if (SendHead(s, size == 0 ? "404 Not Found" : part ? "206 Partial Content" : "200 OK", o, more) && !head) {
        if (o.cover) {
            SendAll(s, reinterpret_cast<const char*>(tags.cover.data()) + first, static_cast<size_t>(length));
        } else if (f != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER at;
            at.QuadPart = static_cast<LONGLONG>(first);
            SetFilePointerEx(f, at, nullptr, FILE_BEGIN);
            std::vector<char> chunk(1u << 18);
            for (uint64_t left = length; left > 0 && !stop_;) {
                DWORD got = 0;
                if (!ReadFile(f, chunk.data(), static_cast<DWORD>(std::min<uint64_t>(left, chunk.size())), &got,
                              nullptr) || got == 0) break;
                if (!SendAll(s, chunk.data(), got)) break;
                left -= got;
            }
        }
    }
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}

void Server::SendConverted(uintptr_t s, const Offer& o, bool head) {
    if (head) {
        SendHead(s, "200 OK", o, "");
        return;
    }
    const int mine = ++turn_;  // the one that runs sees it and ends
    std::lock_guard one(convert_);
    if (!o.video) {
        Convert(s, o, nullptr, nullptr, {}, turn_, mine);
        return;
    }
    for (const char* filter : {o.hdr ? kToneGpu : kPlain, o.hdr ? kToneCpu : nullptr}) {
        if (!filter) break;
        for (size_t i = g_encoder; i < std::size(kEncoders); ++i) {
            if (stop_ || turn_ != mine) return;
            if (Convert(s, o, kEncoders[i].name, kEncoders[i].options, filter, turn_, mine)) {
                g_encoder = i;
                return;
            }
        }
    }
    Log("cast: no way to convert this file");
    SendHead(s, "500 Internal Server Error", o, "Content-Length: 0\r\n");
}

// False when not a byte came out: another encoder may do it.
bool Server::Convert(uintptr_t s, const Offer& o, const char* encoder, const char* encoderOptions,
                     const std::string& filter, const std::atomic<int>& turn, int mine) {
    std::atomic<bool> started{false}, closed{false};
    audio::PcmPipe pipe([&](const uint8_t* data, size_t size) {
        if (closed) return;
        if (!started.exchange(true) && !SendHead(s, "200 OK", o, "")) closed = true;
        if (!closed && !SendAll(s, reinterpret_cast<const char*>(data), size)) closed = true;
    });
    mpv_handle* h = pipe.Ok() ? api_.mpv_create() : nullptr;
    if (!h) return false;
    SetQuietMpvOptions(api_, h);
    auto opt = [&](const char* name, const std::string& value) {
        if (api_.mpv_set_option_string(h, name, value.c_str()) < 0) Log(std::string("cast: mpv refused ") + name);
    };
    opt("o", WideToUtf8(pipe.Path()));
    opt("idle", "no");
    opt("sid", "no");
    opt("demuxer-max-bytes", "32MiB");
    opt("demuxer-max-back-bytes", "0");
    if (o.file.find(L"://") != std::wstring::npos) opt("cache", "yes");
    if (o.video) {
        const bool matroska = o.mime.find("matroska") != std::string::npos;
        opt("of", matroska ? "matroska" : "mpegts");
        if (matroska) opt("ofopts", "live=1");
        opt("ovc", encoder);
        opt("ovcopts", encoderOptions);
        opt("oac", matroska ? "aac" : "ac3");  // the sound every Chromecast and every TV with a tuner knows
        opt("oacopts", matroska ? "b=192k" : "b=384k");
        opt("audio-channels", matroska ? "stereo" : "5.1,stereo");
        opt("vf", filter);
        opt("hwdec", "auto-copy");
        opt("vd-lavc-threads", "4");  // each thread holds a frame of its own
        opt("deinterlace", "auto");
    } else {
        opt("vid", "no");
        opt("of", "mp3");
        opt("oac", "libmp3lame");
        opt("oacopts", "b=256k");
        opt("audio-channels", "stereo");
    }
    if (o.start > 0) opt("start", json::FormatNumber(o.start));
    for (const auto& [name, value] : o.options) opt(name.c_str(), value);
    bool ok = api_.mpv_initialize(h) >= 0;
    for (const auto& [list, file] : o.tracks) {  // a command: as an option the path would need escapes
        const char* add[] = {"change-list", list.c_str(), "append", file.c_str(), nullptr};
        ok = ok && api_.mpv_command(h, add) >= 0;
    }
    if (ok) {
        const std::string file = WideToUtf8(library::LongPath(o.file));
        const char* load[] = {"loadfile", file.c_str(), "replace", nullptr};
        ok = api_.mpv_command(h, load) >= 0;
    }
    while (ok && !closed && !stop_ && turn == mine) {
        const mpv_event* ev = api_.mpv_wait_event(h, 0.2);
        if (ev->event_id == MPV_EVENT_END_FILE || ev->event_id == MPV_EVENT_SHUTDOWN) break;
    }
    if (stop_ || turn != mine) shutdown(s, SD_BOTH);  // the pipe's thread may wait in a send
    api_.mpv_terminate_destroy(h);
    pipe.Finish();
    return started;
}

}  // namespace cast
