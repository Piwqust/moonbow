#pragma once
// The pure parts of the podcasts (net/Podcasts.cpp, app/library/LibPodcasts.cpp), unit-tested in
// tests/podcast_tests.inc: feeds, the answers of Apple's directory and what an address means. No I/O.
#include "../core/Json.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace net {

struct PodcastEpisode {
    std::wstring title, url;
    int64_t date = 0;     // Unix ms, 0 = unknown
    double duration = 0;  // seconds, 0 = unknown
};

struct Podcast {
    std::wstring title, author, image;  // image: an address
    std::vector<PodcastEpisode> episodes;  // newest first
    // For the next request: the feed is sent again only when it changed.
    std::string etag, modified;
    int64_t fetched = 0;  // Unix seconds
};

constexpr size_t kPodcastEpisodes = 2000;  // the newest of a feed

// An RSS feed. Nothing when it isn't one or has no name; a feed broken in the middle gives what it had.
std::optional<Podcast> ParsePodcast(std::string_view xml);
// "Tue, 10 Dec 2026 06:00:00 +0300" as Unix ms, 0 when it can't be read.
int64_t ParseFeedDate(const std::wstring& text);
// "3753", "62:33", "1:02:33".
double ParseFeedDuration(const std::wstring& text);

// What is kept on the disk: a few hundred KB where the feed may have 20 MB.
std::string PodcastToJson(const Podcast& p);
std::optional<Podcast> PodcastFromJson(std::string_view text, size_t episodes = kPodcastEpisodes);

struct PodcastMatch {
    std::wstring title, author, feed, image;
};
// An answer of itunes.apple.com/search or /lookup: the shows with a feed Moonbow can read.
std::vector<PodcastMatch> ParsePodcastSearch(const json::Value& doc);
// The request behind a search; `country` is the store's two letters ("RU"), empty = the default one.
std::wstring PodcastSearchUrl(const std::wstring& words, const std::wstring& country);

// What was typed or pasted: the https address of a feed ("feed://…" and "http://…" too), or the number of a
// show on podcasts.apple.com; both empty for plain words.
struct PodcastAddress {
    std::wstring feed, appleId;
};
PodcastAddress ReadPodcastAddress(const std::wstring& text);

}  // namespace net
