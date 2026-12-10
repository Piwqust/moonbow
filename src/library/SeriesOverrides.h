#pragma once
// What the person has said about the library's series: "this folder / this file is a series (name,
// season)" or "is not a series" (MediaTypes.h, SeriesOverride), kept across runs in <data>\series.json:
//   {"version": 1,
//    "folders": [{"folder": "D:\\Anime\\Show", "show": "Show", "season": 2}, {"folder": "D:\\Clips", "notSeries": true}],
//    "files":   [{"file": "D:\\TV\\Odd name.mkv", "show": "Show", "season": 1}, {"file": "D:\\TV\\Film S01E01.mkv", "notSeries": true}]}
// "files" came later than "folders": an older Moonbow reads the folders and drops the files when it saves.
//
// Like the other stores: a file that cannot be read (locked, or far too big to be ours) is never
// overwritten; one of the wrong shape is backed up as series.corrupt-<time>.json. Entries of the wrong
// shape inside a good file are skipped one by one. UI thread for the file calls.

#include <string>
#include <string_view>

namespace library {

// The most a file may weigh before it is taken for something else (5000 entries are about 1 MB).
constexpr size_t kMaxSeriesFileBytes = 8u << 20;

// Replaces the words held with those in `text`. False (nothing taken) when it is not our document.
bool ReadSeriesOverrides(std::string_view text);
std::string WriteSeriesOverrides();  // what the file holds for the words held

bool LoadSeriesOverrides();  // at startup, before the library groups its shows; no file = no words
bool SaveSeriesOverrides();

}  // namespace library
