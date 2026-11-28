#pragma once
// libtorrent's "disk", in memory: nothing of a torrent's content is ever written to the drive.
#include <libtorrent/disk_interface.hpp>
#include <libtorrent/io_context.hpp>

#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace torrent {

// The pieces of one torrent that are in memory. libtorrent's network thread writes them, the
// streams read them. `changed` is signalled when a piece becomes readable (and by the engine
// when a waiting stream must look again).
struct PieceStore {
    struct Piece {
        std::vector<char> data;
        bool ready = false;  // complete and hash-checked
    };
    std::mutex mutex;
    std::condition_variable changed;
    std::map<int, Piece> pieces;
    int64_t bytes = 0;

    void SetReady(int piece);
    void Drop(int piece);
    bool IsReady(int piece);
    std::vector<int> Ready();
    std::vector<int> Unfinished();  // in memory, not complete yet
    int64_t Bytes();
    void Wake();
};

// The stores by torrent. The engine puts one under a torrent's save path before adding it; the disk
// takes it from there when libtorrent opens the torrent's storage.
struct StoreRegistry {
    std::mutex mutex;
    std::map<std::string, std::shared_ptr<PieceStore>> byKey;  // key: SavePathKey(hash)
    std::shared_ptr<PieceStore> Find(const std::string& savePath);
};

std::string SavePathKey(const std::string& hash);

std::unique_ptr<libtorrent::disk_interface> MakeMemoryDisk(libtorrent::io_context& io,
                                                           std::shared_ptr<StoreRegistry> stores);

}  // namespace torrent
