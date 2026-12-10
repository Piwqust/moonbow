#include "RadioData.h"  // relative: the unit tests build it without /I src

#include "Http.h"

#include <algorithm>
#include <cwctype>

namespace net {

namespace {

// The directory is user-edited: names come with stray spaces, tabs and line breaks.
std::wstring Cleaned(std::wstring s) {
    for (wchar_t& c : s)
        if (c < 0x20) c = L' ';
    const size_t b = s.find_first_not_of(L' ');
    if (b == std::wstring::npos) return {};
    return s.substr(b, s.find_last_not_of(L' ') - b + 1);
}

bool StartsWith(const std::wstring& s, const wchar_t* prefix) {
    for (size_t i = 0; prefix[i]; ++i)
        if (i >= s.size() || std::towlower(s[i]) != prefix[i]) return false;
    return true;
}

// "The Russian Federation": the picker sorts by the name itself, and a row has little room for it.
std::wstring CountryName(const std::wstring& raw) {
    std::wstring s = Cleaned(raw);
    if (StartsWith(s, L"the ")) s.erase(0, 4);
    return s;
}

// Something mpv can open from a browser's address bar: no other scheme, no spaces, a sane length.
bool PlayableUrl(const std::wstring& u) {
    return u.size() < 2048 && (StartsWith(u, L"http://") || StartsWith(u, L"https://")) &&
           u.find_first_of(L" \t\r\n") == std::wstring::npos;
}

bool HostName(const std::wstring& h) {
    constexpr std::wstring_view kDomain = L".radio-browser.info";
    if (h.size() <= kDomain.size() || h.compare(h.size() - kDomain.size(), kDomain.size(), kDomain) != 0) return false;
    return std::all_of(h.begin(), h.end(), [](wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'.' || c == L'-'; });
}

}  // namespace

std::vector<RadioStation> ParseRadioStations(const json::Value& doc) {
    std::vector<RadioStation> out;
    for (const json::Value& v : doc.AsArray()) {
        RadioStation s;
        s.name = Cleaned(v.GetWString("name"));
        s.url = Cleaned(v.GetWString("url_resolved"));
        if (!PlayableUrl(s.url)) s.url = Cleaned(v.GetWString("url"));
        if (s.name.empty() || !PlayableUrl(s.url)) continue;
        s.uuid = v.GetWString("stationuuid");
        s.codec = Cleaned(v.GetWString("codec"));
        if (s.codec == L"UNKNOWN") s.codec.clear();
        s.country = CountryName(v.GetWString("country"));
        s.countryCode = v.GetWString("countrycode");
        s.tags = Cleaned(v.GetWString("tags"));
        s.bitrate = static_cast<int>(std::max<int64_t>(0, v.GetInt("bitrate")));
        s.votes = v.GetInt("votes");
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<RadioCountry> ParseRadioCountries(const json::Value& doc) {
    std::vector<RadioCountry> out;
    for (const json::Value& v : doc.AsArray()) {
        RadioCountry c;
        c.code = v.GetWString("iso_3166_1");
        c.name = CountryName(v.GetWString("name"));
        c.stations = static_cast<int>(v.GetInt("stationcount"));
        if (c.code.size() == 2 && !c.name.empty() && c.stations > 0) out.push_back(std::move(c));
    }
    std::sort(out.begin(), out.end(), [](const RadioCountry& a, const RadioCountry& b) { return a.name < b.name; });
    return out;
}

std::vector<RadioTag> ParseRadioTags(const json::Value& doc) {
    std::vector<RadioTag> out;
    for (const json::Value& v : doc.AsArray()) {
        RadioTag t;
        t.name = Cleaned(v.GetWString("name"));
        t.stations = static_cast<int>(v.GetInt("stationcount"));
        if (!t.name.empty() && t.stations > 0) out.push_back(std::move(t));
    }
    return out;
}

std::vector<std::wstring> ParseRadioServers(const json::Value& doc) {
    std::vector<std::wstring> out;
    for (const json::Value& v : doc.AsArray()) {
        std::wstring name = v.GetWString("name");
        std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; });
        if (!HostName(name)) continue;
        std::wstring base = L"https://" + name;
        if (std::find(out.begin(), out.end(), base) == out.end()) out.push_back(std::move(base));
    }
    return out;
}

std::wstring RadioSearchPath(const RadioQuery& q) {
    std::wstring p = L"/json/stations/search?";
    const std::wstring text = Cleaned(q.text.substr(0, 100));
    if (!text.empty()) p += L"name=" + UrlEncode(text) + L"&";
    // A code from the directory's own list; anything else would only break the address.
    if (q.countryCode.size() == 2 && std::iswalpha(q.countryCode[0]) && std::iswalpha(q.countryCode[1]) &&
        q.countryCode[0] < 0x80 && q.countryCode[1] < 0x80)
        p += L"countrycode=" + q.countryCode + L"&";
    // Exact: "pop" must not bring every "k-pop" and "indie pop" along.
    if (!q.tag.empty()) p += L"tag=" + UrlEncode(q.tag) + L"&tagExact=true&";
    p += L"hidebroken=true&order=votes&reverse=true&limit=" + std::to_wstring(kRadioPage) +
         L"&offset=" + std::to_wstring(std::max(0, q.offset));
    return p;
}

void RadioServers::Set(const std::vector<std::wstring>& servers, size_t first) {
    list_.clear();
    for (const std::wstring& s : servers)
        if (!s.empty() && std::find(list_.begin(), list_.end(), s) == list_.end()) list_.push_back(s);
    cur_ = list_.empty() ? 0 : first % list_.size();
    failed_ = 0;
}

const std::wstring& RadioServers::Current() const {
    static const std::wstring none;
    return list_.empty() ? none : list_[cur_];
}

bool RadioServers::Failed() {
    if (list_.empty()) return false;
    cur_ = (cur_ + 1) % list_.size();  // also after the last try: a Retry then begins with another server
    if (++failed_ < std::min(list_.size(), kTries)) return true;
    failed_ = 0;
    return false;
}

}  // namespace net
