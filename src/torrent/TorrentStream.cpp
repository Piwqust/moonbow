#include "torrent/TorrentStream.h"

#include "core/Json.h"
#include "torrent/TorrentEngine.h"

#include <mpv/stream_cb.h>

namespace torrent {

namespace {

Stream* Of(void* cookie) { return static_cast<Stream*>(cookie); }

int64_t ReadFn(void* cookie, char* buffer, uint64_t bytes) { return Of(cookie)->Read(buffer, bytes); }

int64_t SeekFn(void* cookie, int64_t offset) {
    const int64_t at = Of(cookie)->Seek(offset);
    return at < 0 ? MPV_ERROR_GENERIC : at;
}

int64_t SizeFn(void* cookie) { return Of(cookie)->Size(); }

void CloseFn(void* cookie) { delete Of(cookie); }

void CancelFn(void* cookie) { Of(cookie)->Cancel(); }

int OpenFn(void*, char* uri, mpv_stream_cb_info* info) {
    std::string hash;
    int file = 0;
    if (!ParseStreamUrl(json::ToWide(uri), &hash, &file)) return MPV_ERROR_LOADING_FAILED;
    std::unique_ptr<Stream> stream = Engine::Get().OpenStream(hash, file);
    if (!stream) return MPV_ERROR_LOADING_FAILED;
    info->cookie = stream.release();
    info->read_fn = ReadFn;
    info->seek_fn = SeekFn;
    info->size_fn = SizeFn;
    info->close_fn = CloseFn;
    info->cancel_fn = CancelFn;
    return 0;
}

}  // namespace

bool RegisterMpvProtocol(HMODULE libmpv, mpv_handle* mpv) {
    const auto add = reinterpret_cast<decltype(&::mpv_stream_cb_add_ro)>(GetProcAddress(libmpv, "mpv_stream_cb_add_ro"));
    return add && add(mpv, "torrent", nullptr, OpenFn) >= 0;
}

}  // namespace torrent
