#pragma once
// Podcasts on the network: the feeds the person subscribed to or opened, their covers, and Apple's directory
// behind the search (off until privacy.podcastSearch is on). Used by app/library/LibPodcasts.cpp.
//
// UI thread only. Nothing is asked before a page opens. A feed is parsed on a net worker and kept on the disk
// as its list of episodes; the server is asked again only when that copy is old, and answers "not changed"
// where it can. Callbacks come later on the UI thread, never inside the call.
#include "app/Signal.h"
#include "net/PodcastData.h"

#include <functional>
#include <memory>

namespace net::podcasts {

bool SearchOn();
void Search(const std::wstring& words, std::function<void(bool ok, std::vector<PodcastMatch> shows)> done);
// The feed of a show on podcasts.apple.com (its link was pasted); empty when there is none.
void Lookup(const std::wstring& appleId, std::function<void(const std::wstring& feed)> done);

// The show behind a feed with its newest `episodes`: the copy on the disk first, then, when that is older
// than `maxAge` seconds, the feed itself. `last`: no further call comes. Null: it could not be read.
void Load(const std::wstring& feed, size_t episodes, int64_t maxAge,
          std::function<void(std::shared_ptr<const Podcast> show, bool last)> done);

// A cover's small copy on the disk; empty until it was downloaded (asking starts that), then Changed fires.
std::wstring Cover(const std::wstring& image);
app::Signal<>& Changed();

}  // namespace net::podcasts
