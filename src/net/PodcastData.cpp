#include "PodcastData.h"  // relative: the unit tests build it without /I src

#include "Http.h"
#include "Xml.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>

namespace net {

namespace {

// One line of text: feeds put line breaks and rows of spaces into their titles.
std::wstring Line(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        if (c <= L' ' || c == 0x00A0) {
            if (!out.empty() && out.back() != L' ') out += L' ';
        } else {
            out += c;
        }
    }
    while (!out.empty() && out.back() == L' ') out.pop_back();
    return out;
}

bool StartsWith(const std::wstring& s, std::wstring_view prefix) {
    return s.size() >= prefix.size() && _wcsnicmp(s.c_str(), prefix.data(), prefix.size()) == 0;
}

bool WebAddress(const std::wstring& u) {
    return u.size() < 4096 && (StartsWith(u, L"https://") || StartsWith(u, L"http://")) && u.find_first_of(L" \t\r\n") == std::wstring::npos;
}

// Moonbow's own requests go over TLS only; mpv opens the episodes as they are.
std::wstring Secure(std::wstring u) {
    if (StartsWith(u, L"http://")) u.replace(0, 4, L"https");
    return u;
}

class FeedSink : public XmlSink {
public:
    Podcast out;

    bool Open(int depth, std::wstring_view name, const Attribute& attribute) override {
        if (depth == 0 && name != L"rss") stop = true;
        if (depth == 2) {
            item_ = name == L"item";
            if (item_) episode_ = {};
            if (name == L"itunes:image") out.image = Secure(attribute(L"href"));
            inImage_ = name == L"image";
            return item_ || name == L"title" || name == L"itunes:author";
        }
        if (depth == 3 && item_) {
            if (name == L"enclosure" && episode_.url.empty()) {
                const std::wstring type = attribute(L"type");
                if (type.empty() || StartsWith(type, L"audio") || StartsWith(type, L"video")) episode_.url = Line(attribute(L"url"));
            }
            return name == L"title" || name == L"pubDate" || name == L"itunes:duration";
        }
        return depth == 3 && inImage_ && name == L"url";
    }

    void Close(int depth, std::wstring_view name, std::wstring& text) override {
        if (depth == 3 && item_) {
            if (name == L"title") episode_.title = Line(text);
            else if (name == L"pubDate") episode_.date = ParseFeedDate(text);
            else episode_.duration = ParseFeedDuration(text);
        } else if (depth == 3) {
            if (out.image.empty()) out.image = Secure(Line(text));
        } else if (item_) {
            item_ = false;
            if (!WebAddress(episode_.url)) return;
            if (episode_.title.empty()) episode_.title = out.title;
            out.episodes.push_back(std::move(episode_));
        } else if (name == L"title") {
            out.title = Line(text);
        } else {
            out.author = Line(text);
        }
    }

private:
    PodcastEpisode episode_;
    bool item_ = false, inImage_ = false;
};

}  // namespace

int64_t ParseFeedDate(const std::wstring& text) {
    const size_t comma = text.find(L',');
    int day = 0, year = 0, hour = 0, minute = 0, second = 0;
    wchar_t month[16]{}, zone[16]{};
    const wchar_t* s = text.c_str() + (comma == std::wstring::npos ? 0 : comma + 1);
    const int got = swscanf_s(s, L"%d %15ls %d %d:%d:%d %15ls", &day, month, 16u, &year, &hour, &minute, &second, zone, 16u);
    if (got == 5) swscanf_s(s, L"%d %15ls %d %d:%d %15ls", &day, month, 16u, &year, &hour, &minute, zone, 16u);  // no seconds
    if (got < 3) return 0;
    static constexpr wchar_t kMonths[] = L"janfebmaraprmayjunjulaugsepoctnovdec";
    int m = 0;
    for (int i = 0; i < 12 && !m; ++i)
        if (_wcsnicmp(month, kMonths + i * 3, 3) == 0) m = i + 1;
    if (year < 100) year += 2000;
    SYSTEMTIME st{};
    st.wYear = static_cast<WORD>(year), st.wMonth = static_cast<WORD>(m), st.wDay = static_cast<WORD>(day);
    st.wHour = static_cast<WORD>(hour), st.wMinute = static_cast<WORD>(minute), st.wSecond = static_cast<WORD>(std::min(second, 59));
    FILETIME ft{};
    if (year < 1990 || year > 2200 || !SystemTimeToFileTime(&st, &ft)) return 0;
    int offset = 0;  // minutes
    if (zone[0] == L'+' || zone[0] == L'-') {
        const int v = _wtoi(zone + 1);
        offset = (v / 100 * 60 + v % 100) * (zone[0] == L'-' ? -1 : 1);
    } else {
        for (const auto& [name, hours] : {std::pair{L"EST", -5}, {L"EDT", -4}, {L"CST", -6}, {L"CDT", -5}, {L"MST", -7}, {L"MDT", -6}, {L"PST", -8}, {L"PDT", -7}})
            if (_wcsicmp(zone, name) == 0) offset = hours * 60;
    }
    const int64_t ticks = (static_cast<int64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    return ticks / 10000 - 11644473600000LL - offset * 60000LL;
}

double ParseFeedDuration(const std::wstring& text) {
    double total = 0;
    int part = 0;
    bool any = false;
    for (wchar_t c : Line(text)) {
        if (c >= L'0' && c <= L'9') {
            part = std::min(part, 9999999) * 10 + (c - L'0');
            any = true;
        } else if (c == L':') {
            total = (total + part) * 60;
            part = 0;
        } else {
            break;  // "3753.5", "45 min"
        }
    }
    total += part;
    return any && total < 7 * 86400 ? total : 0;
}

std::optional<Podcast> ParsePodcast(std::string_view xml) {
    FeedSink sink;
    ReadXml(xml, sink);
    if (sink.out.title.empty()) return std::nullopt;
    auto& list = sink.out.episodes;
    std::stable_sort(list.begin(), list.end(), [](const PodcastEpisode& a, const PodcastEpisode& b) { return a.date > b.date; });
    if (list.size() > kPodcastEpisodes) list.resize(kPodcastEpisodes);
    return std::move(sink.out);
}

std::string PodcastToJson(const Podcast& p) {
    json::Value v = json::Value::MakeObject();
    v["title"] = json::ToUtf8(p.title);
    v["author"] = json::ToUtf8(p.author);
    v["image"] = json::ToUtf8(p.image);
    v["etag"] = p.etag;
    v["modified"] = p.modified;
    v["fetched"] = p.fetched;
    json::Value list = json::Value::MakeArray();
    list.MutArray().reserve(p.episodes.size());
    for (const PodcastEpisode& e : p.episodes)
        list.Push(json::Value::Array{json::ToUtf8(e.title), json::ToUtf8(e.url), e.date, e.duration});
    v["episodes"] = std::move(list);
    return json::Serialize(v);
}

std::optional<Podcast> PodcastFromJson(std::string_view text, size_t episodes) {
    const auto v = json::Parse(text);
    if (!v || v->GetString("title").empty()) return std::nullopt;
    Podcast p;
    p.title = v->GetWString("title");
    p.author = v->GetWString("author");
    p.image = v->GetWString("image");
    p.etag = v->GetString("etag");
    p.modified = v->GetString("modified");
    p.fetched = v->GetInt("fetched");
    if (const json::Value* list = v->Find("episodes"))
        for (const json::Value& e : list->AsArray()) {
            if (p.episodes.size() >= episodes) break;
            p.episodes.push_back({e[0].AsWString(), e[1].AsWString(), e[2].AsInt(), e[3].AsNumber()});
        }
    return p;
}

std::vector<PodcastMatch> ParsePodcastSearch(const json::Value& doc) {
    std::vector<PodcastMatch> out;
    const json::Value* list = doc.Find("results");
    if (!list) return out;
    for (const json::Value& v : list->AsArray()) {
        PodcastMatch m{Line(v.GetWString("collectionName")), Line(v.GetWString("artistName")), v.GetWString("feedUrl"), v.GetWString("artworkUrl600")};
        if (m.title.empty() || !WebAddress(m.feed)) continue;
        m.feed = Secure(m.feed);
        if (std::none_of(out.begin(), out.end(), [&](const PodcastMatch& x) { return x.feed == m.feed; })) out.push_back(std::move(m));
    }
    return out;
}

std::wstring PodcastSearchUrl(const std::wstring& words, const std::wstring& country) {
    std::wstring u = L"https://itunes.apple.com/search?media=podcast&limit=40&term=" + UrlEncode(Line(words.substr(0, 100)));
    if (country.size() == 2 && std::iswalpha(country[0]) && std::iswalpha(country[1])) u += L"&country=" + country;
    return u;
}

PodcastAddress ReadPodcastAddress(const std::wstring& text) {
    std::wstring t = Line(text);
    for (const wchar_t* scheme : {L"feed://", L"itpc://", L"pcast://", L"podcast://"})
        if (StartsWith(t, scheme)) t.replace(0, wcslen(scheme), L"https://");
    if (StartsWith(t, L"feed:http")) t.erase(0, 5);
    if (!WebAddress(t)) return {};
    t = Secure(t);
    if (StartsWith(t, L"https://podcasts.apple.com/") || StartsWith(t, L"https://itunes.apple.com/")) {
        const size_t at = t.rfind(L"/id");
        size_t end = at == std::wstring::npos ? at : at + 3;
        while (end < t.size() && std::iswdigit(t[end])) ++end;
        return {{}, at == std::wstring::npos ? std::wstring() : t.substr(at + 3, end - at - 3)};
    }
    return {t, {}};
}

}  // namespace net
