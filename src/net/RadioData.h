#pragma once
// The pure parts of the station directory (radio-browser.info, app/library/LibRadio.cpp), unit-tested
// in tests/radio_tests.inc: the records of its JSON answers, the request paths and which server to
// ask next. No I/O.
#include "../core/Json.h"

#include <cstdint>
#include <string>
#include <vector>

namespace net {

struct RadioStation {
    std::wstring uuid, name;
    std::wstring url;  // what plays: the address the directory resolved, else the one it was given
    std::wstring codec, country, countryCode, tags;
    int bitrate = 0;  // kbit/s, 0 = unknown
    int64_t votes = 0;
};
struct RadioCountry {
    std::wstring code, name;  // ISO 3166-1 alpha-2, the directory's English name without a leading "The"
    int stations = 0;
};
struct RadioTag {
    std::wstring name;
    int stations = 0;
};

// An answer of /json/stations/search: the stations that can be played (a name and an http(s)
// address), in the server's order.
std::vector<RadioStation> ParseRadioStations(const json::Value& doc);
// /json/countries sorted by name, /json/tags as sent. Entries without a name (or code) are dropped.
std::vector<RadioCountry> ParseRadioCountries(const json::Value& doc);
std::vector<RadioTag> ParseRadioTags(const json::Value& doc);
// /json/servers: "https://<name>" of each server once, in the answer's order (it lists one record
// per address, IPv4 and IPv6). Only names inside radio-browser.info: searches go nowhere else.
std::vector<std::wstring> ParseRadioServers(const json::Value& doc);

constexpr int kRadioPage = 50;  // stations per answer
struct RadioQuery {
    std::wstring text;         // part of the name
    std::wstring countryCode;  // "DE", empty = any
    std::wstring tag;          // a genre as /json/tags names it, empty = any
    int offset = 0;
};
// "/json/stations/search?name=...": the most voted first, broken streams left out. Filters left
// empty are left out too; the text and the tag are percent-encoded.
std::wstring RadioSearchPath(const RadioQuery& q);

inline constexpr wchar_t kRadioCountriesPath[] = L"/json/countries?hidebroken=true";
inline constexpr wchar_t kRadioTagsPath[] = L"/json/tags?order=stationcount&reverse=true&limit=60&hidebroken=true";
// Where the server names come from, and the one to use when that list can't be read.
inline constexpr wchar_t kRadioServerList[] = L"https://all.api.radio-browser.info/json/servers";
inline constexpr wchar_t kRadioFallbackServer[] = L"https://de1.api.radio-browser.info";

// Which server to ask: the list from /json/servers, beginning where `first` says (a random start
// spreads the load); the next one after a failure, the one that answered stays the first.
class RadioServers {
public:
    // Each address once; the first entry asked is servers[first % size].
    void Set(const std::vector<std::wstring>& servers, size_t first = 0);
    bool Empty() const { return list_.empty(); }
    const std::wstring& Current() const;  // empty when the list is
    void Worked() { failed_ = 0; }
    // The current server failed: moves to the next one. False when `kTries` servers have failed in a
    // row (or there are not that many): the caller reports the failure, and the next request starts
    // with the server after the last one tried.
    bool Failed();

    static constexpr size_t kTries = 3;  // a dead directory must not keep the page waiting for every mirror

private:
    std::vector<std::wstring> list_;
    size_t cur_ = 0, failed_ = 0;
};

}  // namespace net
