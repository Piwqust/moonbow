#pragma once
// The pure parts of playing on a TV (app/Cast.h), unit-tested in tests/cast_tests.inc: what devices answer
// when they are looked for, the messages to them, and whether a TV can play a file as it is. No I/O.
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cast {

struct Device {
    enum class Kind : uint8_t { Dlna, Chromecast } kind = Kind::Dlna;
    std::wstring name, model;
    std::string host;  // an IPv4 address
    int port = 0;
    std::string transport, rendering;  // Dlna: the control addresses of AVTransport and RenderingControl
    std::string id;                    // tells two answers of one device from two devices
    bool video = true;                 // false: a speaker
};

// --- looking for devices ---------------------------------------------------------------------------------

std::string SsdpSearch();                            // the M-SEARCH datagram for media renderers
std::string SsdpLocation(std::string_view answer);   // where the device describes itself, empty: not an answer
bool ReadDescription(std::string_view xml, const std::string& location, Device* out);  // false: no renderer
std::string MdnsQuery();                             // "who is a Chromecast?" (_googlecast._tcp.local)
std::vector<Device> ReadMdns(std::string_view packet, const std::string& from);

struct HttpAddress {
    std::string host, path;
    int port = 80;
};
std::optional<HttpAddress> SplitHttp(std::string_view url);  // http:// only

// --- DLNA ------------------------------------------------------------------------------------------------

using SoapValues = std::map<std::string, std::wstring>;
std::string SoapCall(const char* service, const char* action, const std::vector<std::pair<const char*,
                     std::wstring>>& args);
SoapValues ReadSoap(std::string_view xml);  // the innermost elements by name, prefixes left out
std::wstring DlnaTime(double seconds);      // "1:02:33"
double ReadDlnaTime(const std::wstring& text);  // -1: not a time ("NOT_IMPLEMENTED")

// What is sent to the TV.
struct Media {
    std::string url, mime, cover;  // cover: an address, may be empty
    std::wstring title, artist;
    bool video = true;
    bool converted = false;  // made on the way: no length, no seeking inside it
    double duration = 0, start = 0;
};
std::wstring DidlOf(const Media& m);             // CurrentURIMetaData
std::string DlnaFeatures(bool converted);  // contentFeatures.dlna.org

// --- Chromecast ------------------------------------------------------------------------------------------

struct CastMessage {
    std::string source, destination, space, payload;  // space: the namespace; payload: JSON
};
std::string PackMessage(const CastMessage& m);  // with the four bytes of its length
// The message without its length; false when it is damaged.
bool UnpackMessage(std::string_view bytes, CastMessage* out);
std::string LoadRequest(const Media& m, const std::string& session, int request);

struct Status {
    enum class State : uint8_t { Idle, Loading, Playing, Paused, Ended, Failed, Lost } state = State::Idle;
    double position = 0;
    double volume = -1;  // 0..1, -1: not told
};
// "MEDIA_STATUS": false when it says nothing of a running item. `session`: its mediaSessionId.
bool ReadMediaStatus(std::string_view json, Status* out, int64_t* session);

// --- files -----------------------------------------------------------------------------------------------

struct Source {
    std::wstring path;                     // a file or an address
    std::wstring videoCodec, videoProfile, audioCodec;  // as mpv names them; empty: none
    bool changed = false;                  // another sound track than the first, or subtitles on the picture
};
std::string MimeOf(std::wstring_view path);  // empty: not known
// The TV is likely to fail at the file as it is, or to play it without its sound.
bool NeedsConverting(const Source& s, const Device& d);

// "bytes=100-199" of `size` bytes: first and last. False: the whole file (no range, or one nobody can serve).
bool ReadRange(std::string_view header, uint64_t size, uint64_t* first, uint64_t* last);

}  // namespace cast
