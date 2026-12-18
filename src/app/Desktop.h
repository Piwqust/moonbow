#pragma once
// Small jobs Windows does for the player: the clipboard, the Recycle Bin, cameras, the screen's refresh
// rate, putting the PC to sleep. In --automation runs none of them touches the PC: they only log.

#include <windows.h>

#include <string>
#include <vector>

namespace app::desktop {

// The picture file as a device-independent bitmap (CF_DIB, 24 bits), empty when it can't be read.
std::vector<BYTE> DibFromImage(const std::wstring& file);
// Puts a PNG file on the clipboard, as a bitmap and as the PNG itself (keeps it lossless in editors).
bool CopyPng(HWND owner, const std::wstring& file);

// Blocks; any thread. The player may hold the file for a moment longer: tries for a few seconds.
bool Recycle(const std::wstring& file);

// Names of the connected cameras and capture cards, as mpv's av://dshow:video=<name> takes them.
std::vector<std::wstring> Cameras();

// video.matchRefresh: in fullscreen the screen runs at a rate the video fits evenly, and gets its own
// back on the way out. Call when the file, the fullscreen state or the setting may have changed.
void SyncScreenRate();

// Sleep, or a normal shutdown: a program with unsaved work can still hold it back.
bool PowerOff(bool sleep);

}  // namespace app::desktop
