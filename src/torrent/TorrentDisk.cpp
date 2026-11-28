#include "torrent/TorrentDisk.h"

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/disk_buffer_holder.hpp>
#include <libtorrent/file_storage.hpp>
#include <libtorrent/hasher.hpp>
#include <libtorrent/peer_request.hpp>
#include <libtorrent/storage_defs.hpp>

#include <algorithm>
#include <cstring>

// The shape follows libtorrent's examples/custom_storage.cpp.
namespace torrent {

namespace lt = libtorrent;

void PieceStore::SetReady(int piece) {
    {
        std::lock_guard lock(mutex);
        if (const auto it = pieces.find(piece); it != pieces.end()) it->second.ready = true;
    }
    changed.notify_all();
}

void PieceStore::Drop(int piece) {
    std::lock_guard lock(mutex);
    if (const auto it = pieces.find(piece); it != pieces.end()) {
        bytes -= static_cast<int64_t>(it->second.data.size());
        pieces.erase(it);
    }
}

bool PieceStore::IsReady(int piece) {
    std::lock_guard lock(mutex);
    const auto it = pieces.find(piece);
    return it != pieces.end() && it->second.ready;
}

std::vector<int> PieceStore::Ready() {
    std::lock_guard lock(mutex);
    std::vector<int> out;
    for (const auto& [index, p] : pieces)
        if (p.ready) out.push_back(index);
    return out;
}

std::vector<int> PieceStore::Unfinished() {
    std::lock_guard lock(mutex);
    std::vector<int> out;
    for (const auto& [index, p] : pieces)
        if (!p.ready) out.push_back(index);
    return out;
}

int64_t PieceStore::Bytes() {
    std::lock_guard lock(mutex);
    return bytes;
}

void PieceStore::Wake() {
    // Taking the lock first: a waiter between its check and its wait must not miss this.
    { std::lock_guard lock(mutex); }
    changed.notify_all();
}

std::shared_ptr<PieceStore> StoreRegistry::Find(const std::string& savePath) {
    std::lock_guard lock(mutex);
    for (const auto& [key, store] : byKey)
        if (savePath.find(key) != std::string::npos) return store;  // libtorrent makes the path absolute
    return nullptr;
}

std::string SavePathKey(const std::string& hash) { return "moonbow-ram-" + hash; }

namespace {

struct Storage {
    lt::file_storage const& files;
    std::shared_ptr<PieceStore> store;

    void Write(lt::peer_request const& r, char const* buf) {
        const int size = files.piece_size(r.piece);
        if (r.start < 0 || r.length < 0 || r.start + r.length > size) return;
        std::lock_guard lock(store->mutex);
        PieceStore::Piece& p = store->pieces[static_cast<int>(r.piece)];
        if (p.data.empty()) {
            p.data.resize(static_cast<size_t>(size));
            store->bytes += size;
        }
        std::memcpy(p.data.data() + r.start, buf, static_cast<size_t>(r.length));
    }

    static lt::storage_error Missing() {
        lt::storage_error e;
        e.ec = boost::asio::error::eof;
        e.operation = lt::operation_t::file_read;
        return e;
    }
};

class MemoryDisk final : public lt::disk_interface, public lt::buffer_allocator_interface {
public:
    MemoryDisk(lt::io_context& io, std::shared_ptr<StoreRegistry> stores) : io_(io), stores_(std::move(stores)) {}

    lt::storage_holder new_torrent(lt::storage_params const& p, std::shared_ptr<void> const&) override {
        std::shared_ptr<PieceStore> store = stores_->Find(p.path);
        if (!store) store = std::make_shared<PieceStore>();
        auto storage = std::make_unique<Storage>(Storage{p.files, std::move(store)});
        size_t slot = 0;
        while (slot < torrents_.size() && torrents_[slot]) ++slot;
        if (slot == torrents_.size())
            torrents_.push_back(std::move(storage));
        else
            torrents_[slot] = std::move(storage);
        return lt::storage_holder(lt::storage_index_t(static_cast<uint32_t>(slot)), *this);
    }

    void remove_torrent(lt::storage_index_t idx) override { torrents_[Slot(idx)].reset(); }

    void async_read(lt::storage_index_t idx, lt::peer_request const& r,
                    std::function<void(lt::disk_buffer_holder, lt::storage_error const&)> handler,
                    lt::disk_job_flags_t) override {
        // A copy: the piece may leave the cache before libtorrent has sent the block.
        Storage& s = *torrents_[Slot(idx)];
        char* copy = nullptr;
        {
            std::lock_guard lock(s.store->mutex);
            const auto it = s.store->pieces.find(static_cast<int>(r.piece));
            if (it != s.store->pieces.end() && r.start >= 0 && r.length > 0 &&
                static_cast<size_t>(r.start) + static_cast<size_t>(r.length) <= it->second.data.size()) {
                copy = new char[static_cast<size_t>(r.length)];
                std::memcpy(copy, it->second.data.data() + r.start, static_cast<size_t>(r.length));
            }
        }
        const int length = copy ? r.length : 0;
        boost::asio::post(io_, [this, handler = std::move(handler), copy, length] {
            handler(copy ? lt::disk_buffer_holder(*this, copy, length) : lt::disk_buffer_holder(),
                    copy ? lt::storage_error() : Storage::Missing());
        });
    }

    bool async_write(lt::storage_index_t idx, lt::peer_request const& r, char const* buf,
                     std::shared_ptr<lt::disk_observer>, std::function<void(lt::storage_error const&)> handler,
                     lt::disk_job_flags_t) override {
        torrents_[Slot(idx)]->Write(r, buf);
        boost::asio::post(io_, [handler = std::move(handler)] { handler(lt::storage_error()); });
        return false;
    }

    void async_hash(lt::storage_index_t idx, lt::piece_index_t piece, lt::span<lt::sha256_hash> v2,
                    lt::disk_job_flags_t,
                    std::function<void(lt::piece_index_t, lt::sha1_hash const&, lt::storage_error const&)> handler)
        override {
        Storage& s = *torrents_[Slot(idx)];
        lt::sha1_hash hash;
        lt::storage_error error;
        {
            std::lock_guard lock(s.store->mutex);
            const auto it = s.store->pieces.find(static_cast<int>(piece));
            if (it == s.store->pieces.end()) {
                error = Storage::Missing();
            } else {
                const std::vector<char>& data = it->second.data;
                if (!v2.empty()) {
                    const int size = s.files.piece_size2(piece);
                    const int blocks = s.files.blocks_in_piece2(piece);
                    for (int k = 0, offset = 0; k < blocks; ++k, offset += lt::default_block_size) {
                        const int length = std::min(lt::default_block_size, size - offset);
                        lt::hasher256 h;
                        h.update({data.data() + offset, length});
                        v2[k] = h.final();
                    }
                }
                hash = lt::hasher(data).final();
            }
        }
        boost::asio::post(io_, [handler = std::move(handler), piece, hash, error] { handler(piece, hash, error); });
    }

    void async_hash2(lt::storage_index_t idx, lt::piece_index_t piece, int offset, lt::disk_job_flags_t,
                     std::function<void(lt::piece_index_t, lt::sha256_hash const&, lt::storage_error const&)> handler)
        override {
        Storage& s = *torrents_[Slot(idx)];
        lt::sha256_hash hash;
        lt::storage_error error;
        {
            std::lock_guard lock(s.store->mutex);
            const auto it = s.store->pieces.find(static_cast<int>(piece));
            const int length = std::min(lt::default_block_size, s.files.piece_size2(piece) - offset);
            if (it == s.store->pieces.end() || offset < 0 || length <= 0 ||
                static_cast<size_t>(offset + length) > it->second.data.size())
                error = Storage::Missing();
            else
                hash = lt::hasher256(lt::span<char const>(it->second.data.data() + offset, length)).final();
        }
        boost::asio::post(io_, [handler = std::move(handler), piece, hash, error] { handler(piece, hash, error); });
    }

    // There are no files: the rest only answers.
    void async_move_storage(lt::storage_index_t, std::string path, lt::move_flags_t,
                            std::function<void(lt::status_t, std::string const&, lt::storage_error const&)> handler)
        override {
        boost::asio::post(io_, [handler = std::move(handler), path = std::move(path)] {
            handler(lt::status_t::fatal_disk_error, path,
                    lt::storage_error(lt::error_code(boost::system::errc::operation_not_supported,
                                                     lt::generic_category())));
        });
    }
    void async_release_files(lt::storage_index_t, std::function<void()> handler) override {
        if (handler) boost::asio::post(io_, std::move(handler));
    }
    void async_delete_files(lt::storage_index_t, lt::remove_flags_t,
                            std::function<void(lt::storage_error const&)> handler) override {
        boost::asio::post(io_, [handler = std::move(handler)] { handler(lt::storage_error()); });
    }
    void async_check_files(lt::storage_index_t, lt::add_torrent_params const*,
                           lt::aux::vector<std::string, lt::file_index_t>,
                           std::function<void(lt::status_t, lt::storage_error const&)> handler) override {
        boost::asio::post(io_, [handler = std::move(handler)] { handler(lt::status_t::no_error, lt::storage_error()); });
    }
    void async_rename_file(lt::storage_index_t, lt::file_index_t index, std::string name,
                           std::function<void(std::string const&, lt::file_index_t, lt::storage_error const&)> handler)
        override {
        boost::asio::post(io_, [handler = std::move(handler), name = std::move(name), index] {
            handler(name, index, lt::storage_error());
        });
    }
    void async_stop_torrent(lt::storage_index_t, std::function<void()> handler) override {
        if (handler) boost::asio::post(io_, std::move(handler));
    }
    void async_set_file_priority(
        lt::storage_index_t, lt::aux::vector<lt::download_priority_t, lt::file_index_t> priorities,
        std::function<void(lt::storage_error const&, lt::aux::vector<lt::download_priority_t, lt::file_index_t>)>
            handler) override {
        boost::asio::post(io_, [handler = std::move(handler), priorities = std::move(priorities)]() mutable {
            handler(lt::storage_error(), std::move(priorities));
        });
    }
    void async_clear_piece(lt::storage_index_t idx, lt::piece_index_t piece,
                           std::function<void(lt::piece_index_t)> handler) override {
        // It failed its hash check, or was evicted (Moonbow's evict_pieces).
        torrents_[Slot(idx)]->store->Drop(static_cast<int>(piece));
        boost::asio::post(io_, [handler = std::move(handler), piece] { handler(piece); });
    }
    void update_stats_counters(lt::counters&) const override {}
    std::vector<lt::open_file_state> get_status(lt::storage_index_t) const override { return {}; }
    void abort(bool) override {}
    void submit_jobs() override {}
    void settings_updated() override {}

    void free_disk_buffer(char* buf) override { delete[] buf; }

private:
    static size_t Slot(lt::storage_index_t idx) { return static_cast<size_t>(static_cast<uint32_t>(idx)); }

    lt::io_context& io_;
    std::shared_ptr<StoreRegistry> stores_;
    std::vector<std::unique_ptr<Storage>> torrents_;  // network thread only
};

}  // namespace

std::unique_ptr<lt::disk_interface> MakeMemoryDisk(lt::io_context& io, std::shared_ptr<StoreRegistry> stores) {
    return std::make_unique<MemoryDisk>(io, std::move(stores));
}

}  // namespace torrent
