#pragma once
// What the loudness scan has measured for each music file, and what it still has to measure
// (Settings > Audio > Loudness, "Measure Loudness" on the music pages).
// %APPDATA%\Moonbow\loudness.json. The music files themselves are never written to.
//
// A record keeps the file's size and modified time from when it was measured, so a changed file is
// measured again. A file that could not be measured is kept the same way, without a value, so it is
// not tried on every run.
//
// UI thread only. A scan adds a record per song, so the store is written at most every 10 s while it
// runs (WriteDue), and at once at its end and at exit: call Flush(true) from a timer, Flush() at the
// end (the destructor flushes when Load() was called). Like the other stores: a file that can't be
// read is never overwritten, one of the wrong shape is backed up as loudness.corrupt-<time>.json.

#include "MediaLibrary.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace library {

struct LoudnessRecord {
    std::optional<double> lufs;  // EBU R128 integrated loudness; none: the file could not be measured
    uint64_t size = 0;           // of the file when it was measured
    int64_t mtime = 0;           // its modified time then, Unix ms
    bool operator==(const LoudnessRecord&) const = default;
};

// Size and modified time of a file now, in the form the library scan keeps them in MediaItem.
bool FileStamp(const std::wstring& path, uint64_t* size, int64_t* mtime);

class LoudnessStore {
public:
    static constexpr int64_t kWriteGapMs = 10000;

    // The write policy: something changed and, for a timer's call, the last write is 10 s behind.
    static bool WriteDue(bool dirty, bool periodic, int64_t nowMs, int64_t lastWriteMs) {
        return dirty && (!periodic || nowMs - lastWriteMs >= kWriteGapMs);
    }

    LoudnessStore() = default;
    ~LoudnessStore();
    LoudnessStore(const LoudnessStore&) = delete;
    LoudnessStore& operator=(const LoudnessStore&) = delete;

    bool Load();  // missing file = empty store
    bool Save();
    // Writes when WriteDue; true when nothing was due or the write worked.
    bool Flush(bool periodic = false);
    bool Loaded() const { return loaded_; }
    bool Dirty() const { return dirty_; }
    size_t size() const { return records_.size(); }

    // O(1). nullptr when the file was never measured. The record may be of an older file: see LoudnessCurrent.
    const LoudnessRecord* Find(const std::wstring& path) const;
    // Returns true when the stored value changed.
    bool Put(const std::wstring& path, const LoudnessRecord& record);

private:
    struct Entry {
        std::wstring path;
        LoudnessRecord record;
    };
    std::unordered_map<std::wstring, Entry> records_;  // by PathKey
    int64_t lastWriteMs_ = 0;                          // steady clock
    bool dirty_ = false;
    bool loaded_ = false;
    bool readOnly_ = false;  // the file exists but could not be read: never overwrite it
};

// Longer files (an audiobook) are left alone: minutes of decoding for a value nobody levels by.
constexpr double kLoudnessMaxSeconds = 3 * 3600;

// Names a path the scan must not read: a network share, a folder kept out of the history.
using LoudnessLeaveOut = std::function<bool(const std::wstring& path)>;

// What the scan may read: a song that is on this computer and at most 3 hours long.
bool LoudnessMeasurable(const MediaItem& song, const LoudnessLeaveOut& leaveOut);

// A record holds while the file still has the size and modified time it was measured at.
bool LoudnessCurrent(const LoudnessRecord& record, const MediaItem& song);

// A song to measure, with the size and modified time the library saw (they become its record's).
struct LoudnessJob {
    std::wstring path;
    uint64_t size = 0;
    int64_t mtime = 0;
    double seconds = 0;  // the song's length: it sets how long the background worker may take
};

struct LoudnessTally {
    size_t songs = 0;     // measurable
    size_t measured = 0;  // with a current value
    size_t failed = 0;    // kept as not measurable, until the file changes
};

// The measurable songs without a current record, in the order given; `tally` tells how the rest stands.
std::vector<LoudnessJob> LoudnessQueue(const std::vector<const MediaItem*>& songs, const LoudnessStore& store,
                                       const LoudnessLeaveOut& leaveOut, LoudnessTally* tally = nullptr);

struct AlbumTrack {
    std::optional<double> lufs;  // none: not measured
    double seconds = 0;
};

// An album's loudness, estimated as the energy mean of its songs' values weighted by their length:
// 10 log10(sum(d * 10^(L / 10)) / sum(d)). None until every song has a value. A song of unknown
// length weighs nothing; when no length is known they weigh the same.
std::optional<double> AlbumLoudness(const std::vector<AlbumTrack>& tracks);

}  // namespace library
