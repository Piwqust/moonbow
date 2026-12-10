#include "app/StartGuard.h"

#include "app/Stability.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "ui/Host.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>

namespace app {

namespace {

constexpr wchar_t kMarker[] = L"starting";
constexpr size_t kKeepAside = 3;

bool g_begun = false;
std::wstring g_notice;

int ReadCount(const std::wstring& path) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return 0;
    char buf[16] = {};
    const size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    return stability::ParseStartCount(std::string_view(buf, n));
}

void WriteCount(const std::wstring& path, int n) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return;
    fprintf(f, "%d", n);
    fclose(f);
}

// settings.json -> settings.before-safe-<time>.json; the oldest of those beyond three go.
void PutSettingsAside() {
    const std::wstring from = DataFilePath(L"settings.json");
    if (from.empty() || GetFileAttributesW(from.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[64];
    swprintf_s(name, L"settings.before-safe-%04u%02u%02u-%02u%02u%02u.json", t.wYear, t.wMonth, t.wDay, t.wHour,
               t.wMinute, t.wSecond);
    const std::wstring to = DataFilePath(name);
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        Log("safe start: the settings file could not be put aside, error " + std::to_string(GetLastError()));
        return;
    }
    g_notice = DataFileDisplayPath(name);
    Log("safe start: the settings are kept as " + json::ToUtf8(g_notice));

    std::vector<std::wstring> kept;  // names sort by time
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW(DataFilePath(L"settings.before-safe-*.json").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do kept.emplace_back(fd.cFileName);
    while (FindNextFileW(find, &fd));
    FindClose(find);
    std::sort(kept.begin(), kept.end());
    for (size_t i = 0; i + kKeepAside < kept.size(); ++i) DeleteFileW(DataFilePath(kept[i]).c_str());
}

}  // namespace

void BeginStart(const std::vector<std::wstring>& args) {
    const bool forced = std::find(args.begin(), args.end(), L"--safe") != args.end();
    if (ui::Host::Automation() && !forced && GetEnvironmentVariableW(L"MOONBOW_TEST_SAFESTART", nullptr, 0) == 0) return;
    if (DataDirReadOnly()) return;
    const std::wstring marker = DataFilePath(kMarker);
    if (marker.empty()) return;
    const int unfinished = ReadCount(marker);
    const stability::StartMode mode = stability::DecideStart(unfinished, forced);
    WriteCount(marker, unfinished + 1);
    g_begun = true;
    if (mode == stability::StartMode::Safe) {
        Log("safe start: " + std::string(forced ? "asked for with --safe" : std::to_string(unfinished) + " starts in a row did not finish"));
        PutSettingsAside();
    }
}

void EndStart() {
    if (!g_begun) return;
    g_begun = false;
    DeleteFileW(DataFilePath(kMarker).c_str());
}

std::wstring TakeSafeStartNotice() {
    std::wstring n = std::move(g_notice);
    g_notice.clear();
    return n;
}

}  // namespace app
