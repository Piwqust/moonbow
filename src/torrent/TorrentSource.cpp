#include "torrent/TorrentSource.h"

#include "library/MediaTypes.h"

#include <windows.h>
#include <shlwapi.h>

#include <algorithm>
#include <climits>
#include <cwctype>
#include <map>

namespace torrent {

namespace {

constexpr std::wstring_view kScheme = L"torrent://";

bool StartsWithNoCase(std::wstring_view s, std::wstring_view prefix) {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (std::towlower(s[i]) != std::towlower(prefix[i])) return false;
    return true;
}

std::wstring_view Trimmed(std::wstring_view s) {
    while (!s.empty() && (std::iswspace(s.front()) || s.front() == L'"')) s.remove_prefix(1);
    while (!s.empty() && (std::iswspace(s.back()) || s.back() == L'"')) s.remove_suffix(1);
    return s;
}

bool IsHex(wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'); }

bool IsBase32(wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'2' && c <= L'7'); }

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

}  // namespace

Proxy ParseProxy(std::string_view text) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    if (text.empty()) return {};
    const Proxy invalid{ProxyKind::Invalid, {}, 0};
    if (const size_t scheme = text.find("://"); scheme != std::string_view::npos) {
        std::string name(text.substr(0, scheme));
        for (char& c : name) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        if (name != "socks5" && name != "socks5h") return invalid;
        text.remove_prefix(scheme + 3);
    }
    while (!text.empty() && text.back() == '/') text.remove_suffix(1);
    std::string_view host, port;
    if (!text.empty() && text.front() == '[') {
        const size_t close = text.find(']');
        if (close == std::string_view::npos || text.substr(close + 1, 1) != ":") return invalid;
        host = text.substr(1, close - 1);
        port = text.substr(close + 2);
    } else {
        const size_t colon = text.find(':');
        if (colon == std::string_view::npos || text.find(':', colon + 1) != std::string_view::npos) return invalid;
        host = text.substr(0, colon);
        port = text.substr(colon + 1);
    }
    if (host.empty() || host.find_first_of(" \t@/?#[]") != std::string_view::npos) return invalid;
    if (port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string_view::npos) return invalid;
    int number = 0;
    for (const char c : port) number = number * 10 + (c - '0');
    if (number < 1 || number > 65535) return invalid;
    return {ProxyKind::Socks5, std::string(host), number};
}

std::wstring AsMagnet(std::wstring_view text) {
    const std::wstring_view s = Trimmed(text);
    if (StartsWithNoCase(s, L"magnet:?")) {
        // A BitTorrent info hash must be in it: other magnet kinds (eDonkey...) are not torrents.
        std::wstring lower(s);
        for (wchar_t& c : lower) c = static_cast<wchar_t>(std::towlower(c));
        if (lower.find(L"xt=urn:btih:") == std::wstring::npos && lower.find(L"xt=urn:btmh:") == std::wstring::npos)
            return {};
        // A link copied with line breaks or spaces after it keeps only the link.
        const size_t end = s.find_first_of(L" \t\r\n");
        return std::wstring(s.substr(0, end));
    }
    const bool hex = s.size() == 40 && std::all_of(s.begin(), s.end(), IsHex);
    // 32 letters alone could be a word; a real base32 hash also has digits.
    const bool base32 = s.size() == 32 && std::all_of(s.begin(), s.end(), IsBase32) &&
                        std::any_of(s.begin(), s.end(), [](wchar_t c) { return c >= L'2' && c <= L'7'; });
    return hex || base32 ? L"magnet:?xt=urn:btih:" + std::wstring(s) : std::wstring();
}

bool IsTorrentFile(std::wstring_view path) {
    constexpr std::wstring_view ext = L".torrent";
    return path.size() > ext.size() && path.find(L"://") == std::wstring_view::npos &&
           !StartsWithNoCase(path, L"magnet:") && StartsWithNoCase(path.substr(path.size() - ext.size()), ext);
}

bool IsTorrentInput(std::wstring_view text) { return IsTorrentFile(text) || !AsMagnet(text).empty(); }

std::wstring StreamUrl(std::string_view hash, int file, std::wstring_view fileName) {
    std::wstring url(kScheme);
    url.append(hash.begin(), hash.end());
    url += L'/' + std::to_wstring(file) + L'/';
    const size_t slash = fileName.find_last_of(L"/\\");
    if (slash != std::wstring_view::npos) fileName.remove_prefix(slash + 1);
    // The name is only for display; ';' separates mpv's file lists.
    for (const wchar_t c : fileName) url += c < 32 ? L' ' : c == L';' ? L'_' : c;
    return url;
}

bool IsStreamUrl(std::wstring_view url) { return StartsWithNoCase(url, kScheme); }

bool ParseStreamUrl(std::wstring_view url, std::string* hash, int* file) {
    if (!IsStreamUrl(url)) return false;
    url.remove_prefix(kScheme.size());
    const size_t a = url.find(L'/');
    if (a != 40) return false;
    const size_t b = url.find(L'/', a + 1);
    if (b == std::wstring_view::npos || b == a + 1 || b - a > 8) return false;
    std::string h;
    for (size_t i = 0; i < a; ++i) {
        if (!IsHex(url[i])) return false;
        h += static_cast<char>(std::towlower(url[i]));
    }
    int n = 0;
    for (size_t i = a + 1; i < b; ++i) {
        if (url[i] < L'0' || url[i] > L'9') return false;
        n = n * 10 + (url[i] - L'0');
    }
    if (hash) *hash = std::move(h);
    if (file) *file = n;
    return true;
}

std::wstring StreamFileName(std::wstring_view url) {
    if (!ParseStreamUrl(url, nullptr, nullptr)) return {};
    return std::wstring(url.substr(url.find_last_of(L'/') + 1));
}

WindowPlan PlanWindow(const std::vector<ReadPos>& readers, const std::vector<int>& cached, int64_t pieceBytes,
                      int64_t budget) {
    WindowPlan plan;
    if (pieceBytes <= 0) return plan;
    const int budgetPieces = static_cast<int>(std::clamp<int64_t>(budget / pieceBytes, 1, INT_MAX / 2));
    // Honor the byte budget whenever at least 4 pieces fit; keep a 4-piece working floor otherwise.
    const int capacity = std::max(4, budgetPieces);
    const auto piecesFor = [pieceBytes](int64_t bytes) {
        return static_cast<int>((bytes + pieceBytes - 1) / pieceBytes);
    };
    const int reading = static_cast<int>(std::count_if(readers.begin(), readers.end(),
                                                       [](const ReadPos& r) { return r.reading; }));
    const int ahead = reading == 0 ? 0 : std::max(1, capacity * 3 / 4 / reading);
    const int urgent = std::min(ahead, std::clamp(piecesFor(8 << 20), 4, 24));
    const int pin = std::clamp(piecesFor(2 << 20), 1, 4);

    std::map<int, int> wanted;  // piece -> priority
    const auto want = [&wanted](int piece, int priority) {
        int& p = wanted[piece];
        p = std::max(p, priority);
    };
    for (const ReadPos& r : readers) {
        if (!r.reading) continue;
        const int end = std::min(r.last, r.piece + ahead - 1);
        for (int i = std::max(r.first, r.piece); i <= end; ++i) {
            const bool soon = i < r.piece + urgent;
            want(i, soon ? 7 : 4);
            if (soon && std::find(plan.urgent.begin(), plan.urgent.end(), i) == plan.urgent.end())
                plan.urgent.push_back(i);
        }
        for (int k = 0; k < pin; ++k) {
            if (r.first + k <= r.last) want(r.first + k, 6);
            if (r.last - k >= r.first) want(r.last - k, 6);
        }
    }
    plan.wanted.assign(wanted.begin(), wanted.end());

    // Room for what is wanted and not here yet; the farthest from any reader leaves first.
    size_t total = wanted.size();
    std::vector<std::pair<int64_t, int>> spare;  // distance, piece
    for (const int c : cached) {
        if (wanted.count(c)) continue;
        ++total;
        int64_t distance = INT64_MAX / 2;
        for (const ReadPos& r : readers) {
            if (!r.reading || c < r.first || c > r.last) continue;
            // What lies behind counts twice: playback goes forward.
            const int64_t d = c < r.piece ? 2ll * (r.piece - c) : c - r.piece;
            distance = std::min(distance, d);
        }
        spare.emplace_back(distance, c);
    }
    std::sort(spare.begin(), spare.end(), [](const auto& a, const auto& b) { return a > b; });
    for (const auto& [distance, piece] : spare) {
        if (total <= static_cast<size_t>(capacity)) break;
        plan.evict.push_back(piece);
        --total;
    }
    return plan;
}

// --- Entry --------------------------------------------------------------------------------

int64_t Entry::TotalSize() const {
    int64_t total = 0;
    for (const File& f : files) total += f.size;
    return total;
}

const File* Entry::Find(int index) const {
    for (const File& f : files)
        if (f.index == index) return &f;
    return nullptr;
}

std::vector<File> PlayableFiles(const Entry& entry) {
    std::vector<File> video, audio;
    int64_t largest = 0;
    for (const File& f : entry.files) {
        const library::MediaKind kind = library::KindOf(f.path);
        if (kind == library::MediaKind::Video) {
            video.push_back(f);
            largest = std::max(largest, f.size);
        } else if (kind == library::MediaKind::Audio) {
            audio.push_back(f);
        }
    }
    // "Sample.mkv" next to the film: not an episode.
    video.erase(std::remove_if(video.begin(), video.end(),
                               [largest](const File& f) {
                                   return f.size < largest / 4 && Lower(f.path).find(L"sample") != std::wstring::npos;
                               }),
                video.end());
    std::vector<File>& out = video.empty() ? audio : video;
    std::sort(out.begin(), out.end(),
              [](const File& a, const File& b) { return StrCmpLogicalW(a.path.c_str(), b.path.c_str()) < 0; });
    return out;
}

std::vector<File> CompanionFiles(const Entry& entry, const File& video, bool subtitles) {
    std::vector<File> out;
    if (library::KindOf(video.path) != library::MediaKind::Video) return out;
    const bool only = PlayableFiles(entry).size() == 1;
    const std::wstring stem = Lower(library::StemOf(video.path));
    for (const File& f : entry.files) {
        if (subtitles ? !library::IsSubtitlePath(f.path) : library::KindOf(f.path) != library::MediaKind::Audio)
            continue;
        const std::wstring other = Lower(library::StemOf(f.path));
        // "Show.E01.rus" belongs to "Show.E01"; "Show.E010" does not belong to "Show.E01".
        const bool named = other.size() >= stem.size() && other.compare(0, stem.size(), stem) == 0 &&
                           (other.size() == stem.size() || !std::iswalnum(other[stem.size()]));
        if (only || named) out.push_back(f);
        if (out.size() >= 24) break;
    }
    std::sort(out.begin(), out.end(),
              [](const File& a, const File& b) { return StrCmpLogicalW(a.path.c_str(), b.path.c_str()) < 0; });
    return out;
}

}  // namespace torrent
