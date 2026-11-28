#pragma once
// Torrent streaming, the parts without libtorrent (unit-tested): what the user can give, the
// address a streamed file plays under, and which pieces to keep in memory.
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace torrent {

// A magnet link for `text`: a magnet link as given, or a bare info hash (40 hex or 32 base32
// characters). Empty for anything else.
std::wstring AsMagnet(std::wstring_view text);
bool IsTorrentFile(std::wstring_view path);  // by the .torrent extension
bool IsTorrentInput(std::wstring_view text);  // a magnet link, an info hash or a .torrent file

// "torrent://<hash>/<file index>/<file name>": the address of one file of an added torrent. It stays
// the same across sessions, so resume points and the history work as for any file. The name is only
// for display.
std::wstring StreamUrl(std::string_view hash, int file, std::wstring_view fileName);
bool IsStreamUrl(std::wstring_view url);
bool ParseStreamUrl(std::wstring_view url, std::string* hash, int* file);
std::wstring StreamFileName(std::wstring_view url);  // the last part, empty when not a stream URL

// --- the proxy ------------------------------------------------------------------------------

enum class ProxyKind { None, Socks5, Invalid };
struct Proxy {
    ProxyKind kind = ProxyKind::None;
    std::string host;
    int port = 0;
};
// The "proxy for torrents" setting: "host:port" or "socks5://host:port", IPv6 as "[::1]:1080"; empty =
// none. Anything else is Invalid: torrents then stay offline, since without the proxy peers, trackers and
// the DHT would see the real IP address.
Proxy ParseProxy(std::string_view setting);

// --- the files of a torrent ----------------------------------------------------------------

struct File {
    int index = 0;      // in the torrent
    std::wstring path;  // inside the torrent, with backslashes
    int64_t size = 0;
};

struct Entry {
    std::string hash;      // 40 lower-case hex characters
    std::wstring name;     // empty until the metadata (or the magnet's display name) is known
    std::string magnet;    // empty when added from a .torrent file
    int64_t added = 0;     // Unix seconds
    int lastFile = -1;     // the file played last
    std::vector<File> files;  // empty until the metadata is known; pad files left out
    bool HasMetadata() const { return !files.empty(); }
    int64_t TotalSize() const;
    const File* Find(int index) const;
};

// What can be played, in Explorer's order: the videos; without any, the audio files. Samples next to
// a film are left out.
std::vector<File> PlayableFiles(const Entry& entry);
// The subtitle and audio files that belong to `video`: named after it, or (when it is the torrent's
// only video) any of them.
std::vector<File> CompanionFiles(const Entry& entry, const File& video, bool subtitles);

// --- what to keep in memory ---------------------------------------------------------------

// One open stream: the piece it reads now and its file's pieces (inclusive). One not being read gets
// nothing: a player keeps every separate dub of a video open, but reads only the one that plays.
struct ReadPos {
    int piece = 0;
    int first = 0;
    int last = 0;
    bool reading = true;
};

struct WindowPlan {
    std::vector<std::pair<int, int>> wanted;  // piece, priority 1..7; every other piece is 0
    std::vector<int> urgent;                  // wanted next, most urgent first (they get deadlines)
    std::vector<int> evict;                   // cached pieces to drop
};

// `readers`: the most recently active first. `cached`: complete pieces in memory.
// The cache holds `budget` bytes: three quarters ahead of the readers, the rest keeps what was just
// played, so a short seek back needs no network. The first and last pieces of each file that is
// being read stay (containers keep their index there).
WindowPlan PlanWindow(const std::vector<ReadPos>& readers, const std::vector<int>& cached, int64_t pieceBytes,
                      int64_t budget);

}  // namespace torrent
