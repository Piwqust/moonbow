#include "CastData.h"  // relative: the unit tests build it without /I src

#include "../core/Json.h"
#include "../net/Xml.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace cast {

namespace {

bool SameAscii(std::string_view a, std::string_view b) {
    return a.size() == b.size() && _strnicmp(a.data(), b.data(), a.size()) == 0;
}

// The value of a header line, whatever its case: "LOCATION: http://…".
std::string Header(std::string_view text, std::string_view name) {
    while (!text.empty()) {
        const size_t end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos || !SameAscii(line.substr(0, colon), name)) continue;
        line.remove_prefix(colon + 1);
        while (!line.empty() && line.front() == ' ') line.remove_prefix(1);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        return std::string(line);
    }
    return {};
}

std::string_view Local(std::string_view name) { return name.substr(name.find(':') == std::string_view::npos ? 0 :
                                                                   name.find(':') + 1); }

// --- protobuf and DNS ------------------------------------------------------------------------------------

void PutVarint(std::string& out, uint64_t v) {
    for (; v >= 0x80; v >>= 7) out += static_cast<char>(v | 0x80);
    out += static_cast<char>(v);
}

void PutField(std::string& out, int field, std::string_view text) {
    PutVarint(out, static_cast<uint64_t>(field) << 3 | 2);
    PutVarint(out, text.size());
    out += text;
}

struct Reader {
    std::string_view s;
    size_t at = 0;
    bool ok = true;
    uint64_t Int(int bytes) {  // big-endian
        uint64_t v = 0;
        if (at + static_cast<size_t>(bytes) > s.size()) return ok = false;
        while (bytes-- > 0) v = v << 8 | static_cast<uint8_t>(s[at++]);
        return v;
    }
    uint64_t Varint() {
        uint64_t v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (at >= s.size()) break;
            const uint8_t b = static_cast<uint8_t>(s[at++]);
            v |= static_cast<uint64_t>(b & 0x7F) << shift;
            if (!(b & 0x80)) return v;
        }
        ok = false;
        return 0;
    }
    std::string_view Take(uint64_t n) {
        if (n > s.size() - at) {
            ok = false;
            return {};
        }
        const std::string_view v = s.substr(at, static_cast<size_t>(n));
        at += static_cast<size_t>(n);
        return v;
    }
    // A DNS name; it may go on at an earlier place of the packet.
    std::string Name() {
        std::string name;
        size_t pos = at, after = 0;
        for (int hops = 0; ok && hops < 64; ++hops) {
            if (pos >= s.size()) break;
            const uint8_t n = static_cast<uint8_t>(s[pos]);
            if (n >= 0xC0) {
                if (pos + 1 >= s.size()) break;
                if (!after) after = pos + 2;
                pos = static_cast<size_t>(n & 0x3F) << 8 | static_cast<uint8_t>(s[pos + 1]);
                continue;
            }
            if (n == 0) {
                at = after ? after : pos + 1;
                return name;
            }
            if (pos + 1 + n > s.size()) break;
            if (!name.empty()) name += '.';
            name += s.substr(pos + 1, n);
            pos += 1 + static_cast<size_t>(n);
        }
        ok = false;
        return {};
    }
};

class DescriptionSink : public net::XmlSink {
public:
    Device device;
    std::string base;
    bool Open(int, std::wstring_view name, const Attribute&) override {
        if (name == L"service") type_.clear(), control_.clear();
        return name == L"friendlyName" || name == L"modelName" || name == L"UDN" || name == L"URLBase" || name ==
            L"serviceType" ||
               name == L"controlURL" || name == L"service";
    }
    void Close(int, std::wstring_view name, std::wstring& text) override {
        if (name == L"friendlyName" && device.name.empty()) device.name = text;
        else if (name == L"modelName" && device.model.empty()) device.model = text;
        else if (name == L"UDN" && device.id.empty()) device.id = json::ToUtf8(text);
        else if (name == L"URLBase") base = json::ToUtf8(text);
        else if (name == L"serviceType") type_ = text;
        else if (name == L"controlURL") control_ = text;
        else if (name == L"service") {
            if (device.transport.empty() && type_.find(L":AVTransport:") != std::wstring::npos) device.transport = json::ToUtf8(control_);
            if (device.rendering.empty() && type_.find(L":RenderingControl:") != std::wstring::npos) device.rendering = json::ToUtf8(control_);
        }
    }

private:
    std::wstring type_, control_;
};

class LeafSink : public net::XmlSink {
public:
    SoapValues values;
    bool Open(int, std::wstring_view name, const Attribute&) override {
        last_ = name;
        return true;
    }
    void Close(int, std::wstring_view name, std::wstring& text) override {
        if (last_ == name) values[std::string(Local(json::ToUtf8(name)))] = text;  // nothing opened inside it
        last_.clear();
    }

private:
    std::wstring last_;
};

std::wstring Lower(std::wstring_view s) {
    std::wstring out(s);
    for (wchar_t& c : out) c = static_cast<wchar_t>(std::towlower(c));
    return out;
}

bool OneOf(std::wstring_view what, std::initializer_list<std::wstring_view> list) { return std::find(list.begin(),
    list.end(), what) != list.end(); }

std::wstring ExtensionOf(std::wstring_view path) {
    if (path.find(L"://") != std::wstring_view::npos) path = path.substr(0, path.find_first_of(L"?#"));
    const size_t dot = path.find_last_of(L".\\/");
    return dot == std::wstring_view::npos || path[dot] != L'.' ? std::wstring() : Lower(path.substr(dot + 1));
}

}  // namespace

std::string SsdpSearch() {
    return "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\n"
           "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n\r\n";
}

std::string SsdpLocation(std::string_view answer) {
    if (answer.substr(0, 5) != "HTTP/" || Header(answer, "ST").find("MediaRenderer") == std::string::npos) return {};
    const std::string at = Header(answer, "LOCATION");
    return SplitHttp(at) ? at : std::string();
}

std::optional<HttpAddress> SplitHttp(std::string_view url) {
    if (url.size() > 2000 || !SameAscii(url.substr(0, 7), "http://")) return std::nullopt;
    url.remove_prefix(7);
    const size_t slash = std::min(url.find('/'), url.size());
    HttpAddress a;
    a.path = slash < url.size() ? std::string(url.substr(slash)) : "/";
    a.host = url.substr(0, slash);
    if (const size_t colon = a.host.find(':'); colon != std::string::npos) {
        a.port = atoi(a.host.c_str() + colon + 1);
        a.host.resize(colon);
    }
    if (a.host.empty() || a.port <= 0 || a.port > 65535 || a.path.find_first_of("\r\n ") != std::string::npos) return std::nullopt;
    return a;
}

bool ReadDescription(std::string_view xml, const std::string& location, Device* out) {
    DescriptionSink sink;
    net::ReadXml(xml, sink);
    const auto base = SplitHttp(sink.base.empty() ? location : sink.base);
    if (!base || sink.device.transport.empty()) return false;
    const std::string root = "http://" + base->host + ":" + std::to_string(base->port);
    for (std::string* address : {&sink.device.transport, &sink.device.rendering})
        if (!address->empty() && !SplitHttp(*address)) *address = root + (address->front() == '/' ? "" : "/") +
            *address;
    // A device speaks of itself only: its control addresses are at the host that answered.
    const auto control = SplitHttp(sink.device.transport), from = SplitHttp(location);
    if (!control || !from || control->host != from->host) return false;
    *out = std::move(sink.device);
    out->kind = Device::Kind::Dlna;
    out->host = control->host;
    out->port = control->port;
    if (out->name.empty()) out->name = out->model.empty() ? json::ToWide(out->host) : out->model;
    if (out->id.empty()) out->id = location;
    return true;
}

std::string MdnsQuery() {
    std::string q("\0\0\0\0\0\1\0\0\0\0\0\0", 12);
    for (const char* label : {"_googlecast", "_tcp", "local"}) {
        q += static_cast<char>(strlen(label));
        q += label;
    }
    q += std::string("\0\0\x0C\x80\x01", 5);  // PTR, IN, the answer to us alone
    return q;
}

std::vector<Device> ReadMdns(std::string_view packet, const std::string& from) {
    Reader r{packet};
    r.Int(2);
    const bool answer = (r.Int(2) & 0x8000) != 0;
    const uint64_t questions = r.Int(2);
    uint64_t records = r.Int(2);
    records += r.Int(2);
    records += r.Int(2);
    if (!r.ok || !answer || records > 200) return {};
    for (uint64_t i = 0; r.ok && i < questions; ++i) r.Name(), r.Int(4);
    std::map<std::string, Device> found;  // by the name of the service
    for (uint64_t i = 0; i < records; ++i) {
        const std::string name = r.Name();
        const uint64_t type = r.Int(2);
        r.Int(2), r.Int(4);
        const uint64_t length = r.Int(2);
        const size_t data = r.at;
        r.Take(length);
        if (!r.ok) break;
        if (name.find("_googlecast._tcp") == std::string::npos || (type != 33 && type != 16)) continue;
        Device& d = found[name];
        Reader in{packet, data};
        if (type == 33) {  // SRV: where it listens
            in.Int(4);
            d.port = static_cast<int>(in.Int(2));
        } else {  // TXT: what it is
            while (in.ok && in.at < data + length) {
                const std::string_view pair = in.Take(in.Int(1));
                const size_t eq = pair.find('=');
                if (eq == std::string_view::npos) continue;
                const std::string_view key = pair.substr(0, eq), value = pair.substr(eq + 1);
                if (key == "fn") d.name = json::ToWide(value);
                if (key == "md") d.model = json::ToWide(value);
                if (key == "id") d.id = value;
                if (key == "ca") d.video = (atoi(std::string(value).c_str()) & 1) != 0;
            }
        }
    }
    std::vector<Device> out;
    for (auto& [name, d] : found) {
        if (d.port <= 0) continue;
        d.kind = Device::Kind::Chromecast;
        d.host = from;  // it answers for itself
        if (d.id.empty()) d.id = name;
        if (d.name.empty()) d.name = d.model.empty() ? L"Chromecast" : d.model;
        out.push_back(std::move(d));
    }
    return out;
}

std::string SoapCall(const char* service, const char* action, const std::vector<std::pair<const char*,
                     std::wstring>>& args) {
    std::string body = std::string("<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                                   "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:") +
                       action + " xmlns:u=\"urn:schemas-upnp-org:service:" + service +
                           ":1\"><InstanceID>0</InstanceID>";
    for (const auto& [name, value] : args) body += std::string("<") + name + ">" + json::ToUtf8(net::XmlEscape(value)) +
        "</" + name + ">";
    return body + "</u:" + action + "></s:Body></s:Envelope>";
}

SoapValues ReadSoap(std::string_view xml) {
    LeafSink sink;
    net::ReadXml(xml, sink);
    return std::move(sink.values);
}

std::wstring DlnaTime(double seconds) {
    const long long s = static_cast<long long>(std::max(0.0, seconds));
    wchar_t b[32];
    swprintf_s(b, L"%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
    return b;
}

double ReadDlnaTime(const std::wstring& text) {
    int h = 0, m = 0;
    double s = 0;
    return swscanf_s(text.c_str(), L"%d:%d:%lf", &h, &m, &s) == 3 && h >= 0 && m >= 0 && s >= 0 ? h * 3600.0 +
        m * 60.0 + s : -1;
}

std::string DlnaFeatures(bool converted) {
    // OP: the byte positions can be asked for. CI: made by conversion. FLAGS: streaming, may be paused.
    return converted ? "DLNA.ORG_OP=00;DLNA.ORG_CI=1;DLNA.ORG_FLAGS=01700000000000000000000000000000"
                     : "DLNA.ORG_OP=01;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000";
}

std::wstring DidlOf(const Media& m) {
    using net::XmlEscape;
    std::wstring x = L"<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
                     L"xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\"><item id=\"1\" parentID=\"0\" restricted=\"1\"><dc:title>" +
                     XmlEscape(m.title) + L"</dc:title>";
    if (!m.artist.empty()) x += L"<upnp:artist>" + XmlEscape(m.artist) + L"</upnp:artist>";
    if (!m.cover.empty()) x += L"<upnp:albumArtURI>" + XmlEscape(json::ToWide(m.cover)) + L"</upnp:albumArtURI>";
    x += std::wstring(L"<upnp:class>object.item.") + (m.video ? L"videoItem.movie" : L"audioItem.musicTrack") +
        L"</upnp:class><res protocolInfo=\"http-get:*:" +
         json::ToWide(m.mime + ":" + DlnaFeatures(m.converted)) + L"\"";
    if (m.duration > 0 && !m.converted) x += L" duration=\"" + DlnaTime(m.duration) + L".000\"";
    return x + L">" + XmlEscape(json::ToWide(m.url)) + L"</res></item></DIDL-Lite>";
}

std::string PackMessage(const CastMessage& m) {
    std::string body("\x08\x00", 2);  // version 2.1.0
    PutField(body, 2, m.source);
    PutField(body, 3, m.destination);
    PutField(body, 4, m.space);
    body += std::string("\x28\x00", 2);  // the payload is text
    PutField(body, 6, m.payload);
    std::string out;
    for (int s = 24; s >= 0; s -= 8) out += static_cast<char>(body.size() >> s);
    return out + body;
}

bool UnpackMessage(std::string_view bytes, CastMessage* out) {
    Reader r{bytes};
    *out = {};
    while (r.ok && r.at < bytes.size()) {
        const uint64_t tag = r.Varint();
        if ((tag & 7) == 0) {
            r.Varint();
        } else if ((tag & 7) == 2) {
            const std::string_view v = r.Take(r.Varint());
            switch (tag >> 3) {
                case 2: out->source = v; break;
                case 3: out->destination = v; break;
                case 4: out->space = v; break;
                case 6: out->payload = v; break;
                default: break;
            }
        } else {
            return false;
        }
    }
    return r.ok && !out->space.empty();
}

std::string LoadRequest(const Media& m, const std::string& session, int request) {
    json::Value meta = json::Value::MakeObject();
    meta["metadataType"] = m.video ? 0 : 3;
    meta["title"] = json::ToUtf8(m.title);
    if (!m.artist.empty()) meta[m.video ? "subtitle" : "artist"] = json::ToUtf8(m.artist);
    if (!m.cover.empty()) {
        json::Value image = json::Value::MakeObject();
        image["url"] = m.cover;
        meta["images"].Push(std::move(image));
    }
    json::Value media = json::Value::MakeObject();
    media["contentId"] = m.url;
    media["contentType"] = m.mime;
    media["streamType"] = m.converted ? "LIVE" : "BUFFERED";
    if (m.duration > 0 && !m.converted) media["duration"] = m.duration;
    media["metadata"] = std::move(meta);
    json::Value v = json::Value::MakeObject();
    v["type"] = "LOAD";
    v["requestId"] = request;
    v["sessionId"] = session;
    v["autoplay"] = true;
    v["currentTime"] = m.converted ? 0.0 : m.start;
    v["media"] = std::move(media);
    return json::Serialize(v);
}

bool ReadMediaStatus(std::string_view text, Status* out, int64_t* session) {
    const auto doc = json::Parse(text);
    const json::Value* list = doc ? doc->Find("status") : nullptr;
    if (!list || list->size() == 0) return false;
    const json::Value& s = (*list)[0];
    *session = s.GetInt("mediaSessionId", *session);
    out->position = s.GetNumber("currentTime", out->position);
    const std::string state = s.GetString("playerState"), why = s.GetString("idleReason");
    using S = Status::State;
    if (state == "PLAYING") out->state = S::Playing;
    else if (state == "PAUSED") out->state = S::Paused;
    else if (state == "IDLE") out->state = why == "FINISHED" ? S::Ended : why == "ERROR" ? S::Failed : S::Idle;
    else out->state = S::Loading;  // BUFFERING, LOADING
    return true;
}

std::string MimeOf(std::wstring_view path) {
    static const std::pair<const wchar_t*, const char*> kTypes[] = {
        {L"mkv", "video/x-matroska"}, {L"mp4", "video/mp4"},   {L"m4v", "video/mp4"},       {L"mov", "video/quicktime"},
            {L"webm", "video/webm"},
        {L"avi", "video/x-msvideo"},  {L"ts", "video/mp2t"},   {L"m2ts", "video/mp2t"},     {L"mts", "video/mp2t"},
                 {L"mpg", "video/mpeg"},
        {L"mpeg", "video/mpeg"},      {L"wmv", "video/x-ms-wmv"}, {L"3gp", "video/3gpp"},   {L"flv", "video/x-flv"},
                {L"mp3", "audio/mpeg"},
        {L"flac", "audio/flac"},      {L"m4a", "audio/mp4"},   {L"m4b", "audio/mp4"},       {L"aac", "audio/aac"},
                  {L"ogg", "audio/ogg"},
        {L"oga", "audio/ogg"},        {L"opus", "audio/ogg"},  {L"wav", "audio/wav"},       {L"wma", "audio/x-ms-wma"},
    };
    const std::wstring ext = ExtensionOf(path);
    for (const auto& [e, mime] : kTypes)
        if (ext == e) return mime;
    return {};
}

bool NeedsConverting(const Source& s, const Device& d) {
    const std::wstring ext = ExtensionOf(s.path), profile = Lower(s.videoProfile);
    if (s.changed || MimeOf(s.path).empty()) return true;
    const bool deep = s.videoCodec == L"h264" && (profile.find(L"10") != std::wstring::npos ||
                                                  profile.find(L"4:") != std::wstring::npos);
    if (deep) return true;  // no TV decodes 10-bit H.264
    if (d.kind == Device::Kind::Dlna) return OneOf(s.audioCodec, {L"dts", L"truehd", L"mlp"});  // many play the film without a sound
    if (!s.videoCodec.empty()) {
        const bool first = d.model == L"Chromecast";  // the HD sticks; whatever else answers is a 4K device or a TV
        if (!OneOf(ext, {L"mp4", L"m4v", L"webm", L"mkv"}) || !OneOf(s.videoCodec, {L"h264", L"vp8", L"vp9", L"hevc", L"av1"})) return true;
        if (first && !OneOf(s.videoCodec, {L"h264", L"vp8"})) return true;
    } else if (OneOf(ext, {L"wma"})) {
        return true;
    }
    return !s.audioCodec.empty() && !OneOf(s.audioCodec, {L"aac", L"mp3", L"opus", L"vorbis", L"flac"}) &&
        s.audioCodec.rfind(L"pcm_s", 0) != 0;
}

bool ReadRange(std::string_view header, uint64_t size, uint64_t* first, uint64_t* last) {
    if (size == 0 || header.substr(0, 6) != "bytes=") return false;
    header.remove_prefix(6);
    const size_t dash = header.find('-');
    if (dash == std::string_view::npos || header.find(',') != std::string_view::npos) return false;
    const std::string from(header.substr(0, dash)), to(header.substr(dash + 1));
    auto number = [](const std::string& s) { return s.empty() || s.find_first_not_of("0123456789") != std::string::npos ? UINT64_MAX : strtoull(s.c_str(), nullptr, 10); };
    const uint64_t a = number(from), b = number(to);
    if (from.empty()) {  // "-500": the last 500 bytes
        if (b == UINT64_MAX || b == 0) return false;
        *first = size - std::min(b, size);
        *last = size - 1;
        return true;
    }
    if (a >= size || (!to.empty() && b < a)) return false;
    *first = a;
    *last = std::min(b, size - 1);
    return true;
}

}  // namespace cast
