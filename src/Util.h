#pragma once
#include <windows.h>
#include <shlobj.h>
#include <string>
#include <string_view>
#include <vector>

std::wstring Utf8ToWide(std::string_view s);
std::string WideToUtf8(std::wstring_view s);

// "01:02:03" when withHours, "02:03" otherwise.
std::wstring FormatTime(double seconds, bool withHours);
// SMPTE "HH:MM:SS:FF" timecode; falls back to 24 fps when fps is missing or implausible.
std::wstring FormatTimecode(double seconds, double fps);

std::wstring FileNameOf(const std::wstring& path);

// library.showHidden, for the two listings below (the library takes it as a scan option).
void SetListHiddenFiles(bool show);

// Media files (library::IsMediaPath) in the same folder as `path`, in `order`
// (library::SortFileEntries: "name" sorts like Explorer's name column, "date:desc" newest
// first...). Hidden files are left out unless SetListHiddenFiles; `path` itself never is.
// For an animation (library::IsAnimationPath): the folder's animations.
std::vector<std::wstring> ListSiblingMedia(const std::wstring& path, std::string_view order = "name");

// The media of `dir` and, with `recursive`, of its folders (each in `order`). Links to folders
// (junctions, symlinks) are not followed, they can loop; stops after 10000 folders or about 5000
// files. Its animations when it has no media. Blocks: for a worker thread.
std::vector<std::wstring> MediaInFolder(const std::wstring& dir, bool recursive, std::string_view order);

// Known folder + subfolder, created if missing. Empty string on failure.
std::wstring KnownFolderPath(REFKNOWNFOLDERID id, const wchar_t* sub);

// Directory that contains Moonbow.exe, with trailing backslash.
std::wstring ExeDir();
