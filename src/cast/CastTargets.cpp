#define SECURITY_WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <security.h>
#include <schannel.h>

#include "cast/CastTargets.h"

#include "cast/CastDevices.h"
#include "core/Json.h"
#include "core/Log.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace cast {

namespace {

using State = Status::State;

// --- DLNA ------------------------------------------------------------------------------------------------

class Dlna final : public Target {
public:
    explicit Dlna(const Device& d) : d_(d) {}

    bool Connect() override {
        ReadVolume();
        return Call("GetTransportInfo", {}).has_value();
    }

    bool Load(const Media& m) override {
        media_ = m;
        played_ = false;
        last_ = m.start;
        Call("Stop", {});  // some TVs refuse a new address while the old one plays
        if (!Call("SetAVTransportURI", {{"CurrentURI", json::ToWide(m.url)}, {"CurrentURIMetaData", DidlOf(m)}})) {
            // A few renderers choke on the description but play the bare address.
            if (!Call("SetAVTransportURI", {{"CurrentURI", json::ToWide(m.url)},
                                            {"CurrentURIMetaData", L""}})) return false;
        }
        if (!Call("Play", {{"Speed", L"1"}})) return false;
        start_ = m.converted ? 0 : m.start;  // sought to once it plays: before that most TVs refuse
        return true;
    }

    void Pause(bool paused) override { paused ? Call("Pause", {}) : Call("Play", {{"Speed", L"1"}}); }

    void Seek(double seconds) override {
        start_ = 0;
        last_ = seconds;
        Call("Seek", {{"Unit", L"REL_TIME"}, {"Target", DlnaTime(seconds)}});
    }

    void Volume(double level) override {
        volume_ = level;
        if (!d_.rendering.empty())
            Call("SetVolume", {{"Channel", L"Master"}, {"DesiredVolume", std::to_wstring(std::lround(std::clamp(level, 0.0, 1.0) * 100))}}, true);
    }

    void Stop() override { Call("Stop", {}); }

    Status Poll() override {
        Status s;
        s.volume = volume_;
        const auto info = Call("GetTransportInfo", {});
        if (!info) {
            s.state = ++misses_ >= 4 ? State::Lost : State::Loading;
            s.position = last_;
            return s;
        }
        misses_ = 0;
        const auto at = info->find("CurrentTransportState");
        const std::wstring state = at == info->end() ? std::wstring() : at->second;
        if (state == L"PLAYING" || state == L"PAUSED_PLAYBACK") {
            s.state = state == L"PLAYING" ? State::Playing : State::Paused;
            if (start_ > 1 && s.state == State::Playing) Seek(std::exchange(start_, 0.0));
            if (const auto pos = Call("GetPositionInfo", {}))
                if (const auto t = pos->find("RelTime"); t != pos->end())
                    if (const double v = ReadDlnaTime(t->second); v >= 0 && (v > 0 || last_ < 3)) last_ = v;  // 0:00:00 while it seeks
            played_ = true;
        } else if (state == L"TRANSITIONING" || !played_) {
            s.state = State::Loading;
            const auto why = info->find("CurrentTransportStatus");
            if (why != info->end() && why->second == L"ERROR_OCCURRED") s.state = State::Failed;
        } else {
            // It says no more than "stopped": at the end, or somebody used the TV's own remote.
            s.state = media_.duration > 0 && last_ < media_.duration - std::max(15.0, media_.duration * 0.02) &&
                !media_.converted ? State::Idle : State::Ended;
        }
        s.position = last_;
        return s;
    }

private:
    std::optional<SoapValues> Call(const char* action, const std::vector<std::pair<const char*, std::wstring>>& args,
                                   bool rendering = false) {
        const char* service = rendering ? "RenderingControl" : "AVTransport";
        const LanAnswer a = LanRequest(rendering ? d_.rendering : d_.transport, "POST",
                                       std::string("Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPACTION: \"urn:schemas-upnp-org:service:") + service + ":1#" + action + "\"",
                                       SoapCall(service, action, args));
        if (a.status >= 200 && a.status < 300) return ReadSoap(a.body);
        if (std::string_view(action) != "Stop") Log("cast: " + std::string(action) + " -> " + std::to_string(a.status));
        return std::nullopt;
    }

    void ReadVolume() {
        if (d_.rendering.empty()) return;
        if (const auto v = Call("GetVolume", {{"Channel", L"Master"}}, true))
            if (const auto at = v->find("CurrentVolume"); at != v->end()) volume_ = _wtoi(at->second.c_str()) / 100.0;
    }

    Device d_;
    Media media_;
    double start_ = 0, last_ = 0, volume_ = -1;
    int misses_ = 0;
    bool played_ = false;
};

// --- TLS -------------------------------------------------------------------------------------------------

// A client's TLS connection on Windows' own Schannel. Chromecasts show certificates they signed themselves, so
// the other side is not checked: what goes over it is an address on this network and "pause".
class Tls {
public:
    ~Tls() {
        if (context_) DeleteSecurityContext(&ctx_);
        if (credentials_) FreeCredentialsHandle(&cred_);
        if (s_ != INVALID_SOCKET) closesocket(s_);
    }

    bool Connect(const std::string& host, int port) {
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(static_cast<u_short>(port));
        s_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s_ == INVALID_SOCKET || InetPtonA(AF_INET, host.c_str(), &to.sin_addr) != 1) return false;
        u_long async = 1;
        ioctlsocket(s_, FIONBIO, &async);
        connect(s_, reinterpret_cast<sockaddr*>(&to), sizeof(to));
        fd_set set;
        FD_ZERO(&set);
        FD_SET(s_, &set);
        timeval wait{4, 0};
        if (select(0, nullptr, &set, nullptr, &wait) != 1) return false;
        async = 0;
        ioctlsocket(s_, FIONBIO, &async);
        const DWORD timeout = 5000, yes = 1;
        setsockopt(s_, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        setsockopt(s_, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&yes), sizeof(yes));
        return Handshake();
    }

    bool Write(std::string_view data) {
        while (!data.empty()) {
            const size_t n = std::min<size_t>(data.size(), sizes_.cbMaximumMessage);
            std::string out(sizes_.cbHeader + n + sizes_.cbTrailer, '\0');
            memcpy(out.data() + sizes_.cbHeader, data.data(), n);
            SecBuffer b[4] = {{sizes_.cbHeader, SECBUFFER_STREAM_HEADER, out.data()},
                              {static_cast<ULONG>(n), SECBUFFER_DATA, out.data() + sizes_.cbHeader},
                              {sizes_.cbTrailer, SECBUFFER_STREAM_TRAILER, out.data() + sizes_.cbHeader + n},
                              {0, SECBUFFER_EMPTY, nullptr}};
            SecBufferDesc d{SECBUFFER_VERSION, 4, b};
            if (EncryptMessage(&ctx_, 0, &d, 0) != SEC_E_OK || !SendAll({out.data(), b[0].cbBuffer + b[1].cbBuffer +
                                                                         b[2].cbBuffer})) return false;
            data.remove_prefix(n);
        }
        return true;
    }

    // Adds what came to `out`. 1: something, 0: nothing within `ms`, -1: closed.
    int Read(std::string* out, int ms) {
        for (;;) {
            if (!in_.empty()) {
                SecBuffer b[4] = {{static_cast<ULONG>(in_.size()), SECBUFFER_DATA, in_.data()}, {}, {}, {}};
                SecBufferDesc d{SECBUFFER_VERSION, 4, b};
                const SECURITY_STATUS r = DecryptMessage(&ctx_, &d, 0, nullptr);
                if (r == SEC_E_OK) {
                    std::string rest;
                    for (const SecBuffer& x : b) {
                        if (x.BufferType == SECBUFFER_DATA) out->append(static_cast<const char*>(x.pvBuffer),
                                                                        x.cbBuffer);
                        if (x.BufferType == SECBUFFER_EXTRA) rest.assign(static_cast<const char*>(x.pvBuffer),
                                                                         x.cbBuffer);
                    }
                    in_ = std::move(rest);
                    return 1;
                }
                if (r != SEC_E_INCOMPLETE_MESSAGE) return -1;
            }
            if (const int r = Receive(ms); r <= 0) return r;
        }
    }

private:
    bool SendAll(std::string_view d) {
        while (!d.empty()) {
            const int n = send(s_, d.data(), static_cast<int>(d.size()), 0);
            if (n <= 0) return false;
            d.remove_prefix(static_cast<size_t>(n));
        }
        return true;
    }

    int Receive(int ms) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(s_, &set);
        timeval wait{ms / 1000, ms % 1000 * 1000};
        if (select(0, &set, nullptr, nullptr, &wait) != 1) return 0;
        char buf[16384];
        const int n = recv(s_, buf, sizeof(buf), 0);
        if (n <= 0) return -1;
        in_.append(buf, static_cast<size_t>(n));
        return 1;
    }

    bool Handshake() {
        SCHANNEL_CRED c{};
        c.dwVersion = SCHANNEL_CRED_VERSION;
        c.grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT;
        c.dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS;
        wchar_t package[] = UNISP_NAME_W;
        if (AcquireCredentialsHandleW(nullptr, package, SECPKG_CRED_OUTBOUND, nullptr, &c, nullptr, nullptr, &cred_,
                                      nullptr) != SEC_E_OK) return false;
        credentials_ = true;
        constexpr DWORD kWant = ISC_REQ_CONFIDENTIALITY | ISC_REQ_REPLAY_DETECT | ISC_REQ_SEQUENCE_DETECT | ISC_REQ_STREAM | ISC_REQ_ALLOCATE_MEMORY |
                                ISC_REQ_MANUAL_CRED_VALIDATION;
        for (int round = 0; round < 40; ++round) {
            SecBuffer in[2] = {{static_cast<ULONG>(in_.size()), SECBUFFER_TOKEN, in_.data()}, {}};
            SecBuffer out{0, SECBUFFER_TOKEN, nullptr};
            SecBufferDesc inDesc{SECBUFFER_VERSION, 2, in}, outDesc{SECBUFFER_VERSION, 1, &out};
            DWORD got = 0;
            const SECURITY_STATUS r = InitializeSecurityContextW(&cred_, context_ ? &ctx_ : nullptr, nullptr, kWant, 0,
                                                                 0, context_ ? &inDesc : nullptr, 0,
                                                                 &ctx_, &outDesc, &got, nullptr);
            if (r != SEC_E_INCOMPLETE_MESSAGE && !FAILED(r)) context_ = true;
            if (out.pvBuffer) {
                const bool sent = SendAll({static_cast<const char*>(out.pvBuffer), out.cbBuffer});
                FreeContextBuffer(out.pvBuffer);
                if (!sent) return false;
            }
            const size_t rest = in[1].BufferType == SECBUFFER_EXTRA ? in[1].cbBuffer : 0;  // not read yet
            if (r != SEC_E_INCOMPLETE_MESSAGE) in_.erase(0, in_.size() - rest);
            if (r == SEC_E_OK) return QueryContextAttributesW(&ctx_, SECPKG_ATTR_STREAM_SIZES, &sizes_) == SEC_E_OK;
            if (r != SEC_I_CONTINUE_NEEDED && r != SEC_E_INCOMPLETE_MESSAGE) return false;
            if ((in_.empty() || r == SEC_E_INCOMPLETE_MESSAGE) && Receive(5000) != 1) return false;
        }
        return false;
    }

    SOCKET s_ = INVALID_SOCKET;
    CredHandle cred_{};
    CtxtHandle ctx_{};
    SecPkgContext_StreamSizes sizes_{};
    bool credentials_ = false, context_ = false;
    std::string in_;  // received, not yet decrypted
};

// --- Chromecast ------------------------------------------------------------------------------------------

constexpr char kConnection[] = "urn:x-cast:com.google.cast.tp.connection";
constexpr char kHeartbeat[] = "urn:x-cast:com.google.cast.tp.heartbeat";
constexpr char kReceiver[] = "urn:x-cast:com.google.cast.receiver";
constexpr char kMedia[] = "urn:x-cast:com.google.cast.media";

class Chromecast final : public Target {
public:
    explicit Chromecast(const Device& d) : d_(d) {}

    bool Connect() override {
        if (!tls_.Connect(d_.host, d_.port)) return false;
        Send("receiver-0", kConnection, R"({"type":"CONNECT"})");
        // Google's own player for plain addresses ("Default Media Receiver").
        const int id = ++request_;
        Send("receiver-0", kReceiver, R"({"type":"LAUNCH","appId":"CC1AD845","requestId":)" + std::to_string(id) + "}");
        const ULONGLONG until = GetTickCount64() + 15000;
        while (transport_.empty() && !lost_ && GetTickCount64() < until) Pump(500);
        if (transport_.empty()) return false;
        Send(transport_, kConnection, R"({"type":"CONNECT"})");
        return true;
    }

    bool Load(const Media& m) override {
        item_ = 0;
        status_ = {};
        status_.position = m.start;
        status_.state = State::Loading;
        Send(transport_, kMedia, LoadRequest(m, app_, loading_ = ++request_));
        return !lost_;
    }

    void Pause(bool paused) override { Item(paused ? "PAUSE" : "PLAY", {}); }
    void Seek(double seconds) override {
        status_.position = seconds;
        Item("SEEK", ",\"currentTime\":" + json::FormatNumber(seconds));
    }
    void Volume(double level) override {
        volume_ = level;
        Send("receiver-0", kReceiver, R"({"type":"SET_VOLUME","requestId":)" + std::to_string(++request_) + ",\"volume\":{\"level\":" + json::FormatNumber(std::clamp(level, 0.0, 1.0)) + "}}");
    }
    void Stop() override {
        if (app_.empty()) return;
        Send("receiver-0", kReceiver, R"({"type":"STOP","requestId":)" + std::to_string(++request_) + ",\"sessionId\":" + json::Serialize(json::Value(app_)) + "}");
        Pump(300);
    }

    Status Poll() override {
        if (item_) Item("GET_STATUS", {});
        Pump(item_ ? 800 : 100, item_ ? request_ : 0);
        Status s = status_;
        s.volume = volume_;
        if (lost_) s.state = State::Lost;
        return s;
    }

private:
    void Send(const std::string& to, const char* space, std::string payload) {
        if (!tls_.Write(PackMessage({"sender-moonbow", to, space, std::move(payload)}))) lost_ = true;
    }
    void Item(const char* type, const std::string& more) {
        if (item_)
            Send(transport_, kMedia, std::string("{\"type\":\"") + type + "\",\"requestId\":" +
                 std::to_string(++request_) + ",\"mediaSessionId\":" + std::to_string(item_) + more + "}");
    }

    // Takes what the device sent; waits up to `ms` for the first of it, or for the answer to a request.
    void Pump(int ms, int request = 0) {
        const ULONGLONG until = GetTickCount64() + static_cast<ULONGLONG>(ms);
        for (bool wait = true;; wait = answered_ < request) {
            const ULONGLONG now = GetTickCount64();
            const int r = tls_.Read(&in_, wait && now < until ? static_cast<int>(until - now) : 0);
            if (r < 0) lost_ = true;
            if (r <= 0) return;
            while (in_.size() >= 4) {
                size_t n = 0;
                for (int i = 0; i < 4; ++i) n = n << 8 | static_cast<uint8_t>(in_[static_cast<size_t>(i)]);
                if (n > (1u << 20)) {
                    lost_ = true;
                    return;
                }
                if (in_.size() < 4 + n) break;
                CastMessage m;
                if (UnpackMessage(std::string_view(in_).substr(4, n), &m)) Take(m);
                in_.erase(0, 4 + n);
            }
        }
    }

    void Take(const CastMessage& m) {
        const auto v = json::Parse(m.payload);
        if (!v) return;
        const std::string type = v->GetString("type");
        if (m.space == kMedia) answered_ = std::max(answered_, static_cast<int>(v->GetInt("requestId")));
        if (m.space == kHeartbeat && type == "PING") {
            Send(m.source, kHeartbeat, R"({"type":"PONG"})");
        } else if (m.space == kConnection && type == "CLOSE") {
            if (m.source == transport_) lost_ = true;  // its player was closed: another phone took the TV
        } else if (m.space == kReceiver && type == "RECEIVER_STATUS") {
            const json::Value* s = v->Find("status");
            if (!s) return;
            if (const json::Value* vol = s->Find("volume")) volume_ = vol->GetNumber("level", volume_);
            const json::Value* apps = s->Find("applications");
            if (transport_.empty() && apps)
                for (const json::Value& a : apps->AsArray())
                    if (a.GetString("appId") == "CC1AD845") {
                        transport_ = a.GetString("transportId");
                        app_ = a.GetString("sessionId");
                    }
        } else if (m.space == kMedia && type == "MEDIA_STATUS") {
            // Before the new item has a number, only its own answer counts, not the farewell of the old one.
            if (!item_ && v->GetInt("requestId") != loading_ && v->GetInt("requestId") != 0) return;
            Status s = status_;
            int64_t item = item_;
            if (!ReadMediaStatus(m.payload, &s, &item)) return;
            if (!item_ && s.state == State::Idle) return;
            if (item_ && item != item_) return;
            item_ = item;
            status_ = s;
        } else if (m.space == kMedia && (type == "LOAD_FAILED" || type == "LOAD_CANCELLED")) {
            if (v->GetInt("requestId") == loading_) status_.state = State::Failed;
        }
    }

    Device d_;
    Tls tls_;
    std::string in_, transport_, app_;
    Status status_;
    double volume_ = -1;
    int64_t item_ = 0;  // the mediaSessionId of what plays
    int request_ = 0, loading_ = 0, answered_ = 0;
    bool lost_ = false;
};

}  // namespace

std::unique_ptr<Target> MakeTarget(const Device& d) {
    if (d.kind == Device::Kind::Chromecast) return std::make_unique<Chromecast>(d);
    return std::make_unique<Dlna>(d);
}

// --- Session ---------------------------------------------------------------------------------------------

Session::Session(const Device& d, std::function<void(const Status&, int)> status)
    : device_(d), status_(std::move(status)) {
    thread_ = std::thread([this] { Run(); });
}

Session::~Session() {
    Wish([this] { quit_ = true; });
    if (thread_.joinable()) thread_.join();
}

void Session::Wish(const std::function<void()>& set) {
    {
        std::lock_guard lock(mutex_);
        set();
    }
    wake_.notify_one();
}

int Session::Load(Media m) {
    int id = 0;
    Wish([&] {
        load_ = std::move(m);
        seek_.reset();  // of the item before
        id = ++loads_;
    });
    return id;
}
void Session::Pause(bool paused) { Wish([=, this] { pause_ = paused; }); }
void Session::Seek(double seconds) { Wish([=, this] { seek_ = seconds; }); }
void Session::Volume(double level) { Wish([=, this] { volume_ = level; }); }

void Session::Run() {
    const Sockets winsock;
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    const std::unique_ptr<Target> tv = MakeTarget(device_);
    Status s;
    int load = 0;
    s = tv->Connect() ? tv->Poll() : Status{State::Lost};
    status_(s, load);  // at once: the first file waits for it
    while (s.state != State::Lost) {
        std::optional<Media> media;
        std::optional<bool> pause;
        std::optional<double> seek, volume;
        {
            std::unique_lock lock(mutex_);
            wake_.wait_for(lock, std::chrono::milliseconds(s.state == State::Loading ? 300 : 1000),
                           [this] { return quit_ || load_ || pause_ || seek_ || volume_; });
            if (quit_) break;
            media = std::exchange(load_, std::nullopt);
            pause = std::exchange(pause_, std::nullopt);
            seek = std::exchange(seek_, std::nullopt);
            volume = std::exchange(volume_, std::nullopt);
            if (media) load = loads_;
        }
        if (media && !tv->Load(*media)) {
            s = {};
            s.state = State::Failed;
            status_(s, load);
            continue;
        }
        if (volume) tv->Volume(*volume);
        if (seek) tv->Seek(*seek);
        if (pause && !(media && !*pause)) tv->Pause(*pause);  // a new item plays by itself
        s = tv->Poll();
        status_(s, load);
    }
    tv->Stop();
    SetThreadExecutionState(ES_CONTINUOUS);
}

}  // namespace cast
