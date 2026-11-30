#pragma once

namespace app {

// Registers Moonbow for the current user (HKCU, no admin rights): ProgIDs for
// video/audio/playlist types, "Open with" entries and a RegisteredApplications
// entry so Moonbow appears in Settings > Apps > Default apps. Windows 10/11 don't
// let apps take defaults themselves, so OpenDefaultAppsSettings() opens the
// page where the user confirms.
bool RegisterFileAssociations();
bool RegisterTorrentAssociations();
// Removes everything RegisterFileAssociations() and SetDefaultPlayer() wrote (the uninstaller runs it);
// types that still open in Moonbow get back the app they had before SetDefaultPlayer().
bool UnregisterFileAssociations();
// Makes Moonbow the default for the video types (music stays as it is) by writing Windows' own
// per-user choice (core/UserChoice.h), as SetUserFTA does. The owner chose this over Settings knowing
// Windows may stop accepting it; false when Explorer still opens .mp4/.mkv elsewhere afterwards.
// Call after RegisterFileAssociations().
bool SetDefaultPlayer();
void OpenDefaultAppsSettings();

}  // namespace app
