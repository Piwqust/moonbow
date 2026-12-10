#include "LoudnessStore.h"

#include "MediaTypes.h"

#include "../core/Json.h"
#include "../core/Paths.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace library {

namespace {

constexpr const wchar_t* kFile = L"loudness.json";

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

bool FileStamp(const std::wstring& path, uint64_t* size, int64_t* mtime) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(LongPath(path).c_str(), GetFileExInfoStandard, &a) ||
        (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return false;
    *size = (static_cast<uint64_t>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
    *mtime = FileTimeToUnixMs((static_cast<uint64_t>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime);
    return true;
}

LoudnessStore::~LoudnessStore() {
    if (loaded_) Flush();
}

bool LoudnessStore::Load() {
    loaded_ = true;
    records_.clear();
    dirty_ = false;
    readOnly_ = false;
    lastWriteMs_ = NowMs();
    const std::wstring path = DataFilePath(kFile);
    std::string text;
    if (!json::ReadFileUtf8(path, &text)) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return true;
        readOnly_ = true;  // locked by a backup or sync tool: saving now would wipe it
        return false;
    }
    std::optional<json::Value> doc = json::Parse(text);
    const json::Value* files = doc && doc->IsObject() ? doc->Find("files") : nullptr;
    if (!doc || !doc->IsObject() || (files && !files->IsArray())) {
        BackupCorruptFile(path);  // the next save would overwrite it
        return false;
    }
    if (!files) return true;
    records_.reserve(files->size());
    for (const json::Value& v : files->AsArray()) {
        Entry e;
        e.path = NormalizePath(v.GetWString("path"));
        if (e.path.empty()) continue;
        e.record.size = static_cast<uint64_t>(std::max<int64_t>(0, v.GetInt("size")));
        e.record.mtime = v.GetInt("mtime");
        if (const json::Value* n = v.Find("lufs")) {
            // Not a loudness: the song is measured again.
            if (!n->IsNumber() || !std::isfinite(n->AsNumber()) || n->AsNumber() < -70.0 || n->AsNumber() > 10.0) continue;
            e.record.lufs = n->AsNumber();
        }
        records_[PathKey(e.path)] = std::move(e);
    }
    return true;
}

bool LoudnessStore::Save() {
    if (readOnly_) return false;
    json::Value files = json::Value::MakeArray();
    files.MutArray().reserve(records_.size());
    for (const auto& [key, e] : records_) {
        json::Value v = json::Value::MakeObject();
        v.Set("path", json::ToUtf8(e.path));
        if (e.record.lufs) v.Set("lufs", *e.record.lufs);
        v.Set("size", static_cast<int64_t>(e.record.size));
        v.Set("mtime", e.record.mtime);
        files.Push(std::move(v));
    }
    json::Value doc = json::Value::MakeObject();
    doc.Set("version", 1);
    doc.Set("files", std::move(files));
    // Compact: a record per song of the library, and no one edits this by hand.
    if (!json::WriteFileAtomic(DataFilePath(kFile), json::Serialize(doc))) return false;
    dirty_ = false;
    lastWriteMs_ = NowMs();
    return true;
}

bool LoudnessStore::Flush(bool periodic) {
    return !WriteDue(dirty_, periodic, NowMs(), lastWriteMs_) || Save();
}

const LoudnessRecord* LoudnessStore::Find(const std::wstring& path) const {
    if (path.empty()) return nullptr;
    auto it = records_.find(PathKey(path));
    return it == records_.end() ? nullptr : &it->second.record;
}

bool LoudnessStore::Put(const std::wstring& path, const LoudnessRecord& record) {
    if (path.empty()) return false;
    std::wstring key = PathKey(path);
    auto it = records_.find(key);
    if (it != records_.end() && it->second.record == record) return false;
    Entry& e = records_[std::move(key)];
    e.path = NormalizePath(path);
    e.record = record;
    dirty_ = true;
    return true;
}

bool LoudnessMeasurable(const MediaItem& song, const LoudnessLeaveOut& leaveOut) {
    // Reading a cloud placeholder would download it; an offline file is not there; a damaged one has nothing to measure.
    if (song.kind != MediaKind::Audio || song.offline || song.cloud || song.damaged || song.duration > kLoudnessMaxSeconds)
        return false;
    return !leaveOut || !leaveOut(song.path);
}

bool LoudnessCurrent(const LoudnessRecord& record, const MediaItem& song) {
    return record.size == song.size && record.mtime == song.mtime;
}

std::vector<LoudnessJob> LoudnessQueue(const std::vector<const MediaItem*>& songs, const LoudnessStore& store,
                                       const LoudnessLeaveOut& leaveOut, LoudnessTally* tally) {
    std::vector<LoudnessJob> jobs;
    LoudnessTally t;
    for (const MediaItem* m : songs) {
        if (!LoudnessMeasurable(*m, leaveOut)) continue;
        ++t.songs;
        const LoudnessRecord* r = store.Find(m->path);
        if (r && LoudnessCurrent(*r, *m)) {
            ++(r->lufs ? t.measured : t.failed);
            continue;
        }
        jobs.push_back({m->path, m->size, m->mtime, m->duration});
    }
    if (tally) *tally = t;
    return jobs;
}

std::optional<double> AlbumLoudness(const std::vector<AlbumTrack>& tracks) {
    if (tracks.empty()) return std::nullopt;
    double total = 0;
    for (const AlbumTrack& t : tracks) {
        if (!t.lufs) return std::nullopt;
        total += std::max(0.0, t.seconds);
    }
    double energy = 0;
    for (const AlbumTrack& t : tracks)
        energy += (total > 0 ? std::max(0.0, t.seconds) : 1.0) * std::pow(10.0, *t.lufs / 10.0);
    return 10.0 * std::log10(energy / (total > 0 ? total : static_cast<double>(tracks.size())));
}

}  // namespace library
