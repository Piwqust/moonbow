#include "net/RadioDirectory.h"

#include "Util.h"
#include "app/App.h"
#include "net/Http.h"
#include "ui/Host.h"

namespace net::radio {

namespace {

// The session's servers: the one that answered last stays the first to ask.
RadioServers& Pool() {
    static RadioServers pool;
    return pool;
}

// Test server: the hidden privacy.radioServer points the directory at a local mock, and only in
// --automation runs (the way net/Online.cpp's Server() does), so a hand-edited settings.json can't
// send a search anywhere else.
std::wstring TestServer() {
    if (!ui::Host::Automation()) return {};
    std::wstring v = app::TheApp().config().GetWString("privacy.radioServer");
    while (!v.empty() && v.back() == L'/') v.pop_back();
    return v;
}

Request Base(const std::wstring& url) {
    Request r;
    r.url = url;
    r.user = true;  // the person opened the page: tried even while the client thinks it is offline
    r.timeoutMs = 6000;  // a dead mirror must not keep the page waiting
    r.deadlineMs = 15000;
    r.maxBytes = 2u << 20;
    r.allowLoopbackHttp = ui::Host::Automation();
    return r;
}

// The list of servers is read once a session; calls that come meanwhile wait for it.
void WithServers(std::function<void()> go) {
    static std::vector<std::function<void()>> waiting;
    static bool listing = false;
    if (!Pool().Empty()) {
        go();
        return;
    }
    waiting.push_back(std::move(go));
    if (listing) return;
    listing = true;
    auto ready = [](std::vector<std::wstring> servers) {
        // shortcut: one try at the list per session, when it fails the one known server stands in.
        if (servers.empty()) servers.push_back(kRadioFallbackServer);
        Pool().Set(servers, GetTickCount() % servers.size());
        listing = false;
        auto run = std::move(waiting);
        waiting.clear();
        for (auto& fn : run) fn();
    };
    const std::wstring test = TestServer();
    if (!test.empty()) {
        ready({test});
        return;
    }
    Request r = Base(kRadioServerList);
    r.cacheKey = "radio:servers";
    r.cacheTtl = 3600;
    Send(std::move(r), [ready](const Response& resp) {
        std::vector<std::wstring> servers;
        if (resp.Ok())
            if (auto doc = json::Parse(resp.body)) servers = ParseRadioServers(*doc);
        ready(std::move(servers));
    });
}

using Reply = std::function<void(bool ok, const json::Value& doc)>;

// A connection that fails or a server that errs (5xx) hands the request to the next server; any
// other answer, a refusal included, is final.
void Ask(const std::wstring& path, const std::string& cacheKey, int64_t ttl, const Reply& done) {
    Request r = Base(Pool().Current() + path);
    r.cacheKey = cacheKey;
    r.cacheTtl = ttl;
    Send(std::move(r), [path, cacheKey, ttl, done](const Response& resp) {
        if (resp.error != Error::None || resp.status >= 500) {
            if (Pool().Failed()) {
                Ask(path, cacheKey, ttl, done);
                return;
            }
            done(false, json::Value());
            return;
        }
        Pool().Worked();
        const auto doc = resp.Ok() ? json::Parse(resp.body) : std::nullopt;
        if (doc && doc->IsArray())
            done(true, *doc);
        else
            done(false, json::Value());
    });
}

void Get(const std::wstring& path, int64_t ttl, Reply done) {
    WithServers([path, ttl, done = std::move(done)] { Ask(path, "radio:" + WideToUtf8(path), ttl, done); });
}

}  // namespace

bool On() {
    return app::TheApp().config().GetBool("privacy.radioDirectory");
}

void Search(const RadioQuery& query, std::function<void(bool, std::vector<RadioStation>, bool)> done) {
    Get(RadioSearchPath(query), 600, [done = std::move(done)](bool ok, const json::Value& doc) {
        done(ok, ok ? ParseRadioStations(doc) : std::vector<RadioStation>{}, ok && doc.size() >= static_cast<size_t>(kRadioPage));
    });
}

void Countries(std::function<void(bool, std::vector<RadioCountry>)> done) {
    Get(kRadioCountriesPath, 7 * 86400, [done = std::move(done)](bool ok, const json::Value& doc) {
        done(ok, ok ? ParseRadioCountries(doc) : std::vector<RadioCountry>{});
    });
}

void Tags(std::function<void(bool, std::vector<RadioTag>)> done) {
    Get(kRadioTagsPath, 7 * 86400, [done = std::move(done)](bool ok, const json::Value& doc) {
        done(ok, ok ? ParseRadioTags(doc) : std::vector<RadioTag>{});
    });
}

}  // namespace net::radio
