#include "net/Podcasts.h"

#include "Util.h"
#include "app/App.h"
#include "gfx/Picture.h"
#include "net/Cache.h"
#include "net/Http.h"
#include "ui/Host.h"

#include <unordered_map>

namespace net::podcasts {

namespace {

constexpr int64_t kKeep = 180 * 86400;  // a feed nobody opened for half a year leaves the disk

Request Base(std::wstring url) {
    Request r;
    r.user = true;  // the person opened the page
    if (ui::Host::Automation()) {  // the tests' own server, the way net/RadioDirectory.cpp does it
        const std::wstring test = app::TheApp().config().GetWString("privacy.podcastServer"), apple = L"https://itunes.apple.com";
        if (!test.empty() && url.compare(0, apple.size(), apple) == 0) url.replace(0, apple.size(), test);
        if (url.compare(0, 18, L"https://127.0.0.1:") == 0) url.erase(4, 1);
        r.allowLoopbackHttp = true;
    }
    r.url = std::move(url);
    return r;
}

std::string Key(const std::wstring& feed) { return "podcast:" + WideToUtf8(feed); }

void AskApple(const std::wstring& url, std::function<void(bool, std::vector<PodcastMatch>)> done) {
    Request r = Base(url);
    r.cacheKey = "apple:" + WideToUtf8(url);
    r.cacheTtl = 3600;
    Send(std::move(r), [done = std::move(done)](const Response& resp) {
        const auto doc = resp.Ok() ? json::Parse(resp.body) : std::nullopt;
        done(doc.has_value(), doc ? ParsePodcastSearch(*doc) : std::vector<PodcastMatch>{});
    });
}

}  // namespace

bool SearchOn() { return app::TheApp().config().GetBool("privacy.podcastSearch"); }

void Search(const std::wstring& words, std::function<void(bool, std::vector<PodcastMatch>)> done) {
    wchar_t country[8]{};
    GetUserDefaultGeoName(country, 8);
    AskApple(PodcastSearchUrl(words, country), std::move(done));
}

void Lookup(const std::wstring& appleId, std::function<void(const std::wstring&)> done) {
    AskApple(L"https://itunes.apple.com/lookup?id=" + UrlEncode(appleId), [done = std::move(done)](bool, std::vector<PodcastMatch> found) {
        done(found.empty() ? std::wstring() : found[0].feed);
    });
}

void Load(const std::wstring& feed, size_t episodes, int64_t maxAge, std::function<void(std::shared_ptr<const Podcast>, bool)> done) {
    auto kept = std::make_shared<std::optional<Podcast>>();
    Async(
        [feed, episodes, kept] {
            CacheEntry e;
            if (SharedDisk().Get(Key(feed), &e)) *kept = PodcastFromJson(e.body, episodes);
        },
        [feed, episodes, maxAge, kept, done = std::move(done)] {
            const bool fresh = *kept && UnixNow() - (*kept)->fetched < maxAge;
            if (*kept) done(std::make_shared<const Podcast>(**kept), fresh);
            if (fresh) return;
            Request r = Base(feed);
            r.maxBytes = 48u << 20;  // the feeds of daily shows reach 20 MB
            r.deadlineMs = 120000;
            if (*kept && !(*kept)->etag.empty()) r.headers.push_back({L"If-None-Match", Utf8ToWide((*kept)->etag)});
            if (*kept && !(*kept)->modified.empty()) r.headers.push_back({L"If-Modified-Since", Utf8ToWide((*kept)->modified)});
            Send(std::move(r), [feed, episodes, done](const Response& resp) {
                if (resp.error != Error::None || (resp.status != 200 && resp.status != 304)) {
                    done(nullptr, true);
                    return;
                }
                auto out = std::make_shared<std::shared_ptr<const Podcast>>();
                Async(
                    [feed, episodes, out, same = resp.status == 304, body = resp.body, etag = resp.Header("etag"), modified = resp.Header("last-modified")] {
                        CacheEntry e;
                        std::optional<Podcast> p;
                        if (!same) p = ParsePodcast(body);
                        else if (SharedDisk().Get(Key(feed), &e)) p = PodcastFromJson(e.body);
                        if (!p) return;
                        if (!same) p->etag = etag, p->modified = modified;
                        p->fetched = UnixNow();
                        SharedDisk().Put(Key(feed), 200, PodcastToJson(*p), kKeep);
                        if (p->episodes.size() > episodes) p->episodes = {p->episodes.begin(), p->episodes.begin() + static_cast<ptrdiff_t>(episodes)};
                        *out = std::make_shared<const Podcast>(std::move(*p));
                    },
                    [out, done] { done(*out, true); });
            });
        });
}

std::wstring Cover(const std::wstring& image) {
    static std::unordered_map<std::wstring, bool> known;  // address -> on the disk (false: asked for, or not to be had)
    const std::wstring dir = OnlineDir();
    if (image.empty() || dir.empty()) return {};
    wchar_t name[32];
    swprintf_s(name, L"\\podcast-%016llx.jpg", static_cast<unsigned long long>(Fnv1a64(WideToUtf8(image))));
    const std::wstring file = dir + L"\\covers" + name;
    if (known.empty())  // once a session: the covers of searches long gone
        Async([dir] {
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            const auto days = [](const FILETIME& t) { return ((static_cast<int64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 864000000000LL; };
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileExW((dir + L"\\covers\\podcast-*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
            if (h == INVALID_HANDLE_VALUE) return;
            do {
                if (days(now) - days(fd.ftLastWriteTime) > 90) DeleteFileW((dir + L"\\covers\\" + fd.cFileName).c_str());
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        });
    auto [it, first] = known.try_emplace(image, false);
    if (!first) return it->second ? file : std::wstring();
    if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) {
        it->second = true;
        return file;
    }
    Request r = Base(image);
    r.saveTo = file + L".full";  // up to 3000 pixels and several MB; the small copy is what stays
    r.maxBytes = 16u << 20;
    Send(std::move(r), [image, file](const Response& resp) {
        if (!resp.Ok()) return;
        auto ok = std::make_shared<bool>(false);
        Async(
            [file, ok] {
                const std::vector<uint8_t> picture = gfx::SmallPicture(file + L".full", 600, 200000);
                *ok = !picture.empty() && json::WriteFileAtomic(file, {reinterpret_cast<const char*>(picture.data()), picture.size()});
                DeleteFileW((file + L".full").c_str());
            },
            [image, ok] {
                if (!*ok) return;
                known[image] = true;
                Changed().Emit();
            });
    });
    return {};
}

app::Signal<>& Changed() {
    static app::Signal<> s;
    return s;
}

}  // namespace net::podcasts
