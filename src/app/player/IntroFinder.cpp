#include "app/player/IntroFinder.h"

#include "Player.h"
#include "Trace.h"
#include "Util.h"
#include "app/App.h"
#include "app/player/Episodes.h"
#include "audio/IntroDecode.h"
#include "audio/IntroPrint.h"
#include "audio/WorkerClient.h"
#include "core/Config.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "library/MediaTypes.h"
#include "ui/Anim.h"

#include <windows.h>

#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace app::intros {

namespace {

// The windows that are fingerprinted are audio/IntroDecode.h's. The credits are in the last 10 minutes
// and the last half (the shared opening is not them). They run longer than an intro, so the shared
// stretch may be too.
constexpr double kCreditsMin = 20, kCreditsMax = 300;
constexpr size_t kMaxEntries = 4000;
constexpr double kHealthyMs = 10000;  // playback without a stall before a scan starts

// Reading ten minutes of two episodes over the network would compete with the playing one.
bool OnNetwork(std::wstring_view p) {
    if (p.starts_with(LR"(\\?\)") && !p.substr(4).starts_with(LR"(UNC\)")) p.remove_prefix(4);
    if (p.starts_with(LR"(\\)")) return true;
    if (p.size() < 2 || p[1] != L':') return false;
    const wchar_t root[] = {p[0], L':', L'\\', 0};
    return GetDriveTypeW(root) == DRIVE_REMOTE;
}

enum class Kind { Intro, Credits };

struct Result {
    bool done = false;  // compared with a neighbour: found or not
    bool found = false;
    Range range;
};

struct Entry {
    std::wstring path;
    uint64_t size = 0;
    bool persist = true;
    Result intro, credits;
    Result& Of(Kind k) { return k == Kind::Intro ? intro : credits; }
    const Result& Of(Kind k) const { return k == Kind::Intro ? intro : credits; }
};

uint64_t FileSize(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(library::LongPath(path).c_str(), GetFileExInfoStandard, &a)) return 0;
    return (static_cast<uint64_t>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
}

class Finder {
public:
    ~Finder() {
        {
            std::lock_guard lock(mu_);
            quit_ = true;
        }
        wake_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    void Load() {
        std::string text;
        if (!json::ReadFileUtf8(DataFilePath(L"intros.json"), &text)) return;
        const auto doc = json::Parse(text);
        if (!doc) return;
        std::lock_guard lock(mu_);
        if (const json::Value* files = doc->Find("files"))
            for (const json::Value& v : files->AsArray()) {
                Entry e;
                e.path = v.GetWString("path");
                e.size = static_cast<uint64_t>(v.GetNumber("size"));
                // A kind that was never compared has neither key. Files written before the credits
                // existed carry the intro's keys only: their credits get looked at once.
                auto read = [&v](Result& r, const char* none, const char* start, const char* end) {
                    if (!v.Find(none) && !v.Find(start)) return;
                    r.found = !v.GetBool(none);
                    r.range = {v.GetNumber(start), v.GetNumber(end)};
                    r.done = !r.found || r.range.end > r.range.start;
                };
                read(e.intro, "none", "start", "end");
                read(e.credits, "cnone", "cstart", "cend");
                if (!e.path.empty()) store_[library::PathKey(e.path)] = std::move(e);
            }
    }

    std::optional<Range> Find(const std::wstring& path, Kind kind) {
        const std::wstring key = library::PathKey(path);
        std::lock_guard lock(mu_);
        if (const auto it = store_.find(key); it != store_.end()) {
            // Once a session, the file is checked for being the one the result is of.
            if (!checked_.count(key)) {
                checked_.insert(key);
                if (it->second.size != FileSize(path)) {
                    store_.erase(it);
                    Request(path, key, kind);
                    return std::nullopt;
                }
            }
            const Result& r = it->second.Of(kind);
            if (r.done) return r.found ? std::optional<Range>(r.range) : std::nullopt;
        }
        Request(path, key, kind);
        return std::nullopt;
    }

    void Clear() {
        {
            std::lock_guard lock(mu_);
            jobs_.clear();
            store_.clear();
            asked_.clear();
            checked_.clear();
            watched_.clear();
            healthySince_ = 0;
            clearPrints_ = true;
        }
        DeleteFileW(DataFilePath(L"intros.json").c_str());
    }

private:
    struct Job {
        std::wstring path;
        bool persist = true;
        Kind kind = Kind::Intro;
        bool useWorker = true;  // performance.backgroundWorker when it was asked
    };

    // A fingerprint and where it starts in its file: the opening's at 0, the credits' late.
    struct Timed {
        std::shared_ptr<audio::intro::Print> print;
        double offset = 0;
    };

    // The playing episode has run two minutes without a stall, or is paused: the scan won't hold
    // up its start. UI thread; asked again and again as playback goes on (the skip button).
    bool GoodTimeToScan(const std::wstring& key) {
        const PlayerState& s = TheApp().player().State();
        const double now = ui::AnimFloat::Now();
        if (key != watched_ || s.buffering) {
            watched_ = key;
            healthySince_ = now;
        }
        return s.paused || now - healthySince_ >= kHealthyMs;
    }

    // UI thread, mu_ held: queue a comparison with a neighbouring episode, once a session.
    void Request(const std::wstring& path, const std::wstring& key, Kind kind) {
        if (!GoodTimeToScan(key) || OnNetwork(path)) return;
        if (!asked_.insert(key + (kind == Kind::Intro ? L"|intro" : L"|credits")).second) return;
        const bool persist = TheApp().config().GetBool("privacy.saveHistory") && !TheApp().history().IsExcluded(path);
        jobs_.push_back({path, persist, kind, TheApp().config().GetBool("performance.backgroundWorker")});
        if (!worker_.joinable()) worker_ = std::thread([this] { Run(); });
        wake_.notify_all();
    }

    void Run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::unique_lock lock(mu_);
        for (;;) {
            wake_.wait(lock, [this] { return quit_ || !jobs_.empty(); });
            if (quit_) return;
            if (clearPrints_) {
                prints_.clear();
                clearPrints_ = false;
            }
            const Job job = jobs_.front();
            jobs_.pop_front();
            lock.unlock();
            Compare(job);
            lock.lock();
        }
    }

    // Worker: find neighbour off UI thread, then fingerprint both and save if allowed.
    void Compare(const Job& job) {
        const std::wstring& a = job.path;
        const std::vector<std::wstring> siblings = ListSiblingMedia(a);
        std::wstring b;
        if (const int next = episodes::FindNext(a, siblings); next >= 0) b = siblings[static_cast<size_t>(next)];
        if (b.empty())
            for (const std::wstring& s : siblings)
                if (episodes::IsNext(s, a)) {
                    b = s;
                    break;
                }
        if (b.empty()) return;
        const char* what = job.kind == Kind::Intro ? "intro" : "credits";
        Trace(job.kind == Kind::Intro ? "intro: compare" : "credits: compare");
        useWorker_ = job.useWorker;
        const Timed pa = PrintOf(a, job.kind), pb = pa.print ? PrintOf(b, job.kind) : Timed{};
        if (!pa.print || !pb.print) return;  // unreadable, or quitting: asked again next session
        const audio::intro::Shared s = job.kind == Kind::Intro
                                           ? audio::intro::FindShared(*pa.print, *pb.print)
                                           : audio::intro::FindShared(*pa.print, *pb.print, kCreditsMin, kCreditsMax);
        // Times in the file: a credits print starts partway into it.
        const Range ra{s.startA + pa.offset, s.endA + pa.offset}, rb{s.startB + pb.offset, s.endB + pb.offset};
        char line[200];
        snprintf(line, sizeof line, "%s: %.1f-%.1f s (and %.1f-%.1f s in the neighbour)", what, ra.start, ra.end,
                 rb.start, rb.end);
        Log(s.Length() > 0 ? std::string(line) : std::string(what) + ": none shared with the neighbour");
        {
            std::lock_guard lock(mu_);
            Put(a, job.kind, s.Length() > 0, ra, job.persist);
            if (s.Length() > 0) Put(b, job.kind, true, rb, job.persist);
        }
        if (job.persist) Save();
    }

    void Put(const std::wstring& path, Kind kind, bool found, Range r, bool persist) {  // mu_ held
        const std::wstring key = library::PathKey(path);
        if (store_.size() >= kMaxEntries && !store_.count(key)) store_.erase(store_.begin());
        const uint64_t size = FileSize(path);
        Entry& e = store_[key];
        if (e.path.empty() || e.size != size) e = Entry{path, size, persist, {}, {}};  // a replaced file: start over
        e.persist = persist;
        e.Of(kind) = {true, found, r};
        checked_.insert(key);
    }

    void Save() {
        json::Value files = json::Value::MakeArray();
        {
            std::lock_guard lock(mu_);
            for (const auto& [key, e] : store_) {
                if (!e.persist) continue;
                json::Value v = json::Value::MakeObject();
                v.Set("path", json::ToUtf8(e.path));
                v.Set("size", e.size);
                auto write = [&v](const Result& r, const char* none, const char* start, const char* end) {
                    if (!r.done) return;
                    if (r.found) {
                        v.Set(start, std::round(r.range.start * 10) / 10);
                        v.Set(end, std::round(r.range.end * 10) / 10);
                    } else {
                        v.Set(none, true);
                    }
                };
                write(e.intro, "none", "start", "end");
                write(e.credits, "cnone", "cstart", "cend");
                files.Push(std::move(v));
            }
        }
        json::Value doc = json::Value::MakeObject();
        doc.Set("version", 1);
        doc.Set("files", std::move(files));
        json::WriteFileAtomic(DataFilePath(L"intros.json"), json::Serialize(doc));
    }

    // Worker: the print of a file's opening (or last) minutes: made by the background worker process, so that
    // a file that crashes or hangs the decoder cannot take the player down; here only where none can start.
    bool Fingerprint(const std::wstring& path, Kind kind, audio::intro::Print* print, double* offset) {
        const audio::worker::Cancel quit = [this] {
            std::lock_guard lock(mu_);
            return quit_;
        };
        const bool credits = kind == Kind::Credits;
        if (useWorker_) {
            audio::worker::PrintDone done;
            if (helper_.Print(path, credits, quit, &done)) {
                if (!done.ok) return false;
                print->words = std::move(done.words);
                *offset = done.offset;
                return true;
            }
            useWorker_ = false;  // none can run here: the rest of the session is done here too
        }
        const std::vector<int16_t> pcm = audio::intro::DecodeWindow(TheApp().player().Api(), path, credits, quit, offset);
        if (pcm.empty()) return false;
        *print = audio::intro::Fingerprint(pcm.data(), pcm.size());
        return true;
    }

    // Worker: a file's print, from the last few made or decoded now.
    Timed PrintOf(const std::wstring& path, Kind kind) {
        const std::wstring key = library::PathKey(path) + (kind == Kind::Intro ? L"|intro" : L"|credits");
        for (const auto& [k, t] : prints_)
            if (k == key) return t;
        audio::intro::Print print;
        double offset = 0;
        if (!Fingerprint(path, kind, &print, &offset)) return {};
        Timed t{std::make_shared<audio::intro::Print>(std::move(print)), offset};
        prints_.push_back({key, t});
        if (prints_.size() > 6) prints_.pop_front();
        return t;
    }

    std::mutex mu_;
    std::condition_variable wake_;
    bool quit_ = false;
    bool clearPrints_ = false;
    std::thread worker_;
    std::deque<Job> jobs_;
    std::map<std::wstring, Entry> store_;       // PathKey -> result
    std::set<std::wstring> asked_, checked_;    // this session: compared / size verified
    std::wstring watched_;                      // GoodTimeToScan: the file and since when
    double healthySince_ = 0;
    std::deque<std::pair<std::wstring, Timed>> prints_;  // worker only
    audio::worker::Client helper_;                       // worker only: the process starts with its first job
    bool useWorker_ = true;                              // worker only
};

std::unique_ptr<Finder> g_finder;

Finder& TheFinder() {
    if (!g_finder) g_finder = std::make_unique<Finder>();
    return *g_finder;
}

bool On() {
    return TheApp().config().GetBool("playback.findIntros");
}

}  // namespace

void Init() {
    TheFinder().Load();
}

void Shutdown() {
    g_finder.reset();  // the worker notices within 0.2 s and closes its mpv
}

void Clear() {
    if (g_finder) g_finder->Clear();
    else DeleteFileW(DataFilePath(L"intros.json").c_str());
}

namespace {

std::optional<Range> FindKind(const std::wstring& path, Kind kind) {
    if (!g_finder || !On() || path.empty() || path.find(L"://") != std::wstring::npos) return std::nullopt;
    if (!episodes::Parse(path).Valid()) return std::nullopt;
    return TheFinder().Find(path, kind);
}

}  // namespace

std::optional<Range> Find(const std::wstring& path) {
    return FindKind(path, Kind::Intro);
}

std::optional<Range> FindCredits(const std::wstring& path) {
    return FindKind(path, Kind::Credits);
}

}  // namespace app::intros
