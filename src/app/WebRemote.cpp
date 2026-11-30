#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <bcrypt.h>

#include "app/WebRemote.h"

#include "Util.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "core/Json.h"
#include "net/QrCode.h"
#include "ui/Controls.h"
#include "ui/Host.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <random>
#include <vector>

namespace app {

namespace {

std::string GeneratePin() {
    uint32_t v = 0;
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&v), sizeof(v), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        std::random_device rd;
        v = rd();
    }
    char buf[16];
    snprintf(buf, sizeof(buf), "%06u", v % 1000000u);
    return buf;
}

bool ConstantTimeEquals(std::string_view a, std::string_view b) {
    if (a.empty() || a.size() != b.size()) return false;
    volatile unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

std::string DetectLanIpv4() {
    ULONG sz = 16384;
    std::vector<BYTE> buf(sz);
    auto* addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    ULONG rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                    nullptr, addrs, &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(sz);
        addrs = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                  nullptr, addrs, &sz);
    }
    if (rc != NO_ERROR) return "127.0.0.1";

    std::string fallback;
    for (IP_ADAPTER_ADDRESSES* a = addrs; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* sin = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            const uint32_t ipHost = ntohl(sin->sin_addr.s_addr);
            const unsigned o1 = (ipHost >> 24) & 0xFF;
            const unsigned o2 = (ipHost >> 16) & 0xFF;
            if (o1 == 127 || (o1 == 169 && o2 == 254)) continue;
            char text[INET_ADDRSTRLEN] = {};
            if (!InetNtopA(AF_INET, &sin->sin_addr, text, sizeof(text))) continue;
            const bool priv = (o1 == 192 && o2 == 168) || (o1 == 10) || (o1 == 172 && o2 >= 16 && o2 <= 31);
            if (priv && (a->IfType == IF_TYPE_ETHERNET_CSMACD || a->IfType == IF_TYPE_IEEE80211)) return text;
            if (fallback.empty()) fallback = text;
        }
    }
    return fallback.empty() ? "127.0.0.1" : fallback;
}

std::string QueryPinParam(std::string_view target) {
    const size_t q = target.find('?');
    if (q == std::string_view::npos) return {};
    std::string_view qs = target.substr(q + 1);
    while (!qs.empty()) {
        const size_t amp = qs.find('&');
        const std::string_view part = amp == std::string_view::npos ? qs : qs.substr(0, amp);
        const size_t eq = part.find('=');
        if (eq != std::string_view::npos && part.substr(0, eq) == "pin") return std::string(part.substr(eq + 1));
        if (amp == std::string_view::npos) break;
        qs.remove_prefix(amp + 1);
    }
    return {};
}

constexpr const char kRemoteHtml[] = R"html(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>Moonbow Remote</title>
<style>
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;background:#111216;color:#f2f3f7;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;min-height:100vh;display:flex;justify-content:center;align-items:center;padding:16px}
.card{width:100%;max-width:420px;background:#1a1c22;border:1px solid #2b2e38;border-radius:20px;padding:22px;box-shadow:0 16px 40px rgba(0,0,0,.45)}
.title{font-size:18px;font-weight:600;margin:0 0 6px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.time{font-size:13px;color:#9ea3b0;margin:0 0 16px;font-variant-numeric:tabular-nums}
input[type=range]{width:100%;accent-color:#f0a347;height:28px;margin:4px 0 14px}
.row{display:flex;gap:10px;margin-bottom:12px}
button{flex:1;background:#262933;color:#f2f3f7;border:1px solid #353947;border-radius:12px;padding:13px 10px;font-size:15px;font-weight:600;cursor:pointer}
button:active{transform:scale(.97);background:#303442}
button.primary{background:#d98a2b;border-color:#d98a2b;color:#111}
.volrow{display:flex;align-items:center;gap:10px;margin-top:4px}
.volrow button{flex:0 0 76px;padding:10px}
.volrow input{margin:0}
.tracks{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-top:14px}
select{width:100%;background:#262933;color:#f2f3f7;border:1px solid #353947;border-radius:10px;padding:9px;font-size:13px}
.pinbox{display:none;flex-direction:column;gap:10px;margin-top:8px}
.pinbox input{width:100%;background:#111216;color:#fff;border:1px solid #3b4050;border-radius:10px;padding:12px;font-size:18px;text-align:center;letter-spacing:4px}
.err{color:#ff7b7b;font-size:13px;min-height:18px}
</style>
</head>
<body>
<div class="card">
  <div id="main">
    <h1 class="title" id="title">Moonbow</h1>
    <div class="time" id="clock">0:00 / 0:00</div>
    <input type="range" id="seek" min="0" max="100" step="1" value="0">
    <div class="row">
      <button onclick="cmd({cmd:'prev'})">&#9198; Prev</button>
      <button class="primary" id="playbtn" onclick="cmd({cmd:'toggle'})">Play / Pause</button>
      <button onclick="cmd({cmd:'next'})">Next &#9197;</button>
    </div>
    <div class="row">
      <button onclick="cmd({cmd:'seek',seconds:-10,relative:true})">-10s</button>
      <button onclick="cmd({cmd:'seek',seconds:10,relative:true})">+10s</button>
      <button onclick="cmd({cmd:'stop'})">Stop</button>
    </div>
    <div class="volrow">
      <button id="mutebtn" onclick="cmd({cmd:'mute'})">Mute</button>
      <input type="range" id="vol" min="0" max="150" step="1" value="100">
    </div>
    <div class="tracks">
      <select id="aid" onchange="cmd({cmd:'aid',value:Number(this.value)})"></select>
      <select id="sid" onchange="cmd({cmd:'sid',value:Number(this.value)})"></select>
    </div>
  </div>
  <div class="pinbox" id="pinbox">
    <h1 class="title">Enter Moonbow PIN</h1>
    <input id="pininput" type="tel" maxlength="6" placeholder="000000">
    <button class="primary" onclick="savePin()">Connect</button>
    <div class="err" id="pinerr"></div>
  </div>
</div>
<script>
let pin = new URLSearchParams(location.search).get('pin') || localStorage.getItem('mb_pin') || '';
if (pin) localStorage.setItem('mb_pin', pin);
let draggingSeek = false, draggingVol = false;
const seekEl = document.getElementById('seek'), volEl = document.getElementById('vol');
seekEl.addEventListener('pointerdown', () => draggingSeek = true);
seekEl.addEventListener('change', () => { draggingSeek = false; cmd({cmd:'seek', seconds:Number(seekEl.value), relative:false}); });
volEl.addEventListener('pointerdown', () => draggingVol = true);
volEl.addEventListener('change', () => { draggingVol = false; cmd({cmd:'volume', value:Number(volEl.value)}); });
function fmt(s){ s = Math.max(0, Math.floor(s||0)); const h=Math.floor(s/3600), m=Math.floor((s%3600)/60), sc=s%60; return (h?h+':':'')+String(m).padStart(h?2:1,'0')+':'+String(sc).padStart(2,'0'); }
function showPin(msg){ document.getElementById('main').style.display='none'; document.getElementById('pinbox').style.display='flex'; document.getElementById('pinerr').textContent=msg||''; }
function savePin(){ pin=document.getElementById('pininput').value.trim(); localStorage.setItem('mb_pin', pin); document.getElementById('pinbox').style.display='none'; document.getElementById('main').style.display='block'; refresh(); }
async function cmd(body){
  const r = await fetch('/api/cmd', {method:'POST', headers:{'Content-Type':'application/json','X-Moonbow-Pin':pin}, body:JSON.stringify(body)});
  if (r.status === 401) { showPin('Invalid PIN'); return; }
  setTimeout(refresh, 120);
}
function fillSel(el, list, offLabel){
  const cur = JSON.stringify(list); if (el.dataset.prev === cur) return; el.dataset.prev = cur;
  el.innerHTML = '';
  if (offLabel) { const o=document.createElement('option'); o.value='0'; o.textContent=offLabel; el.appendChild(o); }
  let sel = '0';
  for (const t of (list||[])) { const o=document.createElement('option'); o.value=String(t.id); o.textContent=t.label; if(t.selected) sel=String(t.id); el.appendChild(o); }
  el.value = sel;
}
async function refresh(){
  if (!pin) { showPin(''); return; }
  try {
    const r = await fetch('/api/state', {headers:{'X-Moonbow-Pin':pin}});
    if (r.status === 401) { showPin('Invalid PIN'); return; }
    const d = await r.json();
    document.getElementById('title').textContent = d.loaded ? (d.title || 'Playing') : 'Moonbow (Idle)';
    document.getElementById('clock').textContent = fmt(d.position) + ' / ' + fmt(d.duration);
    seekEl.max = Math.max(1, Math.floor(d.duration||0));
    if (!draggingSeek) seekEl.value = Math.floor(d.position||0);
    if (!draggingVol) volEl.value = Math.round(d.volume||0);
    document.getElementById('playbtn').textContent = d.paused ? 'Play' : 'Pause';
    document.getElementById('mutebtn').textContent = d.muted ? 'Unmute' : 'Mute';
    fillSel(document.getElementById('aid'), d.audioTracks, null);
    fillSel(document.getElementById('sid'), d.subTracks, 'Subtitles: Off');
  } catch(e){}
}
setInterval(refresh, 1200);
refresh();
</script>
</body>
</html>)html";

void SendResponse(SOCKET sock, int code, const char* status, const char* contentType, std::string_view body) {
    char hdr[256];
    const int n = snprintf(hdr, sizeof(hdr),
                           "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
                           code, status, contentType, body.size());
    if (n > 0) send(sock, hdr, n, 0);
    if (!body.empty()) send(sock, body.data(), static_cast<int>(body.size()), 0);
}

class QrWidget final : public ui::Widget {
public:
    void SetText(std::string text) {
        if (text == text_) return;
        text_ = std::move(text);
        qr_ = net::EncodeQr(text_);
        Invalidate();
    }

    ui::Size MeasureContent(float, float) override { return {220, 220}; }

    void Paint(ui::Painter& p) override {
        const float side = std::min(rect.w, rect.h);
        const ui::Rect plate{rect.x + (rect.w - side) / 2, rect.y + (rect.h - side) / 2, side, side};
        p.Fill(plate, ui::Color{1, 1, 1, 1}, 10);
        if (qr_.Empty()) return;
        const int quiet = 2;
        const int total = qr_.size + quiet * 2;
        const float mod = (side - 16.0f) / static_cast<float>(total);
        const float ox = plate.x + (plate.w - mod * total) / 2;
        const float oy = plate.y + (plate.h - mod * total) / 2;
        const ui::Color ink{0, 0, 0, 1};
        for (int y = 0; y < qr_.size; ++y) {
            for (int x = 0; x < qr_.size; ++x) {
                if (!qr_.At(x, y)) continue;
                p.Fill({ox + (x + quiet) * mod, oy + (y + quiet) * mod, mod + 0.35f, mod + 0.35f}, ink);
            }
        }
    }

private:
    std::string text_;
    net::QrMatrix qr_;
};

}  // namespace

void WebRemote::Start(int port, StateFn getState, CmdFn runCmd) {
    Stop();
    port_.store(std::clamp(port, 1024, 65535), std::memory_order_release);
    getState_ = std::move(getState);
    runCmd_ = std::move(runCmd);
    {
        std::lock_guard lock(pinMu_);
        if (pin_.empty()) pin_ = GeneratePin();
    }
    WSADATA wsa{};
    wsaStarted_ = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    if (!wsaStarted_) return;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        wsaStarted_ = false;
        return;
    }
    BOOL yes = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(static_cast<u_short>(port_.load(std::memory_order_acquire)));
    if (bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0 || listen(s, 8) != 0) {
        closesocket(s);
        WSACleanup();
        wsaStarted_ = false;
        return;
    }

    listenSock_.store(static_cast<uintptr_t>(s), std::memory_order_release);
    running_.store(true, std::memory_order_release);
    worker_ = std::thread([this] { Run(); });
}

void WebRemote::Stop() {
    running_.store(false, std::memory_order_release);
    const uintptr_t raw = listenSock_.exchange(static_cast<uintptr_t>(INVALID_SOCKET), std::memory_order_acq_rel);
    if (raw != static_cast<uintptr_t>(INVALID_SOCKET)) closesocket(static_cast<SOCKET>(raw));
    if (worker_.joinable()) worker_.join();
    if (wsaStarted_) {
        WSACleanup();
        wsaStarted_ = false;
    }
    getState_ = nullptr;
    runCmd_ = nullptr;
}

std::string WebRemote::Pin() const {
    std::lock_guard lock(pinMu_);
    return pin_;
}

std::string WebRemote::RegeneratePin() {
    std::lock_guard lock(pinMu_);
    pin_ = GeneratePin();
    return pin_;
}

std::string WebRemote::Url() const {
    return "http://" + DetectLanIpv4() + ":" + std::to_string(Port()) + "/?pin=" + Pin();
}

void WebRemote::Run() {
    while (running_.load(std::memory_order_acquire)) {
        const uintptr_t raw = listenSock_.load(std::memory_order_acquire);
        if (raw == static_cast<uintptr_t>(INVALID_SOCKET)) break;
        const SOCKET ls = static_cast<SOCKET>(raw);
        sockaddr_in clientAddr{};
        int len = sizeof(clientAddr);
        const SOCKET cs = accept(ls, reinterpret_cast<sockaddr*>(&clientAddr), &len);
        if (cs == INVALID_SOCKET) break;
        if (!running_.load(std::memory_order_acquire)) {
            closesocket(cs);
            break;
        }
        HandleClient(static_cast<uintptr_t>(cs));
        closesocket(cs);
    }
}

void WebRemote::HandleClient(uintptr_t clientSock) {
    const SOCKET s = static_cast<SOCKET>(clientSock);
    const DWORD timeoutMs = 3000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    std::string raw;
    raw.reserve(4096);
    char buf[4096];
    size_t hdrEnd = std::string::npos;
    size_t contentLen = 0;
    while (raw.size() < 16384) {
        const int got = recv(s, buf, sizeof(buf), 0);
        if (got <= 0) break;
        raw.append(buf, static_cast<size_t>(got));
        if (hdrEnd == std::string::npos) {
            hdrEnd = raw.find("\r\n\r\n");
            if (hdrEnd != std::string::npos) {
                std::string lowerHdr = raw.substr(0, hdrEnd);
                std::transform(lowerHdr.begin(), lowerHdr.end(), lowerHdr.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (const size_t cl = lowerHdr.find("content-length:"); cl != std::string::npos)
                    contentLen = std::min<size_t>(8192, static_cast<size_t>(std::atoi(lowerHdr.c_str() + cl + 15)));
            }
        }
        if (hdrEnd != std::string::npos && raw.size() >= hdrEnd + 4 + contentLen) break;
    }
    if (hdrEnd == std::string::npos) return;

    const size_t lineEnd = raw.find("\r\n");
    if (lineEnd == std::string::npos) return;
    const std::string_view reqLine(raw.data(), lineEnd);
    const size_t sp1 = reqLine.find(' ');
    const size_t sp2 = sp1 == std::string_view::npos ? std::string_view::npos : reqLine.find(' ', sp1 + 1);
    if (sp1 == std::string_view::npos || sp2 == std::string_view::npos) {
        SendResponse(s, 400, "Bad Request", "application/json", "{\"ok\":false}");
        return;
    }
    const std::string_view method = reqLine.substr(0, sp1);
    const std::string_view target = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);
    const size_t qm = target.find('?');
    const std::string_view path = qm == std::string_view::npos ? target : target.substr(0, qm);

    if (method == "GET" && path == "/") {
        SendResponse(s, 200, "OK", "text/html; charset=utf-8", kRemoteHtml);
        return;
    }

    // Check PIN on API routes.
    std::string headerPin;
    {
        const std::string_view hdrs(raw.data() + lineEnd + 2, hdrEnd - (lineEnd + 2));
        size_t pos = 0;
        while (pos < hdrs.size()) {
            const size_t nl = hdrs.find("\r\n", pos);
            const std::string_view ln = nl == std::string_view::npos ? hdrs.substr(pos) : hdrs.substr(pos, nl - pos);
            const size_t col = ln.find(':');
            if (col != std::string_view::npos) {
                std::string key(ln.substr(0, col));
                std::transform(key.begin(), key.end(), key.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (key == "x-moonbow-pin") {
                    std::string_view val = ln.substr(col + 1);
                    while (!val.empty() && val.front() == ' ') val.remove_prefix(1);
                    headerPin = std::string(val);
                    break;
                }
            }
            if (nl == std::string_view::npos) break;
            pos = nl + 2;
        }
    }
    const std::string pinAttempt = !headerPin.empty() ? headerPin : QueryPinParam(target);
    if (!ConstantTimeEquals(pinAttempt, Pin())) {
        SendResponse(s, 401, "Unauthorized", "application/json", "{\"ok\":false,\"error\":\"unauthorized\"}");
        return;
    }

    if (method == "GET" && path == "/api/state") {
        const std::string json = getState_ ? getState_() : "{}";
        SendResponse(s, 200, "OK", "application/json; charset=utf-8", json);
        return;
    }
    if (method == "POST" && path == "/api/cmd") {
        const std::string_view body(raw.data() + hdrEnd + 4,
                                    std::min(contentLen, raw.size() - (hdrEnd + 4)));
        const std::optional<net::IpcRequest> req = net::ParseIpcLine(body);
        if (!req) {
            SendResponse(s, 400, "Bad Request", "application/json", "{\"ok\":false,\"error\":\"invalid command\"}");
            return;
        }
        const std::string reply = runCmd_ ? runCmd_(*req) : net::FormatIpcReply(false, {}, "unavailable");
        SendResponse(s, 200, "OK", "application/json; charset=utf-8", reply);
        return;
    }
    SendResponse(s, 404, "Not Found", "application/json", "{\"ok\":false,\"error\":\"not found\"}");
}

void ShowWebRemoteDialog() {
    MainWindow* main = TheApp().main();
    if (!main || ui::Host::Automation()) return;

    if (!TheApp().config().GetBool("network.webRemote")) {
        TheApp().config().SetBool("network.webRemote", true);
    }

    auto dlg = std::make_unique<ui::Dialog>(Tr(L"Mobile remote"), 400);
    ui::Dialog* dlgPtr = dlg.get();
    ui::Widget* body = dlg->Body();
    body->align = ui::Align::Center;
    body->gap = 10;

    auto* qr = body->Add<QrWidget>();
    auto* urlLbl = body->Add<ui::Label>(L"", ui::TextStyle::Mono, ui::Tone::Secondary);
    urlLbl->halign = ui::HAlign::Center;
    auto* pinLbl = body->Add<ui::Label>(L"", ui::TextStyle::Heading, ui::Tone::Primary);
    pinLbl->halign = ui::HAlign::Center;
    auto* hint = body->Add<ui::Label>(Tr(L"Scan the QR code with your phone on the same Wi-Fi network."),
                                     ui::TextStyle::Small, ui::Tone::Tertiary);
    hint->halign = ui::HAlign::Center;
    hint->wrap = true;

    auto refresh = [qr, urlLbl, pinLbl] {
        const std::string url = TheApp().webRemote().Url();
        const std::string pin = TheApp().webRemote().Pin();
        qr->SetText(url);
        urlLbl->SetText(Utf8ToWide(url));
        pinLbl->SetText(Fmt(Tr(L"PIN: {0}"), {Utf8ToWide(pin)}));
    };
    refresh();

    auto* newPin = dlg->Footer()->Add<ui::Button>(Tr(L"New PIN"), ui::ButtonKind::Ghost, "refresh");
    newPin->onClick = [refresh] {
        TheApp().webRemote().RegeneratePin();
        refresh();
    };
    dlg->Footer()->Add<ui::Spacer>();
    auto* copyBtn = dlg->Footer()->Add<ui::Button>(Tr(L"Copy URL"), ui::ButtonKind::Secondary, "link");
    copyBtn->onClick = [main] {
        const std::wstring url = Utf8ToWide(TheApp().webRemote().Url());
        if (OpenClipboard(main->Hwnd())) {
            EmptyClipboard();
            const SIZE_T bytes = (url.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                if (void* dst = GlobalLock(mem)) {
                    std::memcpy(dst, url.c_str(), bytes);
                    GlobalUnlock(mem);
                }
                SetClipboardData(CF_UNICODETEXT, mem);
            }
            CloseClipboard();
        }
        ui::ShowToast(main, Tr(L"Copied link"), "link");
    };
    dlg->Footer()->Add<ui::Button>(Tr(L"Close"), ui::ButtonKind::Primary)->onClick = [dlgPtr] { dlgPtr->Close(); };
    ui::ShowDialog(main, std::move(dlg));
}

}  // namespace app
