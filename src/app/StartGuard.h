#pragma once
// A start that fails before the first window is up leaves the person with a program that never opens:
// a setting, a shader or a skin that crashes the start is also what they would have to find and delete
// by hand. The start is marked in the data folder when it begins and unmarked a few seconds after the
// window is up (or when Moonbow closes normally). When two starts in a row were left marked, the next
// one is a safe start: the settings file is put aside (not deleted), so Moonbow opens with its
// defaults, and says so. --safe asks for the same by hand. The window layout, the library and the
// history are not touched.

#include <string>
#include <vector>

namespace app {

// main(), after the data folder is claimed. Not in --automation runs unless MOONBOW_TEST_SAFESTART is
// set (test instances are killed all the time); nothing happens when another Moonbow owns the folder.
void BeginStart(const std::vector<std::wstring>& args);
// The start got far enough, or Moonbow is closing: forget it.
void EndStart();
// The file the settings were put aside as, once, or empty after a normal start.
std::wstring TakeSafeStartNotice();

}  // namespace app
