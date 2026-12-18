#include "MediaLibrary.h"

#include "ExitWait.h"
#include "TagReader.h"
#include "../core/Json.h"
#include "../core/Paths.h"

#include <objbase.h>
#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <cwctype>
#include <thread>
#include <unordered_set>

namespace library {

namespace {

using Clock = std::chrono::steady_clock;

constexpr double kInlineMetadataMs = 3.0;  // per file; above this the metadata pass runs after a first publish
constexpr int kProbeFiles = 8;
constexpr double kInlineMetadataTotalMs = 300;  // estimated rest of the pass; above it, publish first
// A slow first scan shows and saves what it has read this often: each time copies the snapshot and rewrites
// the whole cache.
constexpr auto kProgressInterval = std::chrono::seconds(30);
constexpr size_t kMetadataChunk = 192;  // files read in parallel between progress checks
constexpr int kCacheVersion = 5;        // library-cache.json format, see LoadCache
// A scan still running after this tells the window once (pages then follow its progress); quicker
// scans post nothing but their result.
constexpr double kAnnounceMs = 400;
// An inline metadata pass (one publish at the end) that runs longer than this publishes what it
// has and continues as a second pass: the files show while slow ones are read.
constexpr double kInlineLimitMs = 1000;


double MsSince(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

bool NaturalLess(const std::wstring& a, const std::wstring& b) {
    return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
}

std::wstring Join(const std::wstring& dir, const wchar_t* name) {
    std::wstring out = dir;
    if (!out.empty() && out.back() != L'\\') out += L'\\';
    out += name;
    return out;
}

// --- Enumeration --------------------------------------------------------------------------

struct TempFolder {
    std::wstring path;
    std::wstring name;
    std::vector<std::unique_ptr<TempFolder>> children;
    std::vector<MediaItem> items;
};

bool IsFolder(const std::wstring& path) {
    const DWORD attr = GetFileAttributesW(LongPath(path).c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsCloudOnly(DWORD attr) {
    return (attr & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0;
}

// `failed`: folders whose listing broke off (a share that dropped, a folder without access): what they
// hold is not known, which is not "nothing".
void Enumerate(TempFolder& node, const ScanOptions& opt, const std::atomic<bool>& cancel, ScanStats& stats,
               std::atomic<size_t>& found, const std::function<void()>& tick, std::vector<std::wstring>& failed) {
    tick();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(LongPath(Join(node.path, L"*")).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch,
                                nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
        // An empty drive root has no "." entry and answers "not found".
        if (GetLastError() != ERROR_FILE_NOT_FOUND) failed.push_back(node.path);
        return;
    }
    do {
        if (cancel.load(std::memory_order_relaxed)) break;
        const wchar_t* name = fd.cFileName;
        if (name[0] == L'.' && (name[1] == 0 || (name[1] == L'.' && name[2] == 0))) continue;
        DWORD attr = fd.dwFileAttributes;
        if (!opt.includeHidden && (attr & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;

        if (attr & FILE_ATTRIBUTE_DIRECTORY) {
            if (attr & FILE_ATTRIBUTE_REPARSE_POINT) continue;  // junctions / symlinks: avoid loops
            auto child = std::make_unique<TempFolder>();
            child->path = Join(node.path, name);
            child->name = name;
            const size_t failedBefore = failed.size();
            Enumerate(*child, opt, cancel, stats, found, tick, failed);
            // A folder that failed stays in the tree for now: the cache may know what is in it.
            if (!child->items.empty() || !child->children.empty() || failed.size() > failedBefore) {
                ++stats.folders;
                node.children.push_back(std::move(child));
            }
            continue;
        }

        MediaKind kind = KindOf(name);
        if (!opt.Wants(kind)) continue;
        MediaItem it;
        it.path = Join(node.path, name);
        it.name = StemOf(name);
        it.folder = node.path;
        it.kind = kind;
        it.size = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        it.mtime = FileTimeToUnixMs((static_cast<uint64_t>(fd.ftLastWriteTime.dwHighDateTime) << 32) |
                                    fd.ftLastWriteTime.dwLowDateTime);
        it.offline = it.cloud = IsCloudOnly(attr);
        node.items.push_back(std::move(it));
        ++stats.files;
        found.fetch_add(1, std::memory_order_relaxed);
    } while (FindNextFileW(h, &fd));
    if (!cancel && GetLastError() != ERROR_NO_MORE_FILES) failed.push_back(node.path);
    FindClose(h);
}

// Folders without media are left out (one that failed and has nothing in the cache).
bool HasItems(const TempFolder& t) {
    return !t.items.empty() || std::any_of(t.children.begin(), t.children.end(),
                                           [](const auto& child) { return HasItems(*child); });
}

int Flatten(TempFolder& t, int parent, Snapshot& s) {
    std::erase_if(t.children, [](const auto& child) { return !HasItems(*child); });
    int index = static_cast<int>(s.folders.size());
    s.folders.emplace_back();
    s.folders[index].path = t.path;
    s.folders[index].name = t.name;
    s.folders[index].parent = parent;

    std::sort(t.items.begin(), t.items.end(),
              [](const MediaItem& a, const MediaItem& b) { return NaturalLess(a.name, b.name); });
    for (MediaItem& it : t.items) {
        FolderNode& f = s.folders[index];
        (it.kind == MediaKind::Video ? f.videos : f.audios)++;
        f.items.push_back(static_cast<int>(s.items.size()));
        s.items.push_back(std::move(it));
    }

    std::sort(t.children.begin(), t.children.end(),
              [](const auto& a, const auto& b) { return NaturalLess(a->name, b->name); });
    uint32_t totalV = s.folders[index].videos, totalA = s.folders[index].audios;
    for (auto& child : t.children) {
        int c = Flatten(*child, index, s);  // may reallocate s.folders: index, don't hold references
        s.folders[index].children.push_back(c);
        totalV += s.folders[c].totalVideos;
        totalA += s.folders[c].totalAudios;
    }
    s.folders[index].totalVideos = totalV;
    s.folders[index].totalAudios = totalA;
    return index;
}

void FillSearchKey(MediaItem& it) {
    std::wstring text = it.name;
    for (const std::wstring* tag : {&it.title, &it.artist, &it.album, &it.genre}) {
        if (tag->empty()) continue;
        text += L'\n';
        text += *tag;
    }
    it.searchKey = SearchFold(text);
}

// --- Metadata -----------------------------------------------------------------------------

std::wstring PropString(IPropertyStore* store, REFPROPERTYKEY key) {
    PROPVARIANT v;
    PropVariantInit(&v);
    std::wstring out;
    if (SUCCEEDED(store->GetValue(key, &v)) && v.vt != VT_EMPTY) {
        PWSTR s = nullptr;
        if (SUCCEEDED(PropVariantToStringAlloc(v, &s)) && s) {  // vectors are joined with "; "
            out = s;
            CoTaskMemFree(s);
        }
    }
    PropVariantClear(&v);
    return out;
}

// Windows reads the length of every intact MP4/MOV; none means the index (moov) is missing.
bool LengthAlwaysKnown(const std::wstring& path) {
    const wchar_t* ext = PathFindExtensionW(path.c_str());
    for (const wchar_t* e : {L".mp4", L".m4v", L".mov", L".m4a"})
        if (_wcsicmp(ext, e) == 0) return true;
    return false;
}

void FirstGenre(std::wstring& genre) {
    if (const size_t semi = genre.find(L';'); semi != std::wstring::npos) genre.resize(semi);
    while (!genre.empty() && iswspace(genre.back())) genre.pop_back();
}

// The Windows property system: formats TagReader doesn't cover, and durations it couldn't get.
// Fills only what is still empty.
void ReadShellMetadata(MediaItem& it, bool headRead) {
    IPropertyStore* store = nullptr;
    if (FAILED(SHGetPropertyStoreFromParsingName(it.path.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(&store)))) {
        // The MP4 handler refuses files whose index is cut off (an interrupted download). The shell opens
        // no long path at all, which says nothing about the file.
        if (headRead && LengthAlwaysKnown(it.path) && it.path.size() < MAX_PATH) it.damaged = true;
        return;
    }
    PROPVARIANT v;
    PropVariantInit(&v);
    if (!(it.duration > 0) && SUCCEEDED(store->GetValue(PKEY_Media_Duration, &v)) && v.vt == VT_UI8)
        it.duration = static_cast<double>(v.uhVal.QuadPart) / 1e7;  // 100 ns units
    PropVariantClear(&v);
    if (headRead && !(it.duration > 0) && LengthAlwaysKnown(it.path)) it.damaged = true;
    if (it.kind == MediaKind::Audio) {
        auto text = [&](std::wstring& field, REFPROPERTYKEY key) {
            if (field.empty()) field = PropString(store, key);
        };
        text(it.title, PKEY_Title);
        text(it.artist, PKEY_Music_Artist);
        text(it.album, PKEY_Music_AlbumTitle);
        text(it.albumArtist, PKEY_Music_AlbumArtist);
        PROPVARIANT n;
        PropVariantInit(&n);
        if (it.track <= 0 && SUCCEEDED(store->GetValue(PKEY_Music_TrackNumber, &n)) && n.vt == VT_UI4)
            it.track = static_cast<int>(n.ulVal);
        PropVariantClear(&n);
        if (it.year <= 0 && SUCCEEDED(store->GetValue(PKEY_Media_Year, &n)) && n.vt == VT_UI4) it.year = static_cast<int>(n.ulVal);
        PropVariantClear(&n);
        if (it.disc <= 0 && SUCCEEDED(store->GetValue(PKEY_Music_DiscNumber, &n)) && n.vt == VT_UI4)
            it.disc = static_cast<int>(n.ulVal);
        PropVariantClear(&n);
        // The MP3 handler leaves DiscNumber empty and exposes ID3 TPOS only as PartOfSet ("2/2").
        if (it.disc <= 0) it.disc = ParseDiscNumber(PropString(store, PKEY_Music_PartOfSet));
        // Genres are read here, with the other tags, so the Genres page never reads files itself.
        if (it.genre.empty()) {
            it.genre = PropString(store, PKEY_Music_Genre);
            FirstGenre(it.genre);
        }
    }
    store->Release();
}

void ReadMetadata(MediaItem& it) {
    if (it.offline) return;  // reading would download the file from the cloud
    bool headRead = false;
    {
        FileSource file(it.path);
        headRead = file.Ok();  // false when it can't be opened (locked, gone)
        if (headRead) {
            unsigned char head[16];
            const size_t got = file.Read(0, head, sizeof(head));
            // A header that doesn't fit the extension is damage only when it is no media at all:
            // mpv sniffs the content, so an MP3 named .mkv plays. Such a file has nothing for the
            // property system to read either.
            it.damaged = !HeaderMatchesExtension(it.path, head, got) && !HeaderLooksLikeMedia(head, got);
            if (it.damaged) return;
        }
        TagInfo t;
        TagOptions o;
        o.tags = it.kind == MediaKind::Audio;
        if (headRead && ReadTags(file, &t, o)) {
            if (t.damaged && LengthAlwaysKnown(it.path)) {  // an MP4 without its index
                it.damaged = true;
                return;
            }
            it.duration = t.duration;
            if (o.tags) {
                it.title = std::move(t.title);
                it.artist = std::move(t.artist);
                it.album = std::move(t.album);
                it.albumArtist = std::move(t.albumArtist);
                it.genre = std::move(t.genre);
                FirstGenre(it.genre);
                it.track = t.track;
                it.year = t.year;
                it.disc = t.disc;
            }
            // Matroska gives only the length: a .mka song still asks the property system for its tags.
            if (it.duration > 0 && !(t.format == TagFormat::Matroska && o.tags)) return;
        }
    }
    ReadShellMetadata(it, headRead);
}

struct CacheEntry {
    std::wstring path;
    uint64_t size = 0;
    int64_t mtime = 0;
    double duration = 0;
    std::wstring title, artist, album, albumArtist, genre;
    int track = 0, year = 0, disc = 0;
    bool damaged = false;
    int64_t firstSeen = 0;
    bool stale = false;  // an older format: only firstSeen is kept, the tags are read again
    bool cloud = false;  // a cloud placeholder when last listed
};

struct Cache {
    std::unordered_map<std::wstring, CacheEntry> entries;  // by PathKey
    bool cloudKnown = false;  // written with the cloud-only flags (caches from before have none)
};

Cache LoadCache() {
    Cache cache;
    std::string text;
    if (!json::ReadFileUtf8(DataFilePath(L"library-cache.json"), &text)) return cache;
    std::optional<json::Value> doc = json::Parse(text);
    // Version 2 added track numbers and years, 3 disc numbers and the damaged flag, 4 genres and
    // the MP3 disc number (PartOfSet), 5 album artists, first-seen times and Moonbow's own tag
    // reader. Older caches are read again from the files; a version 4 cache still says which
    // files were already known, so an upgrade doesn't make every file "new".
    const int64_t version = doc ? doc->GetInt("version") : 0;
    if (version < 4) return cache;
    const json::Value* items = doc->Find("items");
    if (!items) return cache;
    cache.cloudKnown = doc->GetBool("cloudFlags");
    for (const json::Value& e : items->AsArray()) {
        CacheEntry c;
        c.path = e.GetWString("p");
        c.size = static_cast<uint64_t>(e.GetInt("s"));
        c.mtime = e.GetInt("m");
        c.duration = e.GetNumber("d");
        c.title = e.GetWString("t");
        c.artist = e.GetWString("a");
        c.album = e.GetWString("l");
        c.genre = e.GetWString("g");
        c.track = static_cast<int>(e.GetInt("n"));
        c.year = static_cast<int>(e.GetInt("y"));
        c.disc = static_cast<int>(e.GetInt("k"));
        c.damaged = e.GetBool("b");
        c.albumArtist = e.GetWString("aa");
        c.firstSeen = e.GetInt("f");
        c.stale = version < kCacheVersion || e.GetBool("o");
        c.cloud = e.GetBool("c");
        cache.entries.emplace(PathKey(c.path), std::move(c));
    }
    return cache;
}

// Property handlers are mostly CPU-bound parsers: a few threads cut a first scan several
// times, and the rest of the machine (playback, the UI) keeps priority over them.
int MetadataThreads() {
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    return static_cast<int>(std::clamp(cores / 2, 1u, 4u));
}

// An item's metadata and search key. One broken file must not end the scan, let alone the app: the
// scan threads have nothing above them to catch an exception.
void ReadItem(MediaItem& it) {
    try {
        ReadMetadata(it);
    } catch (...) {
    }
    FillSearchKey(it);
}

// Reads metadata for items[pending[first..last)] on `threads` worker threads.
void ReadMetadataParallel(Snapshot& snap, const std::vector<size_t>& pending, size_t first, size_t last, int threads,
                          const std::atomic<bool>& cancel, std::atomic<size_t>& progress) {
    std::atomic<size_t> next{first};
    auto work = [&] {
        HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED | COINIT_DISABLE_OLE1DDE);
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
        for (size_t i; !cancel && (i = next++) < last;) {
            ReadItem(snap.items[pending[i]]);
            progress.fetch_add(1, std::memory_order_relaxed);
        }
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
        if (SUCCEEDED(com)) CoUninitialize();
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) {
        try {
            pool.emplace_back(work);
        } catch (...) {
            break;
        }
    }
    work();
    for (std::thread& t : pool) t.join();
}

// The tags a cache entry has (not one from an older format: those are read again).
void TakeTags(MediaItem& it, CacheEntry c) {
    if (c.stale) return;
    it.duration = c.duration;
    it.title = std::move(c.title);
    it.artist = std::move(c.artist);
    it.album = std::move(c.album);
    it.albumArtist = std::move(c.albumArtist);
    it.genre = std::move(c.genre);
    it.track = c.track;
    it.year = c.year;
    it.disc = c.disc;
    it.damaged = c.damaged;
}

using FolderMap = std::unordered_map<std::wstring, TempFolder*>;  // PathKey -> folder of a tree

void MapFolders(TempFolder& node, FolderMap& out) {
    out.emplace(PathKey(node.path), &node);
    for (auto& child : node.children) MapFolders(*child, out);
}

// Adds a cached file below `root`, making the folders on the way (`folders`: the tree's, MapFolders).
void AddCachedItem(TempFolder& root, const CacheEntry& c, FolderMap& folders) {
    const size_t start = root.path.size() + (root.path.back() == L'\\' ? 0 : 1);
    const MediaKind kind = KindOf(c.path);
    if (c.path.size() <= start || kind == MediaKind::Other) return;
    TempFolder* node = &root;
    for (size_t at = start, slash; (slash = c.path.find(L'\\', at)) != std::wstring::npos; at = slash + 1) {
        const std::wstring path = c.path.substr(0, slash);
        const auto [it, added] = folders.try_emplace(PathKey(path), nullptr);
        if (added) {
            node->children.push_back(std::make_unique<TempFolder>());
            node->children.back()->path = path;
            node->children.back()->name = c.path.substr(at, slash - at);
            it->second = node->children.back().get();
        }
        node = it->second;
    }
    MediaItem it;
    it.path = c.path;
    it.name = StemOf(c.path);
    it.folder = node->path;
    it.kind = kind;
    it.size = c.size;
    it.mtime = c.mtime;
    it.cloud = c.cloud;
    it.offline = true;
    node->items.push_back(std::move(it));
}

std::wstring FolderPrefix(const std::wstring& folder) {
    std::wstring key = PathKey(folder);
    if (key.empty() || key.back() != L'\\') key += L'\\';
    return key;
}

// A root that is not reachable (a USB disk unplugged, a renamed folder) keeps the files the cache knows
// under it, as offline items: the library doesn't look wiped, and the tags are there when the drive comes
// back.
void AddCachedRoot(TempFolder& root, const Cache& cache) {
    const std::wstring prefix = FolderPrefix(root.path);
    FolderMap folders;
    MapFolders(root, folders);
    for (const auto& [key, entry] : cache.entries)
        if (key.starts_with(prefix)) AddCachedItem(root, entry, folders);
}

void CollectKeys(const TempFolder& node, std::unordered_set<std::wstring>& out) {
    for (const MediaItem& it : node.items) out.insert(PathKey(it.path));
    for (const auto& child : node.children) CollectKeys(*child, out);
}

// Under folders whose listing failed, the files the cache knows and the listing didn't give stay, offline:
// dropped now, they would come back as "new".
void KeepUnlisted(TempFolder& root, const Cache& cache, const std::vector<std::wstring>& failed) {
    std::unordered_set<std::wstring> broken, listed;
    for (const std::wstring& f : failed) {
        std::wstring key = FolderPrefix(f);
        key.pop_back();  // "D:\" -> "D:"
        broken.insert(std::move(key));
    }
    CollectKeys(root, listed);
    const std::wstring prefix = FolderPrefix(root.path);
    FolderMap folders;
    MapFolders(root, folders);
    for (const auto& [key, entry] : cache.entries) {
        if (!key.starts_with(prefix) || listed.count(key)) continue;
        for (size_t slash = key.rfind(L'\\'); slash != std::wstring::npos && slash + 1 >= prefix.size();
             slash = slash ? key.rfind(L'\\', slash - 1) : std::wstring::npos)
            if (broken.count(key.substr(0, slash))) {
                AddCachedItem(root, entry, folders);
                break;
            }
    }
}

TempFolder RootFolder(const std::wstring& root) {
    TempFolder t;
    t.path = root;
    t.name = FileNameOf(root);
    if (t.name.empty() || (root.size() == 3 && root[1] == L':')) t.name = root;  // "D:\"
    return t;
}

// What the library showed after the last scan, without walking the folders: the cache's files under the
// current roots (a removed root's are left out), offline under a root that isn't reachable. Null when
// cancelled. `checkCloud`: a cache from before the cloud flags, so each file's attributes say which are
// cloud-only (a thumbnail of one would download it).
std::shared_ptr<Snapshot> CachedSnapshot(uint64_t generation, const std::vector<std::wstring>& roots,
                                         const ScanOptions& options, const Cache& cache, bool checkCloud,
                                         const std::atomic<bool>& cancel) {
    auto snap = std::make_shared<Snapshot>();
    snap->generation = generation;
    snap->roots = roots;
    std::vector<std::wstring> reachable;  // FolderPrefix of the roots that are there
    for (const std::wstring& root : roots) {
        if (cancel) return nullptr;
        TempFolder t = RootFolder(root);
        if (IsFolder(root))
            reachable.push_back(FolderPrefix(root));
        else
            snap->missingRoots.push_back(root);
        AddCachedRoot(t, cache);
        if (HasItems(t)) Flatten(t, -1, *snap);
    }
    for (MediaItem& it : snap->items) {
        if (cancel) return nullptr;
        const std::wstring key = PathKey(it.path);
        const bool there = std::any_of(reachable.begin(), reachable.end(),
                                       [&](const std::wstring& prefix) { return key.starts_with(prefix); });
        if (there && checkCloud) {
            const DWORD attr = GetFileAttributesW(LongPath(it.path).c_str());
            it.cloud = attr != INVALID_FILE_ATTRIBUTES && IsCloudOnly(attr);
            it.offline = attr == INVALID_FILE_ATTRIBUTES || it.cloud;
        } else {
            it.offline = !there || it.cloud;
        }
        if (const auto c = cache.entries.find(key); c != cache.entries.end()) {
            it.firstSeen = c->second.firstSeen;
            if (options.readMetadata) TakeTags(it, c->second);
        }
        FillSearchKey(it);
        snap->newestFirstSeen = std::max(snap->newestFirstSeen, it.firstSeen);
    }
    snap->stats.files = snap->items.size();
    snap->stats.folders = snap->folders.size();
    snap->BuildIndex();
    return snap;
}

// `unread` (by item index): files whose metadata is not read yet (still queued, or cloud-only)
// are written as stale entries: only their first-seen time is kept, so they don't turn "new"
// again, and the tags are read on a later scan. `keep` (a scan with tag reading off): an unchanged
// file keeps its old entry, tags and all. `parked`: the entries of a kind that is switched off.
void SaveCache(const Snapshot& s, const std::vector<char>& unread, const Cache* keep, const Cache& parked) {
    json::Value items = json::Value::MakeArray();
    items.MutArray().reserve(s.items.size());
    auto add = [&](const std::wstring& path, const CacheEntry& c) {
        json::Value e = json::Value::MakeObject();
        e.Set("p", json::ToUtf8(path));
        e.Set("s", c.size);
        e.Set("m", c.mtime);
        if (c.duration > 0) e.Set("d", c.duration);
        if (!c.title.empty()) e.Set("t", json::ToUtf8(c.title));
        if (!c.artist.empty()) e.Set("a", json::ToUtf8(c.artist));
        if (!c.album.empty()) e.Set("l", json::ToUtf8(c.album));
        if (!c.albumArtist.empty()) e.Set("aa", json::ToUtf8(c.albumArtist));
        if (!c.genre.empty()) e.Set("g", json::ToUtf8(c.genre));
        if (c.track > 0) e.Set("n", c.track);
        if (c.year > 0) e.Set("y", c.year);
        if (c.disc > 0) e.Set("k", c.disc);
        if (c.damaged) e.Set("b", true);
        if (c.firstSeen > 0) e.Set("f", c.firstSeen);
        if (c.stale) e.Set("o", true);  // tags not read yet (or from an older format)
        if (c.cloud) e.Set("c", true);
        items.Push(std::move(e));
    };
    for (size_t i = 0; i < s.items.size(); ++i) {
        const MediaItem& it = s.items[i];
        if (unread[i]) {
            if (keep) {
                const auto old = keep->entries.find(PathKey(it.path));
                if (old != keep->entries.end() && old->second.size == it.size && old->second.mtime == it.mtime) {
                    CacheEntry c = old->second;
                    c.cloud = it.cloud;
                    add(it.path, c);
                    continue;
                }
            }
            CacheEntry stale;
            stale.size = it.size;
            stale.mtime = it.mtime;
            stale.firstSeen = it.firstSeen;
            stale.stale = true;
            stale.cloud = it.cloud;
            add(it.path, stale);
            continue;
        }
        add(it.path, {it.path, it.size, it.mtime, it.duration, it.title, it.artist, it.album, it.albumArtist, it.genre,
                      it.track, it.year, it.disc, it.damaged, it.firstSeen, false, it.cloud});
    }
    for (const auto& [key, c] : parked.entries) add(c.path, c);
    json::Value doc = json::Value::MakeObject();
    doc.Set("version", kCacheVersion);
    doc.Set("cloudFlags", true);
    doc.Set("items", std::move(items));
    json::WriteFileAtomic(DataFilePath(L"library-cache.json"), json::Serialize(doc));
}

}  // namespace

// --- Snapshot -----------------------------------------------------------------------------------

void Snapshot::BuildIndex() {
    folderIndex_.clear();
    itemIndex_.clear();
    folderIndex_.reserve(folders.size());
    itemIndex_.reserve(items.size());
    for (size_t i = 0; i < folders.size(); ++i) folderIndex_.emplace(PathKey(folders[i].path), static_cast<int>(i));
    for (size_t i = 0; i < items.size(); ++i) itemIndex_.emplace(PathKey(items[i].path), static_cast<int>(i));
}

int Snapshot::FindFolder(std::wstring_view path) const {
    auto it = folderIndex_.find(PathKey(path));
    return it == folderIndex_.end() ? -1 : it->second;
}

const FolderNode* Snapshot::Folder(std::wstring_view path) const {
    int i = FindFolder(path);
    return i < 0 ? nullptr : &folders[static_cast<size_t>(i)];
}

const MediaItem* Snapshot::FindItem(std::wstring_view path) const {
    auto it = itemIndex_.find(PathKey(path));
    return it == itemIndex_.end() ? nullptr : &items[static_cast<size_t>(it->second)];
}

std::vector<const FolderNode*> Snapshot::Roots() const {
    std::vector<const FolderNode*> out;
    for (const FolderNode& f : folders)
        if (f.parent < 0) out.push_back(&f);
    return out;
}

std::vector<const FolderNode*> Snapshot::Children(std::wstring_view folder) const {
    std::vector<const FolderNode*> out;
    const FolderNode* f = Folder(folder);
    if (!f) return out;
    for (int c : f->children) out.push_back(&folders[static_cast<size_t>(c)]);
    return out;
}

void Snapshot::CollectItems(int folder, bool recursive, std::vector<const MediaItem*>& out) const {
    const FolderNode& f = folders[static_cast<size_t>(folder)];
    for (int i : f.items) out.push_back(&items[static_cast<size_t>(i)]);
    if (recursive)
        for (int c : f.children) CollectItems(c, true, out);
}

std::vector<const MediaItem*> Snapshot::ItemsIn(std::wstring_view folder, bool recursive) const {
    std::vector<const MediaItem*> out;
    int f = FindFolder(folder);
    if (f >= 0) CollectItems(f, recursive, out);
    return out;
}

std::vector<const MediaItem*> Snapshot::Videos() const {
    std::vector<const MediaItem*> out;
    for (const MediaItem& it : items)
        if (it.kind == MediaKind::Video) out.push_back(&it);
    return out;
}

std::vector<Show> GroupShows(const std::vector<const MediaItem*>& videos, std::vector<const MediaItem*>* movies) {
    std::vector<Show> shows;
    std::unordered_map<std::wstring, size_t> index;  // key -> shows
    for (const MediaItem* m : videos) {
        EpisodeInfo ep;
        if (!ParseEpisodePath(m->path, &ep)) {
            if (movies) movies->push_back(m);
            continue;
        }
        if (ep.show.empty()) ep.show = m->folder;  // a file in a drive's root
        std::wstring key = SearchFold(ep.show);
        auto [it, added] = index.try_emplace(key, shows.size());
        if (added) {
            std::wstring folder = ParentFolder(m->path);
            if (ParseSeasonFolder(FileNameOf(folder), nullptr) >= 0) folder = ParentFolder(folder);
            shows.push_back({ep.show, std::move(key), std::move(folder), {}});
        }
        shows[it->second].episodes.push_back({m, std::move(ep)});
    }
    for (Show& s : shows)
        std::stable_sort(s.episodes.begin(), s.episodes.end(), [](const Episode& a, const Episode& b) {
            if (a.info.season != b.info.season) return a.info.season < b.info.season;
            if (a.info.episode != b.info.episode) return a.info.episode < b.info.episode;
            return NaturalLess(a.item->path, b.item->path);
        });
    std::stable_sort(shows.begin(), shows.end(), [](const Show& a, const Show& b) { return NaturalLess(a.name, b.name); });
    return shows;
}

int NextUp(const std::vector<bool>& watched) {
    const auto last = std::find(watched.rbegin(), watched.rend(), true);
    const size_t after = static_cast<size_t>(watched.rend() - last);  // index after the last watched (0 = none)
    if (after < watched.size()) return static_cast<int>(after);
    const auto first = std::find(watched.begin(), watched.end(), false);
    return first == watched.end() ? -1 : static_cast<int>(first - watched.begin());
}

std::vector<const MediaItem*> Snapshot::Music() const {
    std::vector<const MediaItem*> out;
    for (const MediaItem& it : items)
        if (it.kind == MediaKind::Audio) out.push_back(&it);
    return out;
}

std::vector<const MediaItem*> Snapshot::Search(std::wstring_view query, MediaKind kind) const {
    std::vector<const MediaItem*> out;
    std::wstring q = SearchFold(query);
    for (const MediaItem& it : items) {
        if (kind != MediaKind::Other && it.kind != kind) continue;
        if (q.empty() || FoldedContains(it.searchKey, q)) out.push_back(&it);
    }
    return out;
}

void SortItems(std::vector<const MediaItem*>& items, SortKey key, bool descending) {
    auto byName = [](const MediaItem* a, const MediaItem* b) {
        int c = StrCmpLogicalW(a->DisplayTitle().c_str(), b->DisplayTitle().c_str());
        return c != 0 ? c < 0 : NaturalLess(a->path, b->path);
    };
    std::stable_sort(items.begin(), items.end(), [&](const MediaItem* a, const MediaItem* b) {
        switch (key) {
            case SortKey::Date:
                if (a->mtime != b->mtime) return descending ? a->mtime > b->mtime : a->mtime < b->mtime;
                break;
            case SortKey::Size:
                if (a->size != b->size) return descending ? a->size > b->size : a->size < b->size;
                break;
            case SortKey::Duration: {
                bool ua = a->duration <= 0, ub = b->duration <= 0;
                if (ua != ub) return ub;  // unknown durations go last in both directions
                if (a->duration != b->duration)
                    return descending ? a->duration > b->duration : a->duration < b->duration;
                break;
            }
            case SortKey::Name:
                return descending ? byName(b, a) : byName(a, b);
            case SortKey::Track: {
                const MediaItem* x = descending ? b : a;
                const MediaItem* y = descending ? a : b;
                if (x->album.empty() != y->album.empty()) return y->album.empty();  // untagged albums last
                const int c = StrCmpLogicalW(x->album.c_str(), y->album.c_str());
                if (c != 0) return c < 0;
                if (x->disc != y->disc) return x->disc < y->disc;
                if ((x->track > 0) != (y->track > 0)) return x->track > 0;  // numbered tracks first
                if (x->track != y->track) return x->track < y->track;
                return byName(x, y);
            }
        }
        return byName(a, b);
    });
}

void SortFileEntries(std::vector<FileEntry>& files, std::string_view order) {
    const bool desc = order.size() > 5 && order.substr(order.size() - 5) == ":desc";
    const std::string_view key = desc ? order.substr(0, order.size() - 5) : order;
    const uint64_t FileEntry::*field = key == "date"      ? &FileEntry::modified
                                       : key == "created" ? &FileEntry::created
                                       : key == "size"    ? &FileEntry::size
                                                          : nullptr;
    std::stable_sort(files.begin(), files.end(), [&](const FileEntry& a, const FileEntry& b) {
        const FileEntry& x = desc ? b : a;
        const FileEntry& y = desc ? a : b;
        if (field && x.*field != y.*field) return x.*field < y.*field;
        return NaturalLess(x.path, y.path);
    });
}

namespace {

bool IsLocalWatchableFolder(std::wstring_view path) {
    if (path.starts_with(LR"(\\?\)") && !path.substr(4).starts_with(LR"(UNC\)")) path.remove_prefix(4);
    if (path.starts_with(LR"(\\)")) return false;
    if (path.size() >= 2 && path[1] == L':') {
        const wchar_t root[] = {path[0], L':', L'\\', 0};
        const UINT type = GetDriveTypeW(root);
        return type != DRIVE_REMOTE && type != DRIVE_NO_ROOT_DIR;
    }
    return false;
}

bool HasRelevantWatchChange(const unsigned char* buf, DWORD bytes) {
    if (bytes == 0) return true;  // buffer overflow: play safe and rescan
    DWORD offset = 0;
    for (;;) {
        const auto* f = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buf + offset);
        const std::wstring_view name(f->FileName, f->FileNameLength / sizeof(wchar_t));
        const size_t slash = name.find_last_of(L"\\/");
        const std::wstring_view leaf = slash == std::wstring_view::npos ? name : name.substr(slash + 1);
        const size_t dot = leaf.rfind(L'.');
        if (dot == std::wstring_view::npos) return true;  // folder created, renamed or removed
        if (IsMediaPath(leaf)) return true;
        if (f->NextEntryOffset == 0 || offset + f->NextEntryOffset >= bytes) break;
        offset += f->NextEntryOffset;
    }
    return false;
}

struct WatchSlot {
    HANDLE dir = INVALID_HANDLE_VALUE;
    OVERLAPPED ov{};
    alignas(DWORD) unsigned char buf[16384]{};
    std::wstring root;
};

bool ArmWatchSlot(WatchSlot& s) {
    ResetEvent(s.ov.hEvent);
    constexpr DWORD kMask = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                            FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;
    return ReadDirectoryChangesW(s.dir, s.buf, sizeof(s.buf), TRUE, kMask, nullptr, &s.ov, nullptr) != FALSE;
}

}  // namespace

// --- MediaLibrary -------------------------------------------------------------------------------

MediaLibrary::MediaLibrary() = default;

MediaLibrary::~MediaLibrary() {
    StopWatcher();
    if (cancel_) *cancel_ = true;
    if (JoinWithin(thread_, kExitWaitMs)) return;
    // Stuck, most likely reading a dead share. A cache write already under way gets a little longer (it
    // goes to a temporary file, so a cut-off one changes nothing); then the scan is left behind with its
    // state, writes nothing more and ends with the process.
    {
        std::unique_lock lock(state_->saving, std::chrono::milliseconds(kExitWaitMs));
        state_->abandoned = true;
    }
    thread_.detach();
    state_.release();  // never freed: the thread may still use it
}

bool MediaLibrary::Load() {
    newSince_ = UnixMsNow();  // no record yet: only files found from now on are new
    readOnly_ = false;
    std::string text;
    if (!json::ReadFileUtf8(DataFilePath(L"library.json"), &text)) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return true;
        readOnly_ = true;  // locked by a backup or sync tool: saving now would drop the folder list
        return false;
    }
    std::optional<json::Value> doc = json::Parse(text);
    // Valid JSON of the wrong shape ("roots": "x") is as unreadable as broken JSON.
    const json::Value* list = doc && doc->IsObject() ? doc->Find("roots") : nullptr;
    if (!doc || !doc->IsObject() || (list && !list->IsArray())) {
        BackupCorruptFile(DataFilePath(L"library.json"));  // the next save would overwrite it
        return false;
    }
    std::vector<std::wstring> roots;
    if (list)
        for (const json::Value& r : list->AsArray())
            if (r.IsString() && !r.AsString().empty()) roots.push_back(NormalizePath(r.AsWString()));
    roots_ = std::move(roots);
    if (const int64_t seen = doc->GetInt("seen"); seen > 0) newSince_ = seenSaved_ = seen;
    RestartWatcher();
    return true;
}

bool MediaLibrary::Save() const {
    if (readOnly_) return false;
    json::Value doc = json::Value::MakeObject();
    doc.Set("version", 1);
    json::Value& roots = doc["roots"];
    roots = json::Value::MakeArray();
    for (const std::wstring& r : roots_) roots.Push(json::ToUtf8(r));
    if (seenSaved_ > 0) doc.Set("seen", seenSaved_);
    return json::WriteFileAtomic(DataFilePath(L"library.json"), json::Serialize(doc, true));
}

bool MediaLibrary::AddRoot(const std::wstring& folder) {
    std::wstring path = NormalizePath(folder);
    if (path.empty() || !IsFolder(path)) return false;
    std::wstring key = PathKey(path);
    auto inside = [](const std::wstring& child, const std::wstring& parent) {
        if (child.size() <= parent.size() || child.compare(0, parent.size(), parent) != 0) return false;
        return parent.back() == L'\\' || child[parent.size()] == L'\\';
    };
    for (const std::wstring& r : roots_) {
        std::wstring rk = PathKey(r);
        if (rk == key || inside(key, rk)) return false;  // already covered
    }
    std::vector<std::wstring> prev = roots_;
    // The new root may contain existing ones: they become redundant.
    std::erase_if(roots_, [&](const std::wstring& r) { return inside(PathKey(r), key); });
    roots_.push_back(path);
    if (!Save()) {
        roots_ = std::move(prev);
        return false;
    }
    RestartWatcher();
    return true;
}

bool MediaLibrary::RemoveRoot(const std::wstring& folder) {
    std::wstring key = PathKey(folder);
    std::vector<std::wstring> prev = roots_;
    std::erase_if(roots_, [&](const std::wstring& r) { return PathKey(r) == key; });
    if (roots_.size() == prev.size()) return false;
    if (!Save()) {
        roots_ = std::move(prev);
        return false;
    }
    RestartWatcher();
    return true;
}

bool MediaLibrary::RestoreRoot(const std::wstring& folder, size_t index) {
    const std::wstring key = PathKey(folder);
    for (const std::wstring& r : roots_)
        if (PathKey(r) == key) return false;
    std::vector<std::wstring> prev = roots_;
    roots_.insert(roots_.begin() + static_cast<ptrdiff_t>(std::min(index, roots_.size())), NormalizePath(folder));
    if (!Save()) {
        roots_ = std::move(prev);
        return false;
    }
    RestartWatcher();
    return true;
}

void MediaLibrary::SetRoots(std::vector<std::wstring> folders) {
    roots_.clear();
    for (const std::wstring& f : folders) AddRoot(f);
    Save();
    RestartWatcher();
}

void MediaLibrary::SetNotifyWindow(HWND hwnd, UINT msg) {
    state_->notifyMsg = msg;
    state_->notifyWnd = hwnd;
}

void MediaLibrary::SetWatchEnabled(bool enabled) {
    if (watchEnabled_ == enabled) return;
    watchEnabled_ = enabled;
    RestartWatcher();
}

void MediaLibrary::SetWatchNotify(HWND hwnd, UINT msg) {
    if (watchWnd_ == hwnd && watchMsg_ == msg) return;
    watchWnd_ = hwnd;
    watchMsg_ = msg;
    RestartWatcher();
}

void MediaLibrary::SetWatchCallbackForTests(std::function<void()> cb) {
    watchCb_ = std::move(cb);
    RestartWatcher();
}

void MediaLibrary::SetWatchDebounceForTests(DWORD ms) {
    watchDebounceMs_ = std::max<DWORD>(20, ms);
    RestartWatcher();
}

void MediaLibrary::StopWatcher() {
    if (watchStopEvent_) SetEvent(watchStopEvent_);
    if (watchThread_.joinable()) watchThread_.join();
    if (watchStopEvent_) {
        CloseHandle(watchStopEvent_);
        watchStopEvent_ = nullptr;
    }
}

void MediaLibrary::RestartWatcher() {
    StopWatcher();
    if (!watchEnabled_ || (!watchWnd_ && !watchCb_)) return;
    std::vector<std::wstring> localRoots;
    for (const std::wstring& r : roots_) {
        if (IsLocalWatchableFolder(r) && IsFolder(r) && localRoots.size() < MAXIMUM_WAIT_OBJECTS - 1)
            localRoots.push_back(r);
    }
    if (localRoots.empty()) return;
    watchStopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!watchStopEvent_) return;
    try {
        watchThread_ = std::thread(WatchThread, std::move(localRoots), watchWnd_, watchMsg_,
                                   watchCb_, watchDebounceMs_, watchStopEvent_);
    } catch (...) {
        CloseHandle(watchStopEvent_);
        watchStopEvent_ = nullptr;
    }
}

void MediaLibrary::WatchThread(std::vector<std::wstring> roots, HWND hwnd, UINT msg,
                               std::function<void()> cb, DWORD debounceMs, HANDLE stopEvent) {
    std::vector<std::unique_ptr<WatchSlot>> slots;
    std::vector<HANDLE> handles;
    handles.push_back(stopEvent);
    for (const std::wstring& root : roots) {
        auto s = std::make_unique<WatchSlot>();
        s->root = root;
        s->dir = CreateFileW(LongPath(root).c_str(), FILE_LIST_DIRECTORY,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (s->dir == INVALID_HANDLE_VALUE) continue;
        s->ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!s->ov.hEvent || !ArmWatchSlot(*s)) {
            if (s->ov.hEvent) CloseHandle(s->ov.hEvent);
            CloseHandle(s->dir);
            continue;
        }
        handles.push_back(s->ov.hEvent);
        slots.push_back(std::move(s));
    }
    if (!slots.empty()) {
        bool pending = false;
        ULONGLONG pendingAt = 0;
        for (;;) {
            DWORD waitMs = INFINITE;
            if (pending) {
                const ULONGLONG now = GetTickCount64();
                const ULONGLONG elapsed = now - pendingAt;
                if (elapsed >= debounceMs) {
                    pending = false;
                    if (WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0) {
                        if (hwnd) PostMessageW(hwnd, msg, 0, 0);
                        if (cb) cb();
                    }
                    continue;
                }
                waitMs = static_cast<DWORD>(debounceMs - elapsed);
            }
            const DWORD res = WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE, waitMs);
            if (res == WAIT_OBJECT_0 || res == WAIT_FAILED) break;
            if (res == WAIT_TIMEOUT) {
                pending = false;
                if (WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0) {
                    if (hwnd) PostMessageW(hwnd, msg, 0, 0);
                    if (cb) cb();
                }
                continue;
            }
            const DWORD slotIdx = res - (WAIT_OBJECT_0 + 1);
            if (slotIdx < slots.size()) {
                WatchSlot& s = *slots[slotIdx];
                DWORD bytes = 0;
                if (GetOverlappedResult(s.dir, &s.ov, &bytes, FALSE)) {
                    if (HasRelevantWatchChange(s.buf, bytes)) {
                        pending = true;
                        pendingAt = GetTickCount64();
                    }
                    if (!ArmWatchSlot(s)) ResetEvent(s.ov.hEvent);
                } else {
                    ResetEvent(s.ov.hEvent);
                }
            }
        }
    }
    for (auto& s : slots) {
        CancelIoEx(s->dir, &s->ov);
        DWORD ignored = 0;
        GetOverlappedResult(s->dir, &s->ov, &ignored, TRUE);
        CloseHandle(s->ov.hEvent);
        CloseHandle(s->dir);
    }
}

void MediaLibrary::MarkSeen() {
    // Writes only when the library holds files newer than the saved time: most views write nothing.
    if (Current()->newestFirstSeen <= seenSaved_) return;
    seenSaved_ = UnixMsNow();
    Save();
}

bool MediaLibrary::Scanning() const {
    return state_->scanning.load();
}

uint64_t MediaLibrary::Generation() const {
    return state_->generation.load();
}

ScanProgress MediaLibrary::Progress() const {
    ScanProgress p;
    p.scanning = state_->scanning.load();
    if (!p.scanning) return p;
    p.counting = state_->counting.load();
    p.done = state_->progressDone.load(std::memory_order_relaxed);
    p.total = state_->progressTotal.load(std::memory_order_relaxed);
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
    p.elapsedMs = static_cast<double>(now - state_->scanStartMs.load());
    return p;
}

std::shared_ptr<const Snapshot> MediaLibrary::Current() const {
    std::lock_guard lock(state_->mutex);
    return state_->current;
}

void MediaLibrary::Publish(State& state, std::shared_ptr<const Snapshot> snapshot) {
    uint64_t generation = snapshot->generation;
    bool complete = snapshot->complete;
    {
        std::lock_guard lock(state.mutex);
        state.current = std::move(snapshot);
    }
    // Before the message, so the UI sees a finished scan (unless a newer one has started).
    if (complete && generation == state.generation) state.scanning = false;
    HWND hwnd = state.notifyWnd.load();
    if (hwnd) PostMessageW(hwnd, state.notifyMsg.load(), complete ? 1 : 0, static_cast<LPARAM>(generation));
}

void MediaLibrary::Cancel() {
    if (cancel_) *cancel_ = true;
    if (thread_.joinable()) thread_.join();
    state_->scanning = false;
}

uint64_t MediaLibrary::Rescan() {
    return Start(false);
}

uint64_t MediaLibrary::ShowCached() {
    return Start(true);
}

uint64_t MediaLibrary::Start(bool cachedOnly) {
    // No join here: a scan of a sleeping NAS or USB disk can take seconds to notice the cancel.
    // The new thread waits for the old one (so publishes and cache writes stay in order).
    if (cancel_) *cancel_ = true;
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    cancel_ = cancel;
    auto previous = std::make_shared<std::thread>(std::move(thread_));
    State& state = *state_;
    const uint64_t generation = ++state.generation;
    state.scanStartMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
    state.counting = true;
    state.progressDone = state.progressTotal = 0;
    state.scanning = true;
    try {
        thread_ = std::thread(
            [&state, generation, roots = roots_, options = options_, cancel, previous, cachedOnly]() mutable {
                if (previous->joinable()) previous->join();
                ScanThread(state, generation, std::move(roots), options, *cancel, cachedOnly);
            });
    } catch (...) {
        if (previous->joinable()) previous->join();
        state.scanning = false;
        return 0;
    }
    return generation;
}

void MediaLibrary::ScanThread(State& state, uint64_t generation, std::vector<std::wstring> roots, ScanOptions options,
                              const std::atomic<bool>& cancel, bool cachedOnly) {
    const bool reading = options.readMetadata && !cachedOnly;
    HRESULT com = reading ? CoInitializeEx(nullptr, COINIT_MULTITHREADED | COINIT_DISABLE_OLE1DDE) : E_FAIL;

    auto snap = std::make_shared<Snapshot>();
    snap->generation = generation;
    snap->roots = roots;
    state.counting = true;  // again: the scan before this one may have touched the counters
    state.progressDone = state.progressTotal = 0;
    const int64_t scanTime = UnixMsNow();
    const auto started = Clock::now();
    bool announced = false;
    auto announce = [&] {
        if (announced || MsSince(started) < kAnnounceMs) return;
        announced = true;
        if (HWND hwnd = state.notifyWnd.load())
            PostMessageW(hwnd, state.notifyMsg.load(), 0, static_cast<LPARAM>(generation));
    };
    auto finish = [&] {
        if (SUCCEEDED(com)) CoUninitialize();
        // Covers a scan that ended without a complete publish; a newer scan keeps the flag.
        if (generation == state.generation) state.scanning = false;
    };

    // 1. Enumerate. The first scan of a session shows what the last one saved meanwhile: a large library
    // is there at once.
    auto t0 = Clock::now();
    if (!options.videos && !options.music) {  // no library at all: nothing is walked or read
        snap->roots.clear();
        snap->complete = true;
        Publish(state, std::move(snap));
        return finish();
    }
    Cache cache = LoadCache(), parked;
    std::erase_if(cache.entries, [&](auto& entry) {
        if (options.Wants(KindOf(entry.second.path))) return false;
        for (const std::wstring& r : roots)
            if (entry.first.starts_with(FolderPrefix(r))) {
                parked.entries.emplace(entry.first, std::move(entry.second));
                break;
            }
        return true;
    });
    bool first = false;
    {
        std::lock_guard lock(state.mutex);
        first = state.current->generation == 0;
    }
    if (cachedOnly || (first && cache.cloudKnown)) {
        auto cached = CachedSnapshot(generation, roots, options, cache, !cache.cloudKnown, cancel);
        if (cached && (cachedOnly || !cached->items.empty())) {
            cached->complete = cachedOnly;
            Publish(state, std::move(cached));
        }
    }
    if (cachedOnly) return finish();
    for (const std::wstring& root : roots) {
        if (cancel) break;
        TempFolder t = RootFolder(root);
        if (!IsFolder(root)) {
            snap->missingRoots.push_back(root);
            AddCachedRoot(t, cache);
            if (HasItems(t)) Flatten(t, -1, *snap);
            continue;
        }
        std::vector<std::wstring> failed;
        Enumerate(t, options, cancel, snap->stats, state.progressTotal, announce, failed);
        if (!failed.empty() && !cancel) {
            KeepUnlisted(t, cache, failed);
            // The root itself (listed first or last) failed: said like an unreachable one.
            if (failed.front() == root || failed.back() == root) snap->missingRoots.push_back(root);
        }
        ++snap->stats.folders;
        Flatten(t, -1, *snap);
    }
    snap->stats.enumerateMs = MsSince(t0);
    if (cancel) return finish();  // a partial listing must not replace the cache

    // 2. Metadata: cached values first, then probe the cost of reading the rest.
    std::vector<size_t> pending;
    std::vector<char> unread(snap->items.size(), 0);  // see SaveCache
    // Whether the cache must be written: it differs from what was found (new files, gone files or roots,
    // cloud-only changes, an older format). A start without a scan shows exactly what is in it.
    bool outdated = !cache.cloudKnown;
    {
        // A root the cache knows nothing about (a new library, a folder just added) is scanned for
        // the first time: its files aren't "new", they are the library.
        std::vector<std::wstring> rootKeys;
        rootKeys.reserve(roots.size());
        for (const std::wstring& r : roots) rootKeys.push_back(FolderPrefix(r));
        std::vector<char> knownRoot(roots.size(), 0);
        size_t unknownLeft = roots.size();
        if (unknownLeft > 0) {
            for (const auto& entry : cache.entries) {
                for (size_t r = 0; r < roots.size(); ++r) {
                    if (!knownRoot[r] && entry.first.starts_with(rootKeys[r])) {
                        knownRoot[r] = 1;
                        if (--unknownLeft == 0) break;
                    }
                }
                if (unknownLeft == 0) break;
            }
        }
        // The same for a kind of files looked for the first time (Music switched on later).
        bool knownKind[2] = {};  // videos, music
        for (const auto& entry : cache.entries) {
            knownKind[KindOf(entry.second.path) == MediaKind::Audio] = true;
            if (knownKind[0] && knownKind[1]) break;
        }
        int lastRoot = -1;
        std::wstring lastFolder;
        size_t known = 0;
        for (size_t i = 0; i < snap->items.size(); ++i) {
            MediaItem& it = snap->items[i];
            const std::wstring pathKey = PathKey(it.path);
            auto c = cache.entries.find(pathKey);
            if (c != cache.entries.end()) {
                ++known;
                outdated = outdated || c->second.cloud != it.cloud;
                it.firstSeen = c->second.firstSeen;
            } else {
                outdated = true;
                if (it.folder != lastFolder) {  // items come folder by folder
                    lastFolder = it.folder;
                    lastRoot = -1;
                    for (size_t r = 0; r < roots.size() && lastRoot < 0; ++r)
                        if (pathKey.starts_with(rootKeys[r])) lastRoot = static_cast<int>(r);
                }
                it.firstSeen = knownKind[it.kind == MediaKind::Audio] && lastRoot >= 0 &&
                                       knownRoot[static_cast<size_t>(lastRoot)]
                                   ? scanTime
                                   : 0;
            }
            if (!options.readMetadata) {
                unread[i] = 1;  // SaveCache keeps the cached tags of an unchanged file
                continue;
            }
            // Files marked damaged are few and are checked again (the rule may have changed since
            // the cache was written); everything else comes from the cache.
            if (c != cache.entries.end() && c->second.size == it.size && c->second.mtime == it.mtime &&
                !c->second.damaged && !c->second.stale) {
                TakeTags(it, std::move(c->second));
            } else if (!it.offline) {
                pending.push_back(i);
            } else {
                unread[i] = 1;  // reading would download it from the cloud
            }
        }
        outdated = outdated || known != cache.entries.size();
    }
    if (options.readMetadata) cache.entries = {};  // used up: as large as the library
    for (MediaItem& it : snap->items) {
        FillSearchKey(it);
        snap->newestFirstSeen = std::max(snap->newestFirstSeen, it.firstSeen);
    }
    snap->BuildIndex();
    state.progressTotal = snap->items.size();
    state.progressDone = snap->items.size() - pending.size();
    state.counting = false;

    size_t done = 0;
    auto tm = Clock::now();
    while (done < pending.size() && done < kProbeFiles && !cancel) {
        ReadItem(snap->items[pending[done]]);
        ++done;
        ++state.progressDone;
        announce();
    }
    double probeMs = MsSince(tm);
    // Slow files, or fast ones in such numbers (20 000 songs) that the list would stay empty for
    // seconds: show the files first, then fill in their tags.
    const double perFile = done > 0 ? probeMs / static_cast<double>(done) : 0;
    const double restMs = perFile * static_cast<double>(pending.size() - done) / MetadataThreads();
    snap->stats.metadataSecondPass =
        done > 0 && done < pending.size() && (perFile > kInlineMetadataMs || restMs > kInlineMetadataTotalMs);

    if (snap->stats.metadataSecondPass && !cancel) Publish(state, std::make_shared<Snapshot>(*snap));

    // 3. Remaining metadata in parallel chunks, publishing progress (and saving what is read) now and
    // then.
    auto save = [&] {
        std::lock_guard lock(state.saving);
        if (!state.abandoned) SaveCache(*snap, unread, options.readMetadata ? nullptr : &cache, parked);
    };
    auto lastPublish = Clock::now();
    const int threads = MetadataThreads();
    for (size_t i = done; i < pending.size(); ++i) unread[pending[i]] = 1;
    while (done < pending.size() && !cancel) {
        const size_t last = std::min(pending.size(), done + kMetadataChunk);
        ReadMetadataParallel(*snap, pending, done, last, threads, cancel, state.progressDone);
        if (cancel) break;
        for (size_t i = done; i < last; ++i) unread[pending[i]] = 0;
        done = last;
        announce();
        // The probe guessed fast files, but slow ones followed (MKVs for the property system):
        // show the files now and fill in the rest as a second pass.
        if (!snap->stats.metadataSecondPass && done < pending.size() && MsSince(tm) > kInlineLimitMs) {
            snap->stats.metadataSecondPass = true;
            snap->stats.metadataFiles = done;
            Publish(state, std::make_shared<Snapshot>(*snap));
            lastPublish = Clock::now();
        }
        if (snap->stats.metadataSecondPass && Clock::now() - lastPublish > kProgressInterval && done < pending.size()) {
            snap->stats.metadataFiles = done;
            save();
            Publish(state, std::make_shared<Snapshot>(*snap));
            lastPublish = Clock::now();
        }
    }
    snap->stats.metadataMs = MsSince(tm);
    snap->stats.metadataFiles = done;
    snap->stats.metadataMsPerFile = done ? snap->stats.metadataMs / static_cast<double>(done) : 0;

    // Files only found (cloud-only ones are never read) are saved too, or they'd be new every scan. A
    // cancelled scan saves what it read: the next one goes on from there.
    if (done > 0 || outdated) save();
    if (!cancel) {
        snap->complete = true;
        Publish(state, std::make_shared<const Snapshot>(std::move(*snap)));
    }
    finish();
}

}  // namespace library
