#pragma once
// Torrent streaming in the app: how a torrent is added, waited for and played. The engine
// (src/torrent) does the network and keeps the content in memory. UI thread, but for Shutdown.
#include <string>
#include <vector>

namespace app::torrents {

// Once, after the main window exists: loads the list. Nothing goes online until something plays.
void Start();
void ApplySettings();  // network.torrentMemory, network.torrentUpload
void Reload();         // another Moonbow owned the data folder until now: its list
// At exit, off the UI thread, after mpv is gone.
void Shutdown();
// kTorrentMessage: the list or a torrent's metadata changed on an engine thread.
void OnEngineChanged();

// Magnet links, info hashes and .torrent files among `inputs`.
bool Any(const std::vector<std::wstring>& inputs);
// Adds them all and shows the first (Show), waiting for its file list when it is not known yet.
void Open(const std::vector<std::wstring>& inputs);
// Adds them to the list without playing.
void AddOnly(const std::vector<std::wstring>& inputs);
// A season (several videos) opens its page to pick an episode; one video plays.
void Show(const std::string& hash);
// Plays a torrent of the list: every video of it as the queue (without videos, every song),
// starting at `file`, or else where it was left.
void Play(const std::string& hash, int file = -1);
// A file opened from Home or the History: plays with the rest of its torrent queued, so the next
// episode follows. False when `url` is not a file of a torrent in the list.
bool PlayUrl(const std::wstring& url);
// The dialog "Add torrent" (a magnet link or info hash, prefilled from the clipboard).
void ShowAddDialog();
// Picks .torrent files and opens them.
void OpenFiles();
// Ctrl+V: a torrent link in the clipboard plays at once, any other address opens the network
// stream dialog (which takes it from there). Other text does nothing.
void PasteFromClipboard();

// A file's name as the player and the lists show it, from its torrent:// address.
std::wstring Title(const std::wstring& url);
// The name of the torrent a torrent:// address belongs to; empty for other paths.
std::wstring NameOf(const std::wstring& url);
// The file at `url` is loaded: remembers it and adds the torrent's separate audio tracks for it.
void OnFileLoaded(const std::wstring& url);
// One line about the network for a playing torrent:// address ("Peers: 12 · 3,4 MB/s", with
// "needs 4 MB/s" when slower than a video of `duration` seconds plays); empty for other paths.
std::wstring StatusLine(const std::wstring& url, double duration = 0);

}  // namespace app::torrents
