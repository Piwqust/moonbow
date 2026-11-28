#include "torrent/TorrentEngine.h"

#include "core/Json.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "torrent/TorrentDisk.h"

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/version.hpp>
#include <libtorrent/write_resume_data.hpp>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <map>
#include <set>
#include <thread>

namespace torrent {

namespace lt = libtorrent;
using Clock = std::chrono::steady_clock;

namespace {

constexpr auto kIdleKeep = std::chrono::seconds(45);     // a torrent nothing reads stays this long
// A stream read this long before the newest read (of any stream) is not being read: no read-ahead for it.
constexpr int64_t kReadingMs = 10000;
constexpr auto kSessionKeep = std::chrono::seconds(60);  // and the session this long after the last one
constexpr int64_t kMaxTorrentFile = 16 << 20;

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

std::string Hex(const lt::sha1_hash& h) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (const char c : h) {
        out += digits[static_cast<unsigned char>(c) >> 4];
        out += digits[static_cast<unsigned char>(c) & 15];
    }
    return out;
}

// One key per torrent that stays the same once a hybrid torrent's metadata (and with it the v2
// hash) arrives: the v1 hash when there is one.
std::string KeyOf(const lt::info_hash_t& h) {
    return Hex(h.has_v1() ? h.v1 : lt::sha1_hash(h.v2.data()));
}

bool BrokenProxy(const std::string& setting) { return ParseProxy(setting).kind == ProxyKind::Invalid; }

// The proxy setting as libtorrent's (an Invalid one never reaches a session: see Online and SetProxy).
// Port forwarding on the router (UPnP, NAT-PMP) only for a normal client without one: through a
// proxy nobody connects to us.
void ApplyProxy(lt::settings_pack& s, const std::string& setting, bool forward) {
    const Proxy proxy = ParseProxy(setting);
    s.set_bool(lt::settings_pack::enable_upnp, forward && proxy.kind == ProxyKind::None);
    s.set_bool(lt::settings_pack::enable_natpmp, forward && proxy.kind == ProxyKind::None);
    if (proxy.kind != ProxyKind::Socks5) {
        s.set_int(lt::settings_pack::proxy_type, lt::settings_pack::none);
        return;
    }
    s.set_int(lt::settings_pack::proxy_type, lt::settings_pack::socks5);
    s.set_str(lt::settings_pack::proxy_hostname, proxy.host);
    s.set_int(lt::settings_pack::proxy_port, proxy.port);
    s.set_bool(lt::settings_pack::proxy_hostnames, true);
    s.set_bool(lt::settings_pack::proxy_peer_connections, true);
    s.set_bool(lt::settings_pack::proxy_tracker_connections, true);
}

lt::info_hash_t HashesOf(const lt::add_torrent_params& p) {
    return p.ti ? p.ti->info_hashes() : p.info_hashes;
}

bool ReadWholeFile(const std::wstring& path, std::vector<char>* out, int64_t limit) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart <= limit;
    if (ok) {
        out->resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        ok = ReadFile(f, out->data(), static_cast<DWORD>(out->size()), &read, nullptr) && read == out->size();
    }
    CloseHandle(f);
    return ok;
}

std::vector<File> FilesOf(const lt::torrent_info& ti) {
    std::vector<File> out;
    const lt::file_storage& fs = ti.files();
    for (const lt::file_index_t i : fs.file_range()) {
        if (fs.pad_file_at(i)) continue;
        std::wstring path = json::ToWide(fs.file_path(i));
        std::replace(path.begin(), path.end(), L'/', L'\\');
        out.push_back({static_cast<int>(i), std::move(path), fs.file_size(i)});
    }
    return out;
}

}  // namespace

// --- the engine ---------------------------------------------------------------------------

class StreamImpl;

struct Active {
    std::string hash;
    lt::torrent_handle handle;
    std::shared_ptr<PieceStore> store = std::make_shared<PieceStore>();
    std::shared_ptr<const lt::torrent_info> info;  // null until the metadata is here
    std::vector<StreamImpl*> streams;              // the most recently moved first
    int holds = 0;
    std::atomic<bool> dead{false};  // removed: its streams fail
    Clock::time_point idleSince = Clock::now();
    std::vector<lt::download_priority_t> sent;  // piece priorities as last given to libtorrent
    std::set<int> deadlines;
    Status status;
};

struct Engine::Impl {
    mutable std::mutex mutex;
    Options options;
    std::vector<Entry> entries;
    std::function<void()> onChange;
    std::shared_ptr<StoreRegistry> stores = std::make_shared<StoreRegistry>();
    std::unique_ptr<lt::session> session;  // destroyed by the worker, or by Shutdown after it
    std::map<std::string, std::shared_ptr<Active>> active;
    std::thread worker;
    std::condition_variable wake;
    bool stopping = false;
    bool changed = false;  // onChange is due (called without the lock)
    bool retire = false;   // the session goes as soon as nothing is in it
    bool readOnly = false;  // list.json exists but could not be read: never overwrite it

    std::wstring ListPath() const { return options.dir + L"\\list.json"; }
    std::wstring TorrentPath(const std::string& hash) const {
        return options.dir + L"\\" + json::ToWide(hash) + L".torrent";
    }

    Entry* FindEntry(const std::string& hash) {
        for (Entry& e : entries)
            if (e.hash == hash) return &e;
        return nullptr;
    }

    // --- the saved list (mutex held) ------------------------------------------------------

    void Load() {
        readOnly = false;
        std::string text;
        if (!json::ReadFileUtf8(ListPath(), &text)) {
            const DWORD err = GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return;
            Log("torrent: list.json can't be opened (" + std::to_string(err) + "), not saved this session");
            readOnly = true;  // locked by a backup or sync tool: saving now would drop the list in it
            return;
        }
        const auto doc = json::Parse(text);
        const json::Value* list = doc && doc->IsObject() ? doc->Find("torrents") : nullptr;
        if (!list || !list->IsArray()) {
            Log("torrent: list.json is damaged, a copy is kept");
            BackupCorruptFile(ListPath());  // the next save would overwrite it
            return;
        }
        for (const json::Value& v : list->AsArray()) {
            Entry e;
            e.hash = v.GetString("hash");
            if (e.hash.size() != 40) continue;
            e.name = v.GetWString("name");
            e.magnet = v.GetString("magnet");
            e.added = v.GetInt("added");
            e.lastFile = static_cast<int>(v.GetInt("lastFile", -1));
            if (const json::Value* files = v.Find("files"))
                for (const json::Value& f : files->AsArray())
                    e.files.push_back({static_cast<int>(f.GetInt("i")), f.GetWString("path"), f.GetInt("size")});
            entries.push_back(std::move(e));
        }
    }

    void Save() const {
        if (readOnly) return;
        json::Value list = json::Value::MakeArray();
        for (const Entry& e : entries) {
            json::Value v = json::Value::MakeObject();
            v.Set("hash", e.hash);
            v.Set("name", json::ToUtf8(e.name));
            if (!e.magnet.empty()) v.Set("magnet", e.magnet);
            v.Set("added", e.added);
            v.Set("lastFile", e.lastFile);
            json::Value files = json::Value::MakeArray();
            for (const File& f : e.files) {
                json::Value file = json::Value::MakeObject();
                file.Set("i", f.index);
                file.Set("path", json::ToUtf8(f.path));
                file.Set("size", f.size);
                files.Push(std::move(file));
            }
            v.Set("files", std::move(files));
            list.Push(std::move(v));
        }
        json::Value doc = json::Value::MakeObject();
        doc.Set("torrents", std::move(list));
        if (!json::WriteFileAtomic(ListPath(), json::Serialize(doc, true))) Log("torrent: list.json not saved");
    }

    // --- the session (mutex held) ---------------------------------------------------------

    lt::settings_pack Settings() const {
        lt::settings_pack s;
        s.set_int(lt::settings_pack::alert_mask, lt::alert_category::error | lt::alert_category::status |
                                                     lt::alert_category::piece_progress);
        s.set_int(lt::settings_pack::alert_queue_size, 20000);
        s.set_str(lt::settings_pack::user_agent, options.userAgent + " libtorrent/" LIBTORRENT_VERSION);
        s.set_int(lt::settings_pack::upload_rate_limit, options.uploadLimit);
        // A window that is full counts as "finished": the seeds must stay for the next one.
        s.set_bool(lt::settings_pack::close_redundant_connections, false);
        // Find peers fast: every tracker at once, more connection attempts, slow requests dropped.
        s.set_bool(lt::settings_pack::announce_to_all_tiers, true);
        s.set_bool(lt::settings_pack::announce_to_all_trackers, true);
        s.set_int(lt::settings_pack::connections_limit, 200);
        s.set_int(lt::settings_pack::connection_speed, 60);
        s.set_int(lt::settings_pack::peer_connect_timeout, 7);
        s.set_int(lt::settings_pack::request_timeout, 10);
        s.set_int(lt::settings_pack::piece_timeout, 10);
        s.set_int(lt::settings_pack::stop_tracker_timeout, 1);
        s.set_str(lt::settings_pack::dht_bootstrap_nodes,
                  "dht.libtorrent.org:25401,router.bittorrent.com:6881,router.utorrent.com:6881,"
                  "dht.transmissionbt.com:6881");
        // The router forwards a port while the session is on (removed when it ends): peers behind
        // their own NAT can then reach us. No multicast on the local network.
        s.set_bool(lt::settings_pack::enable_lsd, false);
        if (options.network != Network::Full) s.set_bool(lt::settings_pack::enable_incoming_tcp, false);
        if (options.network == Network::Outgoing) s.set_str(lt::settings_pack::listen_interfaces, "0.0.0.0:0");
        if (options.network == Network::Loopback) {
            s.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
            s.set_bool(lt::settings_pack::enable_dht, false);
            s.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
        }
        ApplyProxy(s, options.proxy, options.network == Network::Full);
        return s;
    }

    void EnsureSession() {
        if (!session) {
            lt::session_params params(Settings());
            params.disk_io_constructor = [registry = stores](lt::io_context& io, lt::settings_interface const&,
                                                             lt::counters&) { return MakeMemoryDisk(io, registry); };
            session = std::make_unique<lt::session>(std::move(params));
            Log("torrent: online");
        }
        if (!worker.joinable()) worker = std::thread([this] { Work(); });
        wake.notify_all();
    }

    // The torrent in the session, added when it isn't there. Null when it can't be.
    std::shared_ptr<Active> Online(const std::string& hash) {
        if (stopping || BrokenProxy(options.proxy)) return nullptr;
        if (const auto it = active.find(hash); it != active.end()) return it->second;
        Entry* entry = FindEntry(hash);
        if (!entry) return nullptr;
        lt::add_torrent_params p;
        try {
            std::vector<char> data;
            if (ReadWholeFile(TorrentPath(hash), &data, kMaxTorrentFile)) {
                p = lt::load_torrent_buffer(data);
                if (!entry->magnet.empty()) {  // the magnet's trackers and peers
                    lt::error_code ec;
                    const lt::add_torrent_params m = lt::parse_magnet_uri(entry->magnet, ec);
                    if (!ec) {
                        p.trackers.insert(p.trackers.end(), m.trackers.begin(), m.trackers.end());
                        p.tracker_tiers.clear();
                        p.peers.insert(p.peers.end(), m.peers.begin(), m.peers.end());
                    }
                }
            } else if (!entry->magnet.empty()) {
                p = lt::parse_magnet_uri(entry->magnet);
            } else {
                Log("torrent: the .torrent file of " + hash + " is gone");
                return nullptr;
            }
        } catch (const std::exception& e) {
            Log("torrent: " + hash + ": " + e.what());
            return nullptr;
        }
        EnsureSession();
        auto a = std::make_shared<Active>();
        a->hash = hash;
        p.save_path = SavePathKey(hash);  // names the memory store; nothing is written there
        p.file_priorities.clear();
        p.piece_priorities.clear();
        p.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
        p.flags |= lt::torrent_flags::default_dont_download | lt::torrent_flags::sequential_download;
        {
            std::lock_guard lock(stores->mutex);
            stores->byKey[p.save_path] = a->store;
        }
        a->info = p.ti;
        lt::error_code ec;
        a->handle = session->add_torrent(std::move(p), ec);
        if (ec) {
            Log("torrent: add " + hash + ": " + ec.message());
            return nullptr;
        }
        active[hash] = a;
        Plan(*a);
        return a;
    }

    void Offline(const std::string& hash) {
        const auto it = active.find(hash);
        if (it == active.end()) return;
        std::shared_ptr<Active> a = it->second;
        a->dead = true;
        a->store->Wake();
        if (session && a->handle.is_valid()) session->remove_torrent(a->handle);
        {
            std::lock_guard lock(stores->mutex);
            stores->byKey.erase(SavePathKey(hash));
        }
        active.erase(it);
    }

    void Plan(Active& a);

    // --- the worker -----------------------------------------------------------------------

    void OnMetadata(Active& a) {
        a.info = a.handle.torrent_file();
        if (!a.info) return;
        Entry* e = FindEntry(a.hash);
        if (!e) return;
        e->files = FilesOf(*a.info);
        e->name = json::ToWide(a.info->name());
        try {
            lt::add_torrent_params p;
            p.ti = a.handle.torrent_file_with_hashes();
            const std::vector<char> data = lt::write_torrent_file_buf(p, lt::write_flags::allow_missing_piece_layer);
            json::WriteFileAtomic(TorrentPath(a.hash), std::string_view(data.data(), data.size()));
        } catch (const std::exception& error) {
            Log(std::string("torrent: .torrent not saved: ") + error.what());
        }
        Save();
        changed = true;
        Plan(a);
    }

    std::shared_ptr<Active> ByHandle(const lt::torrent_handle& h) {
        for (const auto& [hash, a] : active)
            if (a->handle == h) return a;
        return nullptr;
    }

    void OnAlert(lt::alert* alert) {
        if (auto* piece = lt::alert_cast<lt::piece_finished_alert>(alert)) {
            if (const auto a = ByHandle(piece->handle)) {
                a->store->SetReady(static_cast<int>(piece->piece_index));
                Plan(*a);
            }
        } else if (auto* metadata = lt::alert_cast<lt::metadata_received_alert>(alert)) {
            if (const auto a = ByHandle(metadata->handle)) OnMetadata(*a);
        } else if (auto* error = lt::alert_cast<lt::torrent_error_alert>(alert)) {
            Log("torrent: " + error->message());
            if (const auto a = ByHandle(error->handle)) a->status.error = json::ToWide(error->error.message());
            changed = true;
        } else if (lt::alert_cast<lt::listen_failed_alert>(alert) ||
                   lt::alert_cast<lt::metadata_failed_alert>(alert)) {
            Log("torrent: " + alert->message());
        }
    }

    void Work();
    // Status from libtorrent, and the safety net for a waiting stream: a piece libtorrent has but
    // whose alert never came becomes readable; one it has but the cache lacks is fetched again.
    void Refresh();
};

class StreamImpl final : public Stream {
public:
    StreamImpl(std::shared_ptr<Engine::Impl> engine, std::shared_ptr<Active> a, int64_t offset, int64_t size)
        : engine_(std::move(engine)), a_(std::move(a)), offset_(offset), size_(size) {
        pieceLength_ = a_->info->piece_length();
        first = static_cast<int>(offset_ / pieceLength_);
        last = static_cast<int>((offset_ + std::max<int64_t>(size_, 1) - 1) / pieceLength_);
        piece = first;
        readAt = NowMs();
    }

    ~StreamImpl() override {
        std::lock_guard lock(engine_->mutex);
        auto& s = a_->streams;
        s.erase(std::remove(s.begin(), s.end(), this), s.end());
        if (s.empty()) a_->idleSince = Clock::now();
        if (!a_->dead) engine_->Plan(*a_);
    }

    int64_t Read(char* buffer, uint64_t bytes) override {
        if (cancelled_ || a_->dead) return -1;
        if (position_ >= size_ || bytes == 0) return 0;
        const int64_t at = offset_ + position_;
        const int want = static_cast<int>(at / pieceLength_);
        const int64_t within = at % pieceLength_;
        readAt = NowMs();
        {
            std::lock_guard lock(engine_->mutex);
            if (a_->dead) return -1;
            if (want != piece || a_->streams.front() != this) {
                piece = want;
                auto& s = a_->streams;
                std::rotate(s.begin(), std::find(s.begin(), s.end(), this),
                            std::find(s.begin(), s.end(), this) + 1);
                engine_->Plan(*a_);
            }
        }
        PieceStore& store = *a_->store;
        std::unique_lock lock(store.mutex);
        for (;;) {
            if (cancelled_ || a_->dead) {
                waiting = false;
                return -1;
            }
            const auto it = store.pieces.find(want);
            if (it != store.pieces.end() && it->second.ready) {
                waiting = false;
                const std::vector<char>& data = it->second.data;
                const int64_t n = std::min({static_cast<int64_t>(std::min<uint64_t>(bytes, 1u << 30)),
                                            static_cast<int64_t>(data.size()) - within, size_ - position_});
                if (n <= 0) return -1;
                std::memcpy(buffer, data.data() + within, static_cast<size_t>(n));
                position_ += n;
                readAt = NowMs();
                return n;
            }
            waiting = true;
            store.changed.wait_for(lock, std::chrono::milliseconds(500));
        }
    }

    int64_t Seek(int64_t offset) override {
        if (offset < 0 || offset > size_) return -1;
        position_ = offset;
        return offset;
    }

    int64_t Size() const override { return size_; }

    void Cancel() override {
        cancelled_ = true;
        a_->store->Wake();
    }

    // Read under the engine mutex by Plan() and Refresh(); written by this stream's own thread.
    int first = 0, last = 0;
    int piece = 0;
    std::atomic<bool> waiting{false};
    std::atomic<int64_t> readAt{0};  // NowMs of the last read
    int64_t FileOffset() const { return offset_; }

private:
    std::shared_ptr<Engine::Impl> engine_;
    std::shared_ptr<Active> a_;
    int64_t offset_;
    int64_t size_;
    int pieceLength_ = 1;
    int64_t position_ = 0;
    std::atomic<bool> cancelled_{false};
};

// Mutex held. Turns the streams' positions into piece priorities, deadlines and evictions.
void Engine::Impl::Plan(Active& a) {
    if (a.dead || !a.info || !a.handle.is_valid()) return;
    const int count = a.info->num_pieces();
    const int64_t pieceBytes = a.info->piece_length();
    // Relative to the newest read, so a paused film keeps filling its window.
    int64_t newest = 0;
    for (const StreamImpl* s : a.streams) newest = std::max<int64_t>(newest, s->readAt);
    std::vector<ReadPos> readers;
    for (const StreamImpl* s : a.streams)
        readers.push_back({s->piece, s->first, s->last, s->waiting || newest - s->readAt <= kReadingMs});
    int64_t budget = options.memoryBytes;
    if (readers.empty() && a.holds > 0) {
        // The UI is waiting to play it: fetch the start of what will play, a few pieces only.
        const Entry* e = FindEntry(a.hash);
        if (e && e->HasMetadata()) {
            const std::vector<File> playable = PlayableFiles(*e);
            const File* f = e->Find(e->lastFile);
            if (!f && !playable.empty()) f = &playable.front();
            if (f && f->size > 0) {
                const int64_t offset = a.info->files().file_offset(lt::file_index_t(f->index));
                const int first = static_cast<int>(offset / pieceBytes);
                readers.push_back({first, first, static_cast<int>((offset + f->size - 1) / pieceBytes)});
                budget = 12 * pieceBytes;
            }
        }
    }
    const std::vector<int> cached = a.store->Ready();
    const WindowPlan plan = PlanWindow(readers, cached, pieceBytes, budget);

    std::vector<lt::download_priority_t> priorities(static_cast<size_t>(count), lt::dont_download);
    for (const auto& [piece, priority] : plan.wanted)
        if (piece >= 0 && piece < count)
            priorities[static_cast<size_t>(piece)] = lt::download_priority_t(static_cast<uint8_t>(priority));
    // Half-downloaded pieces that left the window (a seek) would keep their memory for good. libtorrent
    // forgets their blocks and then has the disk drop them: dropped here first, a block still on its way
    // would leave a piece with holes that fails its hash.
    std::vector<lt::piece_index_t> gone;
    for (const int piece : a.store->Unfinished())
        if (piece >= 0 && piece < count && priorities[static_cast<size_t>(piece)] == lt::dont_download)
            gone.push_back(lt::piece_index_t(piece));
    // After an eviction libtorrent may rebuild its piece table from the file priorities, so the
    // priorities are sent again then.
    if (priorities != a.sent || !plan.evict.empty() || !gone.empty()) {
        a.handle.prioritize_pieces(priorities);
        a.sent = std::move(priorities);
    }
    for (const int piece : plan.evict) {
        a.store->Drop(piece);
        gone.push_back(lt::piece_index_t(piece));
    }
    if (!gone.empty()) a.handle.evict_pieces(std::move(gone));
    std::set<int> deadlines;
    int order = 0;
    for (const int piece : plan.urgent) {
        if (piece < 0 || piece >= count || a.store->IsReady(piece)) continue;
        deadlines.insert(piece);
        if (!a.deadlines.count(piece)) a.handle.set_piece_deadline(lt::piece_index_t(piece), 150 * order);
        ++order;
    }
    for (const int piece : a.deadlines)
        if (!deadlines.count(piece) && !a.store->IsReady(piece))
            a.handle.reset_piece_deadline(lt::piece_index_t(piece));
    a.deadlines = std::move(deadlines);
}

void Engine::Impl::Refresh() {
    struct Item {
        std::shared_ptr<Active> a;
        lt::torrent_handle handle;
        std::vector<int> waiting;
    };
    std::vector<Item> items;
    {
        std::lock_guard lock(mutex);
        for (const auto& [hash, a] : active) {
            Item item{a, a->handle, {}};
            for (const StreamImpl* s : a->streams)
                if (s->waiting) item.waiting.push_back(s->piece);
            items.push_back(std::move(item));
        }
    }
    for (Item& item : items) {
        // These calls wait for libtorrent's thread: made without the lock.
        if (!item.handle.is_valid()) continue;
        lt::torrent_status status;
        std::vector<int> have;
        try {
            status = item.handle.status();
            for (const int piece : item.waiting)
                if (item.handle.have_piece(lt::piece_index_t(piece))) have.push_back(piece);
        } catch (const std::exception&) {
            continue;  // removed in the meantime
        }
        std::lock_guard lock(mutex);
        Active& a = *item.a;
        if (a.dead) continue;
        Status& out = a.status;
        out.online = true;
        out.peers = status.num_peers;
        out.seeds = status.num_seeds;
        out.known = status.list_peers;
        out.downRate = status.download_payload_rate;
        out.downloaded = status.total_payload_download;
        out.activeSeconds = static_cast<int>(status.active_duration.count());
        out.upRate = status.upload_payload_rate;
        if (status.errc) out.error = json::ToWide(status.errc.message());
        if (!a.info && status.has_metadata) OnMetadata(a);
        for (const int piece : have) {
            bool stored = false;
            {
                std::lock_guard storeLock(a.store->mutex);
                stored = a.store->pieces.count(piece) > 0;
            }
            if (stored) {
                a.store->SetReady(piece);
            } else {
                a.handle.evict_pieces({lt::piece_index_t(piece)});
                a.sent.clear();
                a.deadlines.erase(piece);
            }
        }
        Plan(a);
    }
}

void Engine::Impl::Work() {
    auto lastRefresh = Clock::now();
    auto emptySince = Clock::now();
    for (;;) {
        lt::session* s = nullptr;
        {
            std::unique_lock lock(mutex);
            if (stopping) return;
            s = session.get();
            if (!s) {
                wake.wait_for(lock, std::chrono::seconds(1));
                continue;
            }
        }
        // Only this thread destroys the session while it runs, so `s` stays valid without the lock.
        s->wait_for_alert(std::chrono::milliseconds(200));
        std::vector<lt::alert*> alerts;
        s->pop_alerts(&alerts);
        {
            std::lock_guard lock(mutex);
            for (lt::alert* a : alerts) OnAlert(a);
        }
        const auto now = Clock::now();
        if (now - lastRefresh >= std::chrono::milliseconds(500)) {
            lastRefresh = now;
            Refresh();
        }
        std::unique_ptr<lt::session> retired;
        std::function<void()> notify;
        {
            std::lock_guard lock(mutex);
            std::vector<std::string> idle;
            for (const auto& [hash, a] : active)
                if (a->streams.empty() && a->holds == 0 && now - a->idleSince > kIdleKeep) idle.push_back(hash);
            for (const std::string& hash : idle) Offline(hash);
            if (!active.empty()) emptySince = now;
            if (active.empty() && (retire || now - emptySince > kSessionKeep) && !stopping) {
                retired = std::move(session);
                retire = false;
            }
            if (changed) {
                changed = false;
                notify = onChange;
            }
        }
        if (retired) {
            retired.reset();  // may wait a second for the trackers
            Log("torrent: offline");
        }
        if (notify) notify();
    }
}

// --- Engine -------------------------------------------------------------------------------

Engine::Engine() : impl_(std::make_shared<Impl>()) {}

Engine::~Engine() { Shutdown(); }

Engine& Engine::Get() {
    static Engine engine;
    return engine;
}

void Engine::Start(Options options) {
    std::lock_guard lock(impl_->mutex);
    impl_->options = std::move(options);
    impl_->entries.clear();
    impl_->stopping = false;
    impl_->Load();
}

void Engine::Reload() {
    std::function<void()> notify;
    {
        std::lock_guard lock(impl_->mutex);
        std::vector<Entry> mine = std::move(impl_->entries);
        impl_->entries.clear();
        impl_->Load();
        if (impl_->readOnly) {
            impl_->entries = std::move(mine);
        } else {
            // What plays or is waited for here stays in the list.
            for (Entry& e : mine)
                if (impl_->active.count(e.hash) && !impl_->FindEntry(e.hash)) impl_->entries.push_back(std::move(e));
        }
        notify = impl_->onChange;
    }
    if (notify) notify();
}

void Engine::SetOnChange(std::function<void()> onChange) {
    std::lock_guard lock(impl_->mutex);
    impl_->onChange = std::move(onChange);
}

void Engine::SetLimits(int64_t memoryBytes, int uploadLimit) {
    std::lock_guard lock(impl_->mutex);
    impl_->options.memoryBytes = memoryBytes;
    impl_->options.uploadLimit = uploadLimit;
    if (impl_->session) {
        lt::settings_pack s;
        s.set_int(lt::settings_pack::upload_rate_limit, uploadLimit);
        impl_->session->apply_settings(std::move(s));
    }
    for (const auto& [hash, a] : impl_->active) impl_->Plan(*a);
}

bool Engine::SetProxy(const std::string& proxy) {
    std::lock_guard lock(impl_->mutex);
    if (impl_->options.proxy == proxy) return false;
    impl_->options.proxy = proxy;
    if (BrokenProxy(proxy)) {
        // Never online without the proxy that was asked for: everything goes offline. Until the worker drops
        // it, the session keeps its old settings.
        const bool had = !impl_->active.empty();
        while (!impl_->active.empty()) {
            const std::string hash = impl_->active.begin()->first;
            impl_->Offline(hash);
        }
        impl_->retire = true;
        impl_->wake.notify_all();
        return had;
    }
    impl_->retire = false;
    if (impl_->session) {
        lt::settings_pack s;
        ApplyProxy(s, proxy, impl_->options.network == Network::Full);
        impl_->session->apply_settings(std::move(s));
    }
    return false;
}

std::vector<Entry> Engine::Entries() const {
    std::lock_guard lock(impl_->mutex);
    std::vector<Entry> out(impl_->entries.rbegin(), impl_->entries.rend());
    return out;
}

std::optional<Entry> Engine::Find(const std::string& hash) const {
    std::lock_guard lock(impl_->mutex);
    if (const Entry* e = impl_->FindEntry(hash)) return *e;
    return std::nullopt;
}

bool Engine::Add(const std::wstring& input, std::string* hash, std::wstring* error) {
    const auto fail = [error](const wchar_t* message) {
        if (error) *error = message;
        return false;
    };
    Entry entry;
    std::vector<char> file;
    lt::add_torrent_params p;
    try {
        if (IsTorrentFile(input)) {
            if (!ReadWholeFile(input, &file, kMaxTorrentFile)) return fail(L"file");
            p = lt::load_torrent_buffer(file);
        } else {
            const std::wstring magnet = AsMagnet(input);
            if (magnet.empty()) return fail(L"link");
            entry.magnet = json::ToUtf8(magnet);
            p = lt::parse_magnet_uri(entry.magnet);
        }
    } catch (const std::exception& e) {
        Log(std::string("torrent: not added: ") + e.what());
        return fail(file.empty() ? L"link" : L"file");
    }
    entry.hash = KeyOf(HashesOf(p));
    if (p.ti) {
        entry.files = FilesOf(*p.ti);
        entry.name = json::ToWide(p.ti->name());
    } else {
        entry.name = json::ToWide(p.name);  // the magnet's display name, if it has one
    }
    entry.added = static_cast<int64_t>(std::time(nullptr));

    std::function<void()> notify;
    {
        std::lock_guard lock(impl_->mutex);
        if (!file.empty() &&
            !json::WriteFileAtomic(impl_->TorrentPath(entry.hash), std::string_view(file.data(), file.size())))
            return fail(L"save");
        if (Entry* old = impl_->FindEntry(entry.hash)) {
            if (!entry.magnet.empty()) old->magnet = entry.magnet;
            if (!old->HasMetadata() && entry.HasMetadata()) {
                old->files = entry.files;
                old->name = entry.name;
            }
        } else {
            impl_->entries.push_back(entry);
        }
        impl_->Save();
        // Still waiting for peers to send the file list that this .torrent file has: added again
        // from the file on the next use.
        if (const auto it = impl_->active.find(entry.hash); !file.empty() && it != impl_->active.end() && !it->second->info)
            impl_->Offline(entry.hash);
        if (!impl_->FindEntry(entry.hash)->HasMetadata() && !BrokenProxy(impl_->options.proxy)) {
            const auto a = impl_->Online(entry.hash);
            if (!a) return fail(L"start");
            a->idleSince = Clock::now();
        }
        notify = impl_->onChange;
    }
    if (hash) *hash = entry.hash;
    if (notify) notify();
    return true;
}

void Engine::Remove(const std::string& hash) {
    std::function<void()> notify;
    {
        std::lock_guard lock(impl_->mutex);
        impl_->Offline(hash);
        auto& e = impl_->entries;
        e.erase(std::remove_if(e.begin(), e.end(), [&](const Entry& x) { return x.hash == hash; }), e.end());
        DeleteFileW(impl_->TorrentPath(hash).c_str());
        impl_->Save();
        notify = impl_->onChange;
    }
    if (notify) notify();
}

void Engine::Hold(const std::string& hash, bool hold) {
    std::lock_guard lock(impl_->mutex);
    std::shared_ptr<Active> a;
    if (hold)
        a = impl_->Online(hash);
    else if (const auto it = impl_->active.find(hash); it != impl_->active.end())
        a = it->second;
    if (!a) return;
    a->holds = std::max(0, a->holds + (hold ? 1 : -1));
    a->idleSince = Clock::now();
    impl_->Plan(*a);
}

void Engine::SetLastFile(const std::string& hash, int file) {
    std::lock_guard lock(impl_->mutex);
    Entry* e = impl_->FindEntry(hash);
    if (!e || e->lastFile == file) return;
    e->lastFile = file;
    impl_->Save();
}

Status Engine::StatusOf(const std::string& hash) const {
    std::lock_guard lock(impl_->mutex);
    const auto it = impl_->active.find(hash);
    if (it == impl_->active.end()) return {};
    const Active& a = *it->second;
    Status s = a.status;
    s.online = true;
    s.memory = a.store->Bytes();
    {
        std::lock_guard storeLock(a.store->mutex);
        for (const auto& [index, piece] : a.store->pieces)
            if (!piece.ready) s.unfinished += static_cast<int64_t>(piece.data.size());
    }
    for (const StreamImpl* stream : a.streams) s.waiting = s.waiting || stream->waiting;
    if (a.info && !a.streams.empty()) {
        const StreamImpl& newest = *a.streams.front();
        const int64_t pieceBytes = a.info->piece_length();
        std::lock_guard storeLock(a.store->mutex);
        for (int piece = newest.piece; piece <= newest.last; ++piece) {
            const auto p = a.store->pieces.find(piece);
            if (p == a.store->pieces.end() || !p->second.ready) break;
            s.ahead += pieceBytes;
        }
    }
    return s;
}

std::unique_ptr<Stream> Engine::OpenStream(const std::string& hash, int file) {
    std::lock_guard lock(impl_->mutex);
    const Entry* e = impl_->FindEntry(hash);
    const File* f = e ? e->Find(file) : nullptr;
    if (!f) return nullptr;
    const std::shared_ptr<Active> a = impl_->Online(hash);
    if (!a || !a->info || file >= a->info->num_files()) return nullptr;
    const int64_t offset = a->info->files().file_offset(lt::file_index_t(file));
    auto stream = std::make_unique<StreamImpl>(impl_, a, offset, a->info->files().file_size(lt::file_index_t(file)));
    a->streams.insert(a->streams.begin(), stream.get());
    impl_->Plan(*a);
    return stream;
}

void Engine::Shutdown() {
    std::thread worker;
    {
        std::lock_guard lock(impl_->mutex);
        impl_->stopping = true;
        impl_->onChange = nullptr;
        for (const auto& [hash, a] : impl_->active) {
            a->dead = true;
            a->store->Wake();
        }
        worker = std::move(impl_->worker);
        impl_->wake.notify_all();
    }
    if (worker.joinable()) worker.join();
    std::unique_ptr<lt::session> session;
    {
        std::lock_guard lock(impl_->mutex);
        impl_->active.clear();
        session = std::move(impl_->session);
    }
    session.reset();  // stop_tracker_timeout keeps this to about a second
}

}  // namespace torrent
