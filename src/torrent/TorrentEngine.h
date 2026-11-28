#pragma once
// Torrent streaming: the user's torrents, the libtorrent session behind them and the streams mpv
// reads. The content only ever lives in memory (TorrentDisk.h); what is saved is the list and each
// torrent's .torrent file, in <data>\torrents. The network is on only while something plays or the
// UI waits for a torrent's file list.
//
// Thread-safe. No libtorrent in this header: it is large, and only the engine needs it.
#include "torrent/TorrentSource.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace torrent {

struct Status {
    bool online = false;   // in the session now
    int peers = 0;         // connected
    int seeds = 0;         // connected peers that have everything
    int known = 0;         // peers heard of
    int64_t downRate = 0;  // bytes a second
    int64_t upRate = 0;
    int64_t downloaded = 0;  // bytes since it went online
    int activeSeconds = 0;   // online this long
    int64_t memory = 0;    // bytes in the cache
    int64_t unfinished = 0;  // of them, in pieces not complete yet
    int64_t ahead = 0;     // bytes ready ahead of the newest stream's position
    bool waiting = false;  // a stream waits for data right now
    std::wstring error;
};

enum class Network {
    Full,      // a normal torrent client
    Outgoing,  // trackers and DHT, but no listening TCP port (tests: no Windows Firewall prompt)
    Loopback,  // 127.0.0.1 only, no DHT (tests with a local seeder)
};

struct Options {
    std::wstring dir;  // <data>\torrents
    int64_t memoryBytes = 512ll << 20;
    int uploadLimit = 0;  // bytes a second, 0 = no limit
    Network network = Network::Full;
    // A SOCKS5 proxy for peers, trackers and DHT (ParseProxy); empty = none. Where the provider cuts
    // BitTorrent, the only way peers answer. With an invalid one nothing goes online.
    std::string proxy;
    std::string userAgent = "Moonbow";
};

class Stream {
public:
    virtual ~Stream() = default;
    // Blocks until at least one byte is there. 0 at the end, -1 after Cancel() or an error.
    virtual int64_t Read(char* buffer, uint64_t bytes) = 0;
    virtual int64_t Seek(int64_t offset) = 0;  // -1 outside the file
    virtual int64_t Size() const = 0;
    virtual void Cancel() = 0;  // any thread: a blocked Read returns
};

class Engine {
public:
    static Engine& Get();

    // Once, before anything else: loads the list. Nothing goes online yet.
    void Start(Options options);
    // Another Moonbow owned the data folder until now: reads the list it saved.
    void Reload();
    // Called from engine threads when the list or a torrent's metadata changes.
    void SetOnChange(std::function<void()> onChange);
    void SetLimits(int64_t memoryBytes, int uploadLimit);
    // Applies to the running session too. True when an invalid proxy took running torrents offline.
    bool SetProxy(const std::string& proxy);

    std::vector<Entry> Entries() const;  // newest first
    std::optional<Entry> Find(const std::string& hash) const;

    // A magnet link, an info hash or a .torrent file's path. Adds it to the list (or finds it there);
    // without metadata it goes online to get it. False with a message when `input` is none of these.
    bool Add(const std::wstring& input, std::string* hash, std::wstring* error);
    void Remove(const std::string& hash);  // from the list; open streams of it fail
    // Keeps a torrent online while the UI waits for its metadata.
    void Hold(const std::string& hash, bool hold);
    void SetLastFile(const std::string& hash, int file);
    Status StatusOf(const std::string& hash) const;

    // Null when the torrent or the file is not in the list, or its metadata is not known yet.
    std::unique_ptr<Stream> OpenStream(const std::string& hash, int file);

    // At exit: unblocks every stream and goes offline. Nothing can be opened afterwards.
    void Shutdown();

    ~Engine();

private:
    Engine();
    struct Impl;
    std::shared_ptr<Impl> impl_;  // shared with the open streams, which may outlive Shutdown
    friend class StreamImpl;
};

}  // namespace torrent
