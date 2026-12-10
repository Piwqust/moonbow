#include "SeriesOverrides.h"

#include "MediaTypes.h"

#include "../core/Json.h"
#include "../core/Paths.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace library {

namespace {

constexpr const wchar_t* kFile = L"series.json";
constexpr size_t kMaxPathChars = 4096;  // a path Windows takes is at most 32767; no library has one this long
constexpr size_t kMaxShowChars = 200;

bool g_unreadable = false;  // the file exists but could not be read: saving now would wipe it

// "D:\TV\..." or "\\server\share\...": the only paths a library item can have.
bool IsFullPath(const std::wstring& p) {
    return (p.size() >= 3 && p[1] == L':' && p[2] == L'\\') || p.starts_with(L"\\\\");
}

// One entry of "folders" (path key "folder") or "files" (key "file"); false when it is not usable.
bool ReadEntry(const json::Value& v, const char* pathKey, bool file, std::wstring* path, SeriesOverride* o) {
    if (!v.IsObject()) return false;
    *path = NormalizePath(v.GetWString(pathKey));
    if (path->empty() || path->size() > kMaxPathChars || !IsFullPath(*path) || path->find(L'\0') != std::wstring::npos)
        return false;
    o->file = file;
    o->notSeries = v.GetBool("notSeries");
    o->show = v.GetWString("show").substr(0, kMaxShowChars);
    const double season = v.GetNumber("season", 1);
    o->season = std::isfinite(season) ? static_cast<int>(std::lround(std::clamp(season, 0.0, 99.0))) : 1;
    return true;
}

json::Value Section(bool file) {
    json::Value list = json::Value::MakeArray();
    for (const auto& [path, o] : SeriesOverrides()) {
        if (o.file != file) continue;
        json::Value v = json::Value::MakeObject();
        v.Set(file ? "file" : "folder", json::ToUtf8(path));
        if (o.notSeries) {
            v.Set("notSeries", true);
        } else {
            if (!o.show.empty()) v.Set("show", json::ToUtf8(o.show));
            v.Set("season", o.season);
        }
        list.Push(std::move(v));
    }
    return list;
}

}  // namespace

bool ReadSeriesOverrides(std::string_view text) {
    if (text.size() > kMaxSeriesFileBytes) return false;
    const std::optional<json::Value> doc = json::Parse(text);
    if (!doc || !doc->IsObject()) return false;
    const json::Value* folders = doc->Find("folders");
    const json::Value* files = doc->Find("files");
    if ((folders && !folders->IsArray()) || (files && !files->IsArray())) return false;

    for (const auto& [path, o] : SeriesOverrides()) SetSeriesOverride(path, nullptr);
    for (const bool file : {false, true}) {
        const json::Value* list = file ? files : folders;
        if (!list) continue;
        for (const json::Value& v : list->AsArray()) {
            std::wstring path;
            SeriesOverride o;
            if (!ReadEntry(v, file ? "file" : "folder", file, &path, &o)) continue;
            if (!SetSeriesOverride(path, &o)) return true;  // the limit: the rest is not ours to keep
        }
    }
    return true;
}

std::string WriteSeriesOverrides() {
    json::Value doc = json::Value::MakeObject();
    doc.Set("version", 1);
    doc.Set("folders", Section(false));
    doc.Set("files", Section(true));
    return json::Serialize(doc, true);  // pretty: a few lines, and a person may look at it
}

bool LoadSeriesOverrides() {
    g_unreadable = false;
    const std::wstring path = DataFilePath(kFile);
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) &&
        ((static_cast<uint64_t>(a.nFileSizeHigh) << 32) | a.nFileSizeLow) > kMaxSeriesFileBytes) {
        g_unreadable = true;
        return false;
    }
    std::string text;
    if (!json::ReadFileUtf8(path, &text)) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return true;
        g_unreadable = true;
        return false;
    }
    if (ReadSeriesOverrides(text)) return true;
    BackupCorruptFile(path);  // the next save would overwrite it
    return false;
}

bool SaveSeriesOverrides() {
    return !g_unreadable && json::WriteFileAtomic(DataFilePath(kFile), WriteSeriesOverrides());
}

}  // namespace library
