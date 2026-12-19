#include "Util.h"

#include "library/MediaLibrary.h"
#include "anim/Animation.h"
#include "library/MediaTypes.h"

#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cwchar>

namespace {

std::atomic<bool> g_listHidden{false};  // SetListHiddenFiles

bool LeftOut(DWORD attributes) {
    return !g_listHidden && (attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM));
}

}  // namespace

void SetListHiddenFiles(bool show) {
    g_listHidden = show;
}

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string WideToUtf8(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring FormatTime(double seconds, bool withHours) {
    if (!std::isfinite(seconds) || seconds < 0) seconds = 0;
    auto total = static_cast<long long>(seconds);
    long long h = total / 3600, m = (total / 60) % 60, s = total % 60;
    wchar_t buf[32];
    if (withHours)
        swprintf_s(buf, L"%02lld:%02lld:%02lld", h, m, s);
    else
        swprintf_s(buf, L"%lld:%02lld", m + h * 60, s);
    return buf;
}

std::wstring FormatTimecode(double seconds, double fps) {
    if (!std::isfinite(seconds) || seconds < 0) seconds = 0;
    const double rate = std::isfinite(fps) && fps > 1.0 && fps <= 240.0 ? fps : 24.0;
    const int rateInt = std::max(1, static_cast<int>(std::llround(rate)));
    const long long totalFrames = std::max(0LL, static_cast<long long>(std::floor(seconds * rate + 1e-6)));
    const long long f = totalFrames % rateInt;
    const long long totalSec = totalFrames / rateInt;
    const long long h = totalSec / 3600;
    const long long m = (totalSec / 60) % 60;
    const long long s = totalSec % 60;
    wchar_t buf[32];
    swprintf_s(buf, L"%02lld:%02lld:%02lld:%02lld", h, m, s, f);
    return buf;
}

std::wstring FileNameOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::vector<std::wstring> ListSiblingMedia(const std::wstring& path, std::string_view order) {
    std::vector<std::wstring> files;
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return files;
    std::wstring dir = path.substr(0, slash + 1);
    const bool animations = library::IsAnimationPath(path);

    std::vector<library::FileEntry> found;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(library::LongPath(dir + L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch,
                                nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return files;
    auto ticks = [](FILETIME t) { return (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (LeftOut(fd.dwFileAttributes) && _wcsicmp(fd.cFileName, path.c_str() + slash + 1) != 0) continue;
        // All entries share a directory. Natural sorting only needs to compare the names.
        if (animations ? anim::IsAnimationFile(dir + fd.cFileName) : library::IsMediaPath(fd.cFileName))
            found.push_back({fd.cFileName, ticks(fd.ftLastWriteTime), ticks(fd.ftCreationTime),
                             (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow});
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    library::SortFileEntries(found, order);
    files.reserve(found.size());
    for (const auto& f : found) files.push_back(dir + f.path);
    return files;
}

namespace {

constexpr size_t kMaxWalkFiles = 5000;
constexpr int kMaxWalkFolders = 10000;

// `any`: a name of the kind to list (ListSiblingMedia).
void WalkMedia(const std::wstring& dir, bool recursive, std::string_view order, const wchar_t* any, int& visited,
               std::vector<std::wstring>& out) {
    std::wstring probe = dir;
    if (!probe.empty() && probe.back() != L'\\') probe += L'\\';
    for (std::wstring& f : ListSiblingMedia(probe + any, order)) out.push_back(std::move(f));  // lists the folder of a path
    if (!recursive) return;
    std::vector<std::wstring> subdirs;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(library::LongPath(probe + L"*").c_str(), FindExInfoBasic, &fd,
                                FindExSearchLimitToDirectories, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || LeftOut(fd.dwFileAttributes)) continue;
            // Cloud folders (OneDrive) are reparse points too, but not links: they are walked.
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(fd.dwReserved0)) continue;
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            subdirs.push_back(probe + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(subdirs.begin(), subdirs.end(),
              [](const std::wstring& a, const std::wstring& b) { return StrCmpLogicalW(a.c_str(), b.c_str()) < 0; });
    for (const auto& sub : subdirs) {
        if (out.size() > kMaxWalkFiles || visited >= kMaxWalkFolders) break;
        ++visited;
        WalkMedia(sub, true, order, any, visited, out);
    }
}

}  // namespace

std::vector<std::wstring> MediaInFolder(const std::wstring& dir, bool recursive, std::string_view order) {
    std::vector<std::wstring> out;
    for (const wchar_t* any : {L"x", L"x.svg"}) {
        int visited = 0;
        if (out.empty()) WalkMedia(dir, recursive, order, any, visited, out);
    }
    return out;
}

std::wstring KnownFolderPath(REFKNOWNFOLDERID id, const wchar_t* sub) {
    PWSTR base = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &base))) return {};
    std::wstring path = base;
    CoTaskMemFree(base);
    if (sub && *sub) {
        path += L'\\';
        path += sub;
        SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
    }
    return path;
}

std::wstring ExeDir() {
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    std::wstring path(buf, n);
    size_t slash = path.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
}
