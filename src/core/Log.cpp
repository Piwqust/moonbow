#include "Log.h"
#include "Paths.h"

#include <windows.h>

#include <share.h>

#include <algorithm>
#include <cstdio>
#include <mutex>

namespace {

constexpr long long kMaxBytes = 4 << 20;

std::mutex g_mutex;
FILE* g_file = nullptr;
long long g_written = 0;

}  // namespace

std::wstring LogDir() {
    std::wstring dir = DataDir();
    if (dir.empty()) return dir;
    dir += L"\\logs";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

void OpenLog(std::wstring_view version) {
    if (DataDirReadOnly()) return;
    const std::wstring dir = LogDir();
    if (dir.empty()) return;
    const std::wstring path = dir + L"\\moonbow.log";
    {
        std::lock_guard lock(g_mutex);
        if (g_file) return;
        MoveFileExW(path.c_str(), (dir + L"\\moonbow.1.log").c_str(), MOVEFILE_REPLACE_EXISTING);
        g_file = _wfsopen(path.c_str(), L"wb", _SH_DENYWR);  // others can read it while Moonbow runs
        g_written = 0;
    }
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto rtlGetVersion = ntdll ? reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
    OSVERSIONINFOW os{};
    os.dwOSVersionInfoSize = sizeof os;
    if (rtlGetVersion) rtlGetVersion(&os);
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[160];
    snprintf(line, sizeof line, "Moonbow %ls, Windows %lu.%lu.%lu, %04u-%02u-%02u", std::wstring(version).c_str(),
             os.dwMajorVersion, os.dwMinorVersion, os.dwBuildNumber, t.wYear, t.wMonth, t.wDay);
    Log(line);
}

std::string RedactSecrets(std::string_view line) {
    constexpr std::string_view kHidden = "***", kMagnet = "magnet:?", kScheme = "://";
    // An address runs to the next blank, quote or angle bracket.
    auto ends = [](char c) { return static_cast<unsigned char>(c) <= ' ' || c == '"' || c == '\'' || c == '<' || c == '>'; };
    std::string out;
    size_t done = 0;  // the line up to here is in `out`
    for (;;) {
        const size_t magnet = line.find(kMagnet, done), scheme = line.find(kScheme, done);
        const size_t at = std::min(magnet, scheme);
        if (at == std::string_view::npos) break;
        size_t from = at + (at == magnet ? kMagnet.size() : kScheme.size()), end = from;
        while (end < line.size() && !ends(line[end])) ++end;
        out.append(line, done, from - done);
        done = end;
        if (at == magnet) {
            if (from < end) out += kHidden;
            continue;
        }
        // The user part ends at the last "@" before the path. A password may hold "?" or "#" unencoded;
        // with a "?" in front of the "@" it can't be told from a query, so the whole address goes.
        const std::string_view authority = line.substr(from, std::min(line.find('/', from), end) - from);
        if (const size_t user = authority.rfind('@'); user != std::string_view::npos) {
            out += kHidden;
            if (authority.substr(0, user).find('?') != std::string_view::npos) continue;
            out += '@';
            from += user + 1;
        }
        const size_t query = line.find('?', from);
        if (query != std::string_view::npos && query + 1 < end) {
            out.append(line, from, query + 1 - from);
            out += kHidden;
        } else {
            out.append(line, from, end - from);
        }
    }
    out.append(line, done);
    return out;
}

void Log(std::string_view line) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[16];
    const int n = snprintf(stamp, sizeof stamp, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    const std::string clean = RedactSecrets(line);
    std::lock_guard lock(g_mutex);
    if (!g_file || g_written > kMaxBytes) return;
    fwrite(stamp, 1, n, g_file);
    fwrite(clean.data(), 1, clean.size(), g_file);
    fputs("\r\n", g_file);
    g_written += n + static_cast<long long>(clean.size()) + 2;
    if (g_written > kMaxBytes) fputs("... 4 MB reached, the rest of this session is not logged\r\n", g_file);
    fflush(g_file);  // a crash right after must not lose the line
}

void CloseLog() {
    std::lock_guard lock(g_mutex);
    if (g_file) fclose(g_file);
    g_file = nullptr;
}
