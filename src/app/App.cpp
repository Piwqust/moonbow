#include "app/App.h"
#include "ui/Host.h"

#include "Trace.h"
#include "Util.h"
#include "anim/Animation.h"
#include "anim/WebFrames.h"
#include "app/Actions.h"
#include "app/AudioDevice.h"
#include "app/Desktop.h"
#include "app/CrashReport.h"
#include "app/HangWatch.h"
#include "app/Stability.h"
#include "app/StartGuard.h"
#include "app/Dialogs.h"
#include "app/player/ControlBar.h"
#include "app/player/Colorist.h"
#include "app/player/VideoFeed.h"
#include "app/player/LiveState.h"
#include "app/player/NowPlaying.h"
#include "app/player/ScreenColor.h"
#include "app/player/SeekPreview.h"
#include "app/player/VideoGrid.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "library/MediaTypes.h"
#include "library/SeriesOverrides.h"
#include "ui/Theme.h"
#include "app/Cast.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/player/DetachedWindows.h"
#include "app/Shell.h"
#include "app/Skins.h"
#include "app/SettingsActions.h"
#include "app/AudioFocus.h"
#include "app/DiscordPresence.h"
#include "app/player/IntroFinder.h"
#include "app/Scrobbler.h"
#include "app/Torrents.h"
#include "app/Updater.h"
#include "app/player/PlayerView.h"
#include "app/LoudnessScan.h"
#include "app/library/LibraryCommon.h"
#include "audio/Loudness.h"
#include "audio/LoudnessScanner.h"
#include "audio/WorkerClient.h"
#include "video/ContactSheet.h"
#include "app/settings/ShortcutStore.h"
#include "core/SettingsSchema.h"
#include "gfx/Gpu.h"
#include "net/Http.h"
#include "net/Online.h"
#include "setup/Installer.h"
#include "torrent/TorrentSource.h"
#include "ui/Controls.h"

#include <exdisp.h>
#include <propkey.h>
#include <shlguid.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <random>
#include <sstream>
#include <thread>
#include <typeinfo>
#include <utility>

namespace app {

using namespace ui;

// --- sections -------------------------------------------------------------------------

const wchar_t* SectionName(Section s) {
    switch (s) {
        case Section::Home: return L"Home";
        case Section::Videos: return L"Videos";
        case Section::Music: return L"Music";
        case Section::Network: return L"Network";
        case Section::Playlists: return L"Playlists";
        case Section::Recent: return L"History";
        case Section::Torrents: return L"Torrents";
    }
    return L"";
}

const char* SectionIcon(Section s) {
    switch (s) {
        case Section::Home: return "home";
        case Section::Videos: return "videos";
        case Section::Music: return "songs";
        case Section::Network: return "streaming";
        case Section::Playlists: return "playlist";
        case Section::Recent: return "recent";
        case Section::Torrents: return "torrent";
    }
    return "home";
}

// --- App -------------------------------------------------------------------------------

namespace {

// The sort column of an open Explorer window that shows `dir` (where the file was most likely
// double-clicked), as library::SortFileEntries takes it; empty when no window shows the folder.
// Explorer's grouping is ignored: Downloads groups by the date it also sorts by.
std::string ExplorerSortOrder(const std::wstring& dir) {
    using gfx::ComPtr;
    ComPtr<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows))))
        return {};
    long count = 0;
    windows->get_Count(&count);
    for (long i = 0; i < count && i < 64; ++i) {
        VARIANT v{};
        v.vt = VT_I4;
        v.lVal = i;
        ComPtr<IDispatch> disp;
        ComPtr<IServiceProvider> sp;
        ComPtr<IShellBrowser> browser;
        ComPtr<IShellView> view;
        ComPtr<IFolderView2> fv;
        ComPtr<IShellItem> folder;
        if (FAILED(windows->Item(v, &disp)) || !disp || FAILED(disp.As(&sp)) ||
            FAILED(sp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) ||
            FAILED(browser->QueryActiveShellView(&view)) || FAILED(view.As(&fv)) ||
            FAILED(fv->GetFolder(IID_PPV_ARGS(&folder))))
            continue;
        PWSTR shown = nullptr;
        if (FAILED(folder->GetDisplayName(SIGDN_FILESYSPATH, &shown))) continue;
        const bool same = _wcsicmp(shown, dir.c_str()) == 0;
        CoTaskMemFree(shown);
        SORTCOLUMN col{};
        if (!same || FAILED(fv->GetSortColumns(&col, 1))) continue;
        const char* key = IsEqualPropertyKey(col.propkey, PKEY_DateModified) ? "date"
                          : IsEqualPropertyKey(col.propkey, PKEY_DateCreated) ? "created"
                          : IsEqualPropertyKey(col.propkey, PKEY_Size)        ? "size"
                                                                              : "name";
        return std::string(key) + (col.direction == SORT_DESCENDING ? ":desc" : "");
    }
    return {};
}

// playback.folderOrder for the files of `dir` (a folder path without the trailing backslash).
std::string FolderOrder(const std::string& order, std::wstring dir) {
    if (order != "explorer") return order;
    if (!dir.empty() && dir.back() == L':') dir += L'\\';  // Explorer shows a drive as "C:\"
    // The shell query can need a round trip to Explorer. Folder walks run on their own STA.
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(co)) return "name";
    const std::string shown = ExplorerSortOrder(dir);
    CoUninitialize();
    return shown.empty() ? "name" : shown;
}

std::wstring FolderOf(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

bool IsUrl(const std::wstring& s) {
    return s.find(L"://") != std::wstring::npos;
}

bool IsPlaylistFile(const std::wstring& path) {
    const wchar_t* ext = PathFindExtensionW(path.c_str());
    return _wcsicmp(ext, L".m3u") == 0 || _wcsicmp(ext, L".m3u8") == 0;
}

QueueItem ItemFor(const std::wstring& path) {
    if (torrent::IsStreamUrl(path)) return QueueItem{path, torrents::Title(path), 0};
    return QueueItem{path, IsUrl(path) ? path : FileNameOf(path), 0};
}

std::vector<std::wstring> FileDialog(HWND owner, bool folders, bool multi, bool subtitles) {
    std::vector<std::wstring> out;
    gfx::ComPtr<IFileOpenDialog> dlg;
    if (FAILED(ui::Host::CoCreateDialog(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return out;
    FILEOPENDIALOGOPTIONS opts = 0;
    dlg->GetOptions(&opts);
    opts |= FOS_FORCEFILESYSTEM;
    if (folders) opts |= FOS_PICKFOLDERS;
    if (multi) opts |= FOS_ALLOWMULTISELECT;
    dlg->SetOptions(opts);
    const COMDLG_FILTERSPEC media[] = {
        {Tr(L"Video and audio"),
         // The media list of library/MediaTypes.cpp, and playlists, disc images and torrents.
         L"*.mkv;*.mp4;*.m4v;*.avi;*.mov;*.webm;*.wmv;*.flv;*.ts;*.m2ts;*.mts;*.mpg;*.mpeg;*.vob;*.ogv;*.3gp;*.3g2;"
         L"*.rmvb;*.rm;*.hevc;*.av1;*.h264;*.h265;*.264;*.265;*.m2v;*.divx;*.xvid;*.asf;*.f4v;*.mxf;*.y4m;*.dv;"
         L"*.ivf;*.qt;*.mk3d;*.mp3;*.flac;*.m4a;*.aac;*.ogg;*.oga;*.opus;*.wav;*.wma;*.ac3;*.dts;*.eac3;*.aiff;"
         L"*.aif;*.aifc;*.alac;*.ape;*.wv;*.mka;*.m4b;*.mpc;*.tta;*.amr;*.au;*.caf;*.dsf;*.dff;*.spx;*.mp2;*.mpa;"
         L"*.tak;*.w64;*.ra;*.m3u;*.m3u8;*.pls;*.iso;*.torrent;*.tgs;*.lottie;*.json;*.svg"},
        {Tr(L"All files"), L"*.*"},
    };
    const COMDLG_FILTERSPEC subs[] = {
        {Tr(L"Subtitles"), L"*.srt;*.ass;*.ssa;*.vtt;*.sub;*.sup;*.idx;*.smi"},
        {Tr(L"All files"), L"*.*"},
    };
    if (!folders) {
        if (subtitles)
            dlg->SetFileTypes(2, subs);
        else
            dlg->SetFileTypes(2, media);
    }
    if (FAILED(dlg->Show(owner))) return out;
    gfx::ComPtr<IShellItemArray> items;
    if (FAILED(dlg->GetResults(&items))) return out;
    DWORD n = 0;
    items->GetCount(&n);
    for (DWORD i = 0; i < n; ++i) {
        gfx::ComPtr<IShellItem> item;
        PWSTR path = nullptr;
        if (SUCCEEDED(items->GetItemAt(i, &item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            out.emplace_back(path);
            CoTaskMemFree(path);
        }
    }
    return out;
}

// The middle of a Lottie or a sticker, for the queue and the history: many start empty. Not of an SVG, it would
// start a browser for a small picture.
std::shared_ptr<library::ThumbnailBitmap> AnimationThumbnail(const std::wstring& path, int size) {
    if (_wcsicmp(PathFindExtensionW(path.c_str()), L".svg") == 0) return nullptr;
    const auto source = anim::Open(path, std::max(size, 16), false);
    if (!source) return nullptr;
    auto bmp = std::make_shared<library::ThumbnailBitmap>();
    bmp->width = static_cast<uint32_t>(source->Get().w);
    bmp->height = static_cast<uint32_t>(source->Get().h);
    bmp->pixels.resize(static_cast<size_t>(bmp->width) * bmp->height * 4);
    const std::atomic<bool> cancel{false};
    source->Frame(source->Get().frames / 2, reinterpret_cast<uint32_t*>(bmp->pixels.data()), cancel);
    return bmp;
}

}  // namespace

App::App() : thumbnails_(2) {}

App& App::Get() {
    static App app;
    return app;
}

// --- settings & state ------------------------------------------------------------------

void App::ApplyTheme() {
    const std::string mode = config_.GetString("general.theme");
    bool dark = mode != "light";
    if (mode == "system") {
        DWORD light = 0, size = sizeof(light);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                         L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) == ERROR_SUCCESS)
            dark = light == 0;
    }
    static const char* const kAccents[] = {"white", "pearl", "silver", "steel", "graphite"};
    int accent = 0;
    const std::string a = config_.GetString("general.accent");
    for (int i = 0; i < 5; ++i)
        if (a == kAccents[i]) accent = i;
    ui::Theme::Get().Set(dark ? ui::ThemeMode::Dark : ui::ThemeMode::Light, accent);
    for (ui::Host* h : ui::Host::All()) h->OnThemeChanged();
}

// Russian, English, or a translation file's language on top of English (app/I18n.h).
void App::ApplyLanguage() {
    const std::string code = config_.GetString("general.language");
    SetTranslation(code == "ru" || code == "en" ? std::string() : code);
    SetLanguage(code == "ru" ? Language::Russian : Language::English);
}

void App::UpdatePowerSaving() {
    const std::string mode = config_.GetString("video.batteryQuality");
    bool on = false;
    SYSTEM_POWER_STATUS ps{};
    const bool known = GetSystemPowerStatus(&ps) != FALSE;
    // --automation runs pretend: MOONBOW_TEST_POWER=battery or saver (a desktop has no battery).
    if (wchar_t test[16]; ui::Host::Automation() && GetEnvironmentVariableW(L"MOONBOW_TEST_POWER", test, 16)) {
        ps.ACLineStatus = 0;
        ps.SystemStatusFlag = wcscmp(test, L"saver") == 0 ? 1 : 0;
    } else if (!known) {
        ps.ACLineStatus = 255;
    }
    if (mode != "same" && ps.ACLineStatus == 0) on = mode == "fast" || ps.SystemStatusFlag == 1;  // 1: energy saver
    if (on == powerSaving_) return;
    powerSaving_ = on;
    settings::SetPowerSaving(on);
    Log(on ? "power: on battery, the Fast picture preset" : "power: the picture preset as chosen");
    for (const auto& [name, value] : MpvOptionFor(config_, "video.quality"))
        if (name != "hwdec-extra-frames") player_.ApplySetting(name, value);
    Live().ApplyExtraFrames();
}

bool Has(parts::Part p) { return TheApp().config().GetBool(parts::kKeys[p]); }

bool HasLibrary() { return parts::Library(parts::Get(TheApp().config())); }

std::optional<parts::Part> PartOf(Section s) {
    switch (s) {
        case Section::Videos: return parts::Videos;
        case Section::Music: return parts::Music;
        case Section::Network: return parts::Online;
        case Section::Playlists: return parts::Playlists;
        case Section::Torrents: return parts::Torrents;
        case Section::Home:
        case Section::Recent: break;
    }
    return std::nullopt;
}

bool Has(Section s) {
    const std::optional<parts::Part> p = PartOf(s);
    return p ? Has(*p) : HasLibrary();
}

void App::ApplyLibraryOptions() {
    const bool videos = parts_[parts::Videos], music = parts_[parts::Music];
    library_.SetOptions({config_.GetBool("library.showHidden"), config_.GetBool("library.readTags"), videos, music});
    library_.SetWatchEnabled(config_.GetBool("library.watchFolders") && (videos || music));
}

// Parts of Moonbow were switched on or off: what they do in the background starts or stops, and every place that
// lists them is made again.
void App::SyncParts() {
    partsPosted_ = false;
    const parts::Set was = std::exchange(parts_, parts::Get(config_)), changed = was ^ parts_;
    if (quitting_ || changed.none()) return;
    if (changed[parts::Videos] || changed[parts::Music]) {
        ApplyLibraryOptions();
        library_.Rescan();
    }
    if (changed[parts::Torrents]) {
        // shortcut: what plays from a torrent plays on, and the engine then stops only when Moonbow closes.
        if (parts_[parts::Torrents]) torrents::Start();
        else if (!torrent::IsStreamUrl(player_.LoadedPath())) torrents::Shutdown();
    }
    if (changed[parts::Tv] && !parts_[parts::Tv] && Cast::Get().On()) Cast::Get().Stop();
    if (!Has(route().section)) Navigate(Route{});
    else routeChanged.Emit();
    ControlLayoutChanged().Emit();
    libraryChanged.Emit();
    if (parts::Library(was) != parts::Library(parts_)) ShowPlayer(parts::Library(was) || player_.State().fileLoaded);
}

void App::OnConfigChanged(const std::string& key) {
    if (!partsPosted_ && main_ && std::find(std::begin(parts::kKeys), std::end(parts::kKeys), key) != std::end(parts::kKeys)) {
        partsPosted_ = true;
        main_->Post([this] { SyncParts(); });  // once for a whole set of them
    }
    if (key == "video.batteryQuality") UpdatePowerSaving();
    if (key.rfind("network.torrent", 0) == 0) torrents::ApplySettings();
    if (key == "network.httpProxy" || key == "network.httpProxyPassword")
        net::SetProxy(config_.GetString("network.httpProxy"), config_.GetString("network.httpProxyPassword"));
    if (key == "general.theme" || key == "general.accent") {
        ApplyTheme();
        return;
    }
    if (key == "general.language") {
        ApplyLanguage();
        system_.LanguageChanged();
        ReopenPlayerPanels();  // before the rebuilt library pane closes every popup
        languageChanged.Emit();
        // The preferred audio and subtitle languages default to the interface's ("app").
        for (const char* k : {"audio.language", "subtitles.language"})
            for (const auto& [name, value] : MpvOptionFor(config_, k)) player_.ApplySetting(name, value);
        return;
    }
    if (key == "playback.repeat") {
        const std::string r = config_.GetString("playback.repeat");
        queue_.SetRepeat(r == "one" ? Repeat::One : r == "all" ? Repeat::All : Repeat::Off);
    }
    if (key == "playback.shuffle") queue_.SetShuffle(config_.GetBool("playback.shuffle"));
    if (key == "playback.stopAfterEach") SyncNextInPlayer();
    if (key == "interface.alwaysOnTop") ApplyWindowOptions();
    if (key == "video.matchRefresh") desktop::SyncScreenRate();
    if (key == "controls.globalHotkeys" && main_) main_->SyncGlobalHotkeys();
    if (key == "extensions.ipcServer") SyncIpcServer();
    if (key == "network.webRemote" || key == "network.webRemotePort") SyncWebRemote();
    if (key == "privacy.rememberPosition") player_.rememberPosition = config_.GetBool("privacy.rememberPosition");
    if (key == "privacy.excludePatterns") history_.SetExcludePatterns(config_.GetWString("privacy.excludePatterns"));
    if (key.rfind("interface.", 0) == 0) {
        system_.SettingsChanged();
        if (main_) main_->RequestLayout();
    }
    if (key == "library.showHidden" || key == "library.readTags") {
        SetListHiddenFiles(config_.GetBool("library.showHidden"));
        ApplyLibraryOptions();
        library_.Rescan();
    }
    if (key == "library.watchFolders") ApplyLibraryOptions();
    // Settings mapped to mpv apply live as properties. vf and hwdec are LiveState's: CPU filters
    // need copy-back decoding first, in that order. So is hwdec-extra-frames (the D key counts).
    for (const auto& [name, value] : MpvOptionFor(config_, key))
        if (name != "vf" && name != "hwdec" && name != "hwdec-extra-frames") player_.ApplySetting(name, value);
}

std::string App::UiValue(const std::string& key, const std::string& fallback) const {
    auto it = ui_.find(key);
    return it == ui_.end() ? fallback : it->second;
}

void App::SetUiValue(const std::string& key, const std::string& value) {
    if (UiValue(key) == value) return;
    ui_[key] = value;
    uiDirty_ = true;
}

void App::LoadUiState() {
    std::string text;
    if (!json::ReadFileUtf8(DataFilePath(L"ui.json"), &text)) return;
    std::string error;
    auto doc = json::Parse(text, &error);
    if (!doc || !doc->IsObject()) {
        BackupCorruptFile(DataFilePath(L"ui.json"));
        // Only the layout is lost; someone with a settings file has been through onboarding.
        if (GetFileAttributesW(DataFilePath(L"settings.json").c_str()) != INVALID_FILE_ATTRIBUTES)
            ui_["onboarded"] = "1";
        return;
    }
    for (const auto& [k, v] : doc->AsObject())
        if (v.IsString()) ui_[k] = v.AsString();
}

void App::SaveUiState() {
    if (!uiDirty_) return;
    json::Value doc = json::Value::MakeObject();
    for (const auto& [k, v] : ui_) doc.Set(k, json::Value(v));
    if (json::WriteFileAtomic(DataFilePath(L"ui.json"), json::Serialize(doc, true))) uiDirty_ = false;
}

void App::SaveWindowPlacement() {
    // Not picture-in-picture's small window: the one it came from stays (saved as PiP was entered).
    if (!main_ || !main_->Hwnd() || main_->IsFullscreen() || main_->PictureInPicture() || !IsWindowVisible(main_->Hwnd()))
        return;
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(main_->Hwnd(), &wp)) return;
    const RECT& r = wp.rcNormalPosition;
    // Minimized from maximized comes back maximized.
    const bool max = wp.showCmd == SW_SHOWMAXIMIZED || (wp.showCmd == SW_SHOWMINIMIZED && (wp.flags & WPF_RESTORETOMAXIMIZED));
    char buf[96];
    snprintf(buf, sizeof(buf), "%ld,%ld,%ld,%ld,%d", r.left, r.top, r.right, r.bottom, max ? 1 : 0);
    SetUiValue("window.placement", buf);
}

void App::RestoreWindowPlacement() {
    if (!config_.GetBool("interface.rememberWindow")) return;
    long l = 0, t = 0, r = 0, b = 0;
    int max = 0;
    if (sscanf_s(UiValue("window.placement").c_str(), "%ld,%ld,%ld,%ld,%d", &l, &t, &r, &b, &max) != 5) return;
    if (r - l < 300 || b - t < 200) return;
    // Only restore onto a monitor that still exists.
    RECT rc{l, t, r, b};
    if (!MonitorFromRect(&rc, MONITOR_DEFAULTTONULL)) return;
    WINDOWPLACEMENT wp{sizeof(wp)};
    GetWindowPlacement(main_->Hwnd(), &wp);
    wp.rcNormalPosition = rc;
    wp.showCmd = ui::Host::Automation() ? SW_SHOWNOACTIVATE : max ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    wp.flags = 0;
    SetWindowPlacement(main_->Hwnd(), &wp);
    // Onto a monitor scaled unlike the one it was made on, WM_DPICHANGED resized it by the scale
    // ratio (Host applies the suggested rect). It is on that monitor now: once more, at the saved size.
    WINDOWPLACEMENT now{sizeof(now)};
    if (GetWindowPlacement(main_->Hwnd(), &now) && !EqualRect(&now.rcNormalPosition, &rc))
        SetWindowPlacement(main_->Hwnd(), &wp);
}

// Written on this thread, as the other stores are: with the writes this far apart a worker would
// only add ordering and exit races.
void App::WriteHistory() {
    historyWrittenAt_ = ui::AnimFloat::Now();
    history_.Flush();
}

void App::FlushStores(bool periodic) {
    if (RetryClaimDataDir()) {
        // The first instance has exited: start saving, from what it left on disk. Settings,
        // folders and ui.json (presets, layout) too, or this one's stale copies would replace them.
        config_.Load();
        ui_.clear();
        uiDirty_ = false;
        LoadUiState();
        const std::vector<std::wstring> roots = library_.Roots();
        library_.Load();
        if (library_.Roots() != roots) library_.Rescan();
        history_.Load();
        playlists_.Load();
        bookmarks_.Load();
        favorites_.Load();
        Live().ReloadFileSettings();
        torrents::Reload();
        net::online::Reload();
        libraryChanged.Emit();
    }
    SaveWindowPlacement();
    SaveHistoryPosition();
    config_.Flush();
    // Paused or stopped, the position has stopped changing: written at once. A file change writes
    // it too (OnPlayerEvents), and exit does.
    const PlayerState& s = player_.State();
    const bool playing = s.fileLoaded && !s.paused && !s.eof;
    if (!periodic || !playing || ui::AnimFloat::Now() - historyWrittenAt_ >= 30000) WriteHistory();
    playlists_.Flush();
    bookmarks_.Flush();
    favorites_.Flush();
    LoudnessScan::Get().Flush(periodic);
    SaveUiState();
}

const QueueItem* App::PlayingItem() const {
    const QueueItem* item = queue_.CurrentItem();
    return item && player_.InfoSettled() && player_.LoadedPath() == item->path ? item : nullptr;
}

void App::SaveHistoryPosition() {
    const PlayerState& s = player_.State();
    // Only the item State() describes: after a move on or a new open, the old file's times linger.
    const QueueItem* item = PlayingItem();
    if (!item || s.duration <= 0 || player_.HoldsResumePoint()) return;
    if (!config_.GetBool("privacy.saveHistory") || !config_.GetBool("privacy.rememberPosition")) return;
    history_.UpdatePosition(item->path, s.position, s.duration);
}

// Long audio goes on where it was left: files longer than playback.resumeAudio minutes, and
// audiobooks (.m4b) of any length. A few seconds back, so the sentence that was cut comes again.
double App::AudioResumePoint(const std::wstring& path) const {
    const std::string after = config_.GetString("playback.resumeAudio");
    if (after == "off" || config_.GetString("playback.resume") != "always" ||
        !config_.GetBool("privacy.rememberPosition") || !config_.GetBool("privacy.saveHistory"))
        return 0;
    const library::HistoryEntry* e = history_.Find(path);
    if (!e || e->duration <= 0) return 0;
    const bool book = _wcsicmp(PathFindExtensionW(path.c_str()), L".m4b") == 0;
    if (!book && e->duration < std::atof(after.c_str()) * 60) return 0;
    if (e->position < 30 || e->position >= e->duration - std::max(5.0, e->duration * 0.05)) return 0;
    return std::max(0.0, e->position - 5);
}

void App::StopAtStart() {
    SaveHistoryPosition();
    player_.StopAtStart();
}

void App::OnLibraryScanned() {
    libraryChanged.Emit();
    libraryShown_ = true;
    LoudnessScan::Get().OnLibraryScanned();
}

// --- work off the UI thread -------------------------------------------------------------

std::function<void(std::function<void()>)> App::UiPoster() {
    return [mailbox = mailbox_, hwnd = main_->Hwnd()](std::function<void()> fn) {
        {
            std::lock_guard lock(mailbox->mutex);
            mailbox->done.push_back(std::move(fn));
        }
        PostMessageW(hwnd, kWorkerMessage, 0, 0);
    };
}

void App::RunInBackground(std::function<std::function<void()>()> work) {
    std::thread([post = UiPoster(), work = std::move(work)] { post(work()); }).detach();
}

void App::OnWorkerDone() {
    std::vector<std::function<void()>> done;
    {
        std::lock_guard lock(mailbox_->mutex);
        done.swap(mailbox_->done);
    }
    for (const auto& fn : done)
        if (!quitting_) fn();
}

void App::PlayByItself(const std::function<void()>& play) {
    const uint64_t request = openRequest_;
    play();
    openRequest_ = request;
}

void App::OnThumbnails() {
    images_.OnCompleted();
}

int App::Run(HINSTANCE instance, std::vector<std::wstring> args) {
    instance_ = instance;
    TakeOpenOptions(&args);
    pendingOpen_ = std::move(args);
    if (!pendingOpen_.empty()) launchAt_ = ui::AnimFloat::Now();

    // Languages of translation files (<exe>\i18n, <data>\i18n) join the list before the settings
    // load, so a saved choice of one stays; the schema's English texts go through the translation.
    for (const Translation& t : Translations()) settings::AddLanguageChoice(t.code, t.name);
    settings::SetTextHook(&TrText);
    config_.Load();
    net::SetProxy(config_.GetString("network.httpProxy"), config_.GetString("network.httpProxyPassword"));
    SetListHiddenFiles(config_.GetBool("library.showHidden"));  // before a launch's folder is listed
    LoadUiState();
    // First run: the language of Windows (Russian or English) before any window is built, so the
    // onboarding never switches it under a built UI (it can still be switched there).
    if (UiValue("onboarded") != "1" && config_.IsDefault("general.language"))
        config_.SetString("general.language", PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN ? "ru" : "en");
    LoadKeyBindings();
    library::LoadSeriesOverrides();  // before the library groups its shows
    ApplyLanguage();
    ApplyTheme();
    Skins::Get().Start(config_);
    {
        ControlLayout layout = ControlLayout::Parse(UiValue("controls.layout", ControlLayout::Default().Serialize()));
        // The settings popover split into one per button (2026-11): a layout saved before gets the new
        // Video button once, just before the gear; removing it in Customize player then sticks.
        if (UiValue("controls.videoButton").empty()) {
            auto has = [&](ControlId id) {
                for (const auto* side : {&layout.left, &layout.right})
                    for (ControlId c : *side)
                        if (c == id) return true;
                return false;
            };
            if (!has(ControlId::Video)) {
                bool placed = false;
                for (auto* side : {&layout.left, &layout.right})
                    for (auto it = side->begin(); !placed && it != side->end(); ++it)
                        if (*it == ControlId::Settings) {
                            side->insert(it, ControlId::Video);
                            placed = true;
                            break;
                        }
                if (!placed) layout.right.push_back(ControlId::Video);
                SetUiValue("controls.layout", layout.Serialize());
            }
            SetUiValue("controls.videoButton", "1");
        }
        SetControlLayout(layout);
    }
    // The library opens on the section it was left in (only the section: a folder may be gone).
    {
        const std::string section = UiValue("library.section");
        if (section.size() == 1 && section[0] >= '0' && section[0] <= static_cast<char>('0' + static_cast<int>(Section::Torrents)))
            nav_[0].route.section = static_cast<Section>(section[0] - '0');
        parts_ = parts::Get(config_);
        if (!Has(nav_[0].route.section)) nav_[0].route.section = Section::Home;
        playerShown_ = !HasLibrary();
        routeChanged.Connect([this] { SetUiValue("library.section", std::to_string(static_cast<int>(route().section))); });
    }
    config_.Subscribe("", [this](const std::string& key) { OnConfigChanged(key); });
    {
        const std::string r = config_.GetString("playback.repeat");
        queue_.SetRepeat(r == "one" ? Repeat::One : r == "all" ? Repeat::All : Repeat::Off);
        queue_.SetShuffle(config_.GetBool("playback.shuffle"));
    }
    queue_.changed.Connect([this] {
        if (!settingCurrent_) {
            ++folderJob_;
            SyncNextInPlayer();
        }
    });
    queue_.reordered.Connect([this] { RememberFolderOrder(); });
    Trace("config loaded");

    main_ = std::make_unique<MainWindow>();
    if (!main_->Create()) return 1;
    if (Has(parts::Torrents)) torrents::Start();  // before anything opens: it may be a magnet link
    // From now on other launches find this window: theirs join these files (OnCopyData).
    forwarded_ = pendingOpen_;
    forwardedAt_ = ui::AnimFloat::Now();
    // Both HWNDs now exist. Load mpv in parallel with window placement and shell integration.
    UpdatePowerSaving();  // MpvOptions reads it
    if (!config_.GetBool("performance.lazyPlayerInit") || !pendingOpen_.empty())
        EnsurePlayerStarted(pendingOpen_.empty());
    RestoreWindowPlacement();
    if (!IsWindowVisible(main_->Hwnd())) main_->Show();
    if (!pendingOpen_.empty()) {
        // The queue and the player's frame, named after the file, come with the window's first
        // frame instead of after mpv starts (posted: the reveal waits for it). PlayIndex keeps
        // the item for OnPlayerReady.
        main_->Post([this] {
            if (engineReady_ || pendingOpen_.empty()) return;
            const std::vector<std::wstring> files = pendingOpen_;
            Open(files);
        });
    }
    ApplyWindowOptions();
    main_->SyncGlobalHotkeys();
    SyncIpcServer();
    SyncWebRemote();
    InitDetachedWindows();
    system_.Attach(main_->Hwnd());
    Trace("window shown");
    gfx::Gpu::Get().NotifyWhenReady(main_->Hwnd(), ui::Host::kDeviceReadyMessage);
    // AC/battery and energy saver changes reach the main window as WM_POWERBROADCAST (for the
    // process's life: the handles are not kept).
    static const GUID kAcDcPowerSource = {0x5d3e9a59, 0xe9d5, 0x4b00, {0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48}};
    static const GUID kPowerSavingStatus = {0xe00958c0, 0xc213, 0x4ace, {0xac, 0x77, 0xfe, 0xcc, 0xed, 0x2e, 0xee, 0xa5}};
    RegisterPowerSettingNotification(main_->Hwnd(), &kAcDcPowerSource, DEVICE_NOTIFY_WINDOW_HANDLE);
    RegisterPowerSettingNotification(main_->Hwnd(), &kPowerSavingStatus, DEVICE_NOTIFY_WINDOW_HANDLE);

    // Stores and the library scan load after the window is up.
    history_.Load();
    history_.SetExcludePatterns(config_.GetWString("privacy.excludePatterns"));
    playlists_.Load();
    bookmarks_.Load();
    favorites_.Load();
    library_.Load();
    library_.SetNotifyWindow(main_->Hwnd(), kLibraryMessage);
    library_.SetWatchNotify(main_->Hwnd(), kLibraryWatchMessage);
    ApplyLibraryOptions();
    thumbnails_.SetNotifyWindow(main_->Hwnd(), kThumbnailsMessage);
    library::drawAnimation = AnimationThumbnail;
    // A double-click on one video shouldn't compete for disk and CPU with a full
    // library scan. Release it at the first picture, or after a bounded wait even
    // if the input is unreadable, a slow share or a folder with a video extension.
    if (!library_.Roots().empty() && pendingOpen_.size() == 1 && !IsUrl(pendingOpen_.front()) &&
        (library::KindOf(pendingOpen_.front()) == library::MediaKind::Video || library::IsAnimationPath(pendingOpen_.front())))
        scanTimer_ = main_->StartWorkTimer(1000, [this] { StartLibraryScan(); });
    else
        StartLibraryScan();
    started_ = true;
    ControlLayoutChanged().Connect([this] { SetUiValue("controls.layout", CurrentControlLayout().Serialize()); });
    main_->StartTimer(3000, [this] { FlushStores(true); }, true);
    InitDialogs();
    InitScrobbler();
    InitDiscordPresence();
    InitAudioFocus();
    InitAudioDevice();
    intros::Init();
    // Data files that could not be parsed were kept as *.corrupt-<time>.json (core/Paths.h).
    if (std::vector<std::wstring> bad = TakeCorruptFileNotices(); !bad.empty()) {
        static const std::pair<const wchar_t*, const wchar_t*> kWhat[] = {
            {L"history.json", L"watch history"},  {L"playlists.json", L"playlists"},
            {L"bookmarks.json", L"bookmarks"},    {L"favorites.json", L"favorites"},
            {L"library.json", L"library folders"}, {L"ui.json", L"window layout"},
            {L"settings.json", L"settings"},      {L"file-settings.json", L"per-file settings"},
        };
        std::wstring names;
        for (const std::wstring& n : bad) {
            std::wstring what = n;
            for (const auto& [file, label] : kWhat)
                if (_wcsicmp(n.c_str(), file) == 0) what = Tr(label);
            names += (names.empty() ? L"" : L", ") + what;
        }
        ShowToast(main_.get(),
                  Fmt(Tr(L"Damaged file replaced: {0}. A backup is in the data folder."), {names}),
                  "info", 8000);
    }
    if (const std::wstring crash = TakeCrashNotice(); !crash.empty()) {
        Log("the previous session crashed: " + json::ToUtf8(crash));
        ShowToast(main_.get(), Tr(L"Moonbow crashed last time."), "info", 10000, Tr(L"Show report"),
                  [] { RunSettingsAction("open-logs-folder"); });
    } else if (const std::wstring hung = TakeHangNotice(); !hung.empty()) {
        Log("the previous session ended while it did not respond: " + json::ToUtf8(hung));
        ShowToast(main_.get(), Tr(L"Moonbow stopped responding last time."), "info", 10000, Tr(L"Show report"),
                  [] { RunSettingsAction("open-logs-folder"); });
    }
    if (const std::wstring aside = TakeSafeStartNotice(); !aside.empty())
        ShowToast(main_.get(),
                  Fmt(Tr(L"Moonbow did not start twice, so it started with its default settings. Your settings are kept as {0}."),
                      {aside}),
                  "info", 20000, Tr(L"Show folder"), [] { RunSettingsAction("open-data-folder"); });
    // A start that got this far is a start: forget the mark that StartGuard made.
    main_->StartTimer(8000, [] { EndStart(); });
    StartHangWatch(main_->Hwnd());
    if (UiValue("onboarded") != "1") {
        app::ShowOnboarding([this] {
            SetUiValue("onboarded", "1");
            FlushStores();
        });
    }
    // Before lastVersion moves on below: the updater notes a version the user went back from.
    Updater::Get().Start(main_.get());
    // Once after an update: what the new version brings. Not on a first start (onboarding) or after
    // going back to an older version.
    if (const std::string last = UiValue("lastVersion"), now = json::ToUtf8(net::AppVersion()); last != now) {
        if (!last.empty() && UiValue("onboarded") == "1" && setup::CompareVersions(Utf8ToWide(last), net::AppVersion()) < 0)
            ShowWhatsNew(Utf8ToWide(last));
        SetUiValue("lastVersion", now);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Trace("close: message loop ended");
    ShutdownDiscordPresence();
    ShutdownAudioFocus();
    ShutdownAudioDevice();
    intros::Shutdown();
    Updater::Get().OnExit();  // a downloaded update installs now, once this process has ended
    LoudnessScan::Get().Shutdown();
    FlushStores();
    Trace("close: stores saved");
    ShutdownSeekPreview();
    anim::ShutdownBrowser();
    Trace("close: seek preview stopped");
    Skins::Get().Stop();
    main_.reset();
    Trace("close: window objects freed");
    return static_cast<int>(msg.wParam);
}

void App::StartLibraryScan() {
    if (scanTimer_) main_->CancelTimer(scanTimer_);
    scanTimer_ = 0;
    if (quitting_ || library_.Generation() != 0) return;  // already scanned by a folder change
    if (config_.GetBool("library.scanOnStartup"))
        library_.Rescan();
    else
        library_.ShowCached();
}

void App::EnsurePlayerStarted(bool warmVideo) {
    if (playerStarted_ || quitting_ || !main_) return;
    playerStarted_ = true;
    auto options = MpvOptions(config_);
    // Eager library start only. Prepare the hidden child output while the user chooses
    // a file. Avoid starting a second GPU device for music, lazy loading or power saving.
    // Keep explicit command-line options last and leave custom mpv.conf setups alone.
    if (warmVideo && !powerSaving_ && config_.GetBool("video.enabled") && route().section != Section::Music &&
        GetFileAttributesW(DataFilePath(L"mpv.conf").c_str()) == INVALID_FILE_ATTRIBUTES)
        options.insert(options.begin(), {"force-window", "yes"});
    player_.SetStartOptions(std::move(options));
    player_.rememberPosition = config_.GetBool("privacy.rememberPosition");
    player_.onTrackChoice = OnTrackChoice;
    player_.audioResumeAt = [this](const std::wstring& path) { return AudioResumePoint(path); };
    player_.StartAsync(main_->Hwnd(), main_->VideoHwnd());
}

void App::OnPlayerReady(bool ok) {
    // Closed during the cold start: the shutdown thread joins the init thread and destroys mpv;
    // joining it here too, or setting mpv up, would race with that.
    if (quitting_) return;
    if (!player_.FinishStart(ok)) {
        ShowToast(main_.get(), player_.Error(), "info", 6000);
        return;
    }
    Trace("mpv ready");
    engineReady_ = true;
    Live().Start();  // owns live vf and hwdec changes (OnConfigChanged skips them)
    Colorist::Get().PlayerReady();
    if (pendingIndex_ >= 0) {
        const int i = pendingIndex_;
        pendingIndex_ = -1;
        PlayIndex(i, pendingShowPlayer_);
    } else if (!pendingOpen_.empty()) {
        auto files = std::move(pendingOpen_);
        pendingOpen_.clear();
        Open(files);
    }
    launchAt_ = -1;  // a later open waits from its own start
    playerChanged.Emit(kChangeState | kChangeVolume);
    system_.Update(kChangeState);  // the media keys can resume the last item from the start
}

void App::OnPlayerEvents() {
    if (quitting_) return;  // mpv is being destroyed on the shutdown thread
    unsigned changes = player_.ProcessEvents();
    if (seekTimer_ && player_.State().seekTarget < 0) {
        main_->CancelTimer(seekTimer_);
        seekTimer_ = 0;
    }
    if (!changes) return;
    const PlayerState& s = player_.State();
    if (changes & (kChangeState | kChangeFile | kChangeTracks))
        LoudnessScan::Get().SetVideoPlaying(s.fileLoaded && s.hasVideo && !s.paused && !s.eof);
    // First, so history and the overlays below see the new item as the current one.
    if (changes & kChangeAdvance) OnAdvanced();

    // time-pos changes every frame; repaint the UI a few times per second only.
    if (changes == kChangeTime) {
        static double lastEmit = 0;
        static long long lastSecond = -1;
        const double now = ui::AnimFloat::Now();
        const long long sec = static_cast<long long>(s.position);
        if (sec == lastSecond && now - lastEmit < 250) return;
        lastEmit = now;
        lastSecond = sec;
    }
    if (changes & kChangeError) {
        // The player's own name for it: in the same batch mpv may have moved on to the queued file.
        failedPath_ = !s.failedPath.empty() ? s.failedPath
                      : queue_.CurrentItem() ? queue_.CurrentItem()->path
                                             : std::wstring();
        failedError_ = s.lastError;
        if (failedPath_.empty()) ShowToast(main_.get(), Fmt(Tr(L"Can't play: {0}"), {s.lastError}), "info", 3000);
        // The reconnect's own attempt failed (the server is still down): the next one follows, until the tries are used.
        if (reconnecting_ && !failedPath_.empty() && failedPath_ == reconnectPath_) ScheduleReconnect(queue_.Current(), s.loadSerial);
    }
    if ((changes & kChangeFile) && s.fileLoaded) failedPath_.clear();
    // Settled, not loaded: opened after a file that ended, the path change counts as a load while the old file is
    // still marked loaded (Player.cpp), and the reconnect's open must not be taken for one that worked.
    if ((changes & kChangeSettled) && s.fileLoaded) {
        reconnecting_ = false;
        lastLoadTick_ = GetTickCount64();
    }
    if ((changes & kChangeFile) && player_.FileSettled() && s.loadSerial != torrentSerial_ &&
        torrent::IsStreamUrl(player_.LoadedPath())) {  // not State().path: it can lag behind the move on
        torrentSerial_ = s.loadSerial;
        torrents::OnFileLoaded(player_.LoadedPath());
    }
    // Before CheckPlayerHold: the player it shows has its picture.
    if (openAt_ >= 0 && ((changes & kChangeError) || (s.loadSerial > openSerial_ && s.shownSerial == s.loadSerial))) {
        EndOpening();
        if (scanTimer_) StartLibraryScan();
    }
    if (const QueueItem* item = PlayingItem();
        item && (changes & kChangeSettled) && s.loadSerial != recordedSerial_ && config_.GetBool("privacy.saveHistory")) {
        recordedSerial_ = s.loadSerial;
        if (history_.RecordPlay(item->path, IsUrl(item->path) ? CurrentTags().title : s.title, s.duration)) system_.HistoryChanged();
        WriteHistory();  // a new file: the one before it keeps its final position
    }
    if ((changes & kChangeTime) && s.fileLoaded) {
        const double now = ui::AnimFloat::Now();
        if (now - lastHistorySave_ > 5000) {
            lastHistorySave_ = now;
            SaveHistoryPosition();
        }
    }
    // The queue keeps what the playing file says about itself, so its row stays the same after it.
    // Once a second in: a stream's duration may come after its first frame.
    if (const QueueItem* item = PlayingItem();
        item && (changes & kChangeTime) && s.position >= 1 && s.loadSerial != infoSerial_) {
        infoSerial_ = s.loadSerial;
        // A folder queue's title is the file name; tags win (the library's reader first, as the
        // player screens show them), a playlist's own title stays.
        const std::wstring file = FileNameOf(item->path);
        const std::wstring& title = CurrentTags().title;
        const bool learnTitle = !title.empty() && title != file && !IsUrl(item->path) &&
                                (item->title.empty() || item->title == file);
        queue_.SetInfo(queue_.Current(), learnTitle ? title : std::wstring(), s.duration);
    }
    if ((changes & kChangeFile) && s.fileLoaded) fitPending_ = true;
    if (changes & (kChangeVideoSize | kChangeFile)) FitIfPending();
    if ((changes & kChangeVolume) && !player_.Remoted()) config_.SetDouble("audio.lastVolume", std::round(s.volume));
    if (playerPending_ && main_) {
        main_->RequestLayout();  // the unseen player places the video window for the new file
        CheckPlayerHold();
    }
    playerChanged.Emit(changes);
    OnPlayerChangeForOsd(changes);
    system_.Update(changes);
    if (changes & (kChangeFile | kChangeVideoSize)) desktop::SyncScreenRate();
    if (changes & kChangeEnd) OnPlaybackEnded();
}

void App::OnPlaybackEnded() {
    // "After this file": nothing is queued in mpv while it is on, so keep-open stopped at the
    // end, after the last sound. Nothing is queued now either: mpv would start it at once. Play
    // goes on with the next item (ContinueAfterStop).
    if (const std::string what = Live().afterFile; !what.empty()) {
        stoppedAfter_ = player_.State().loadSerial;
        Live().SetAfterFile({}, false);
        if (what == "close")
            Quit();
        else if (what == "sleep" || what == "shutdown")
            PowerAfterFile(what == "sleep");
        else
            ShowToast(main_.get(), Tr(L"Stopped after this item"), "stop", 2000);
        return;
    }
    if (ReconnectLiveStream()) return;
    // "Stop after each item" leaves the last frame up (keep-open pauses there).
    if (config_.GetBool("playback.stopAfterEach") && queue_.RepeatMode() != Repeat::One) return;
    // mpv goes on to the queued item by itself (OnAdvanced).
    if (player_.HasQueuedNext()) return;
    if (queue_.NextIndex(false) >= 0) {
        PlayByItself([this] { Next(false); });
        return;
    }
    // End of the queue.
    const std::string finished = closeAtEnd_ ? "close" : config_.GetString("playback.whenFinished");
    const QueueItem* item = queue_.CurrentItem();
    if (finished == "next" && item && item->path.find(L"://") == std::wstring::npos) {
        // The user can move on, edit the queue or replay while Explorer or a share answers.
        ++folderWalks_;
        RunInBackground([this, file = item->path, sort = config_.GetString("playback.folderOrder"),
                         job = ++folderJob_, touches = player_.Touches()] {
            const auto siblings = ListSiblingMedia(file, FolderOrder(sort, FolderOf(file)));
            std::wstring next;
            for (size_t i = 0; i + 1 < siblings.size(); ++i)
                if (_wcsicmp(siblings[i].c_str(), file.c_str()) == 0) {
                    next = siblings[i + 1];
                    break;
                }
            return [this, job, touches, next] {
                if (--folderWalks_ == 0) launchWalk_ = false;
                if (job != folderJob_ || next.empty() || player_.Touches() != touches || !player_.State().eof) return;
                PlayByItself([this, &next] { BuildFolderQueue(next); });
            };
        });
    } else if (finished == "close") {
        Quit();
    }
}

void App::PowerAfterFile(bool sleep) {
    constexpr UINT kWaitMs = 30000;
    ShowToast(main_.get(), Tr(sleep ? L"The PC goes to sleep in 30 seconds" : L"The PC turns off in 30 seconds"), "sleep",
              kWaitMs, Tr(L"Cancel"), [this] {
                  main_->CancelTimer(powerTimer_);
                  powerTimer_ = 0;
              });
    if (powerTimer_) main_->CancelTimer(powerTimer_);
    powerTimer_ = main_->StartTimer(kWaitMs, [this, sleep, touches = player_.Touches()] {
        powerTimer_ = 0;
        if (player_.Touches() == touches) desktop::PowerOff(sleep);  // played on meanwhile: someone is here
    });
}

// mpv picks up a broken connection of a file whose size the server states (it asks again from where it stopped),
// but a stream without a length that the server closes just ends. That is what a radio does when it restarts.
// Only a station started from the Radio pages (QueueItem::live) is opened again: nothing tells an endless stream
// from a finite one that ends the same way, and a film must not start over. The wait grows 1, 2, 4, 8, 16 s
// (stability::ReconnectWaitMs), and an attempt that fails (the server is still down) schedules the next.
bool App::ReconnectLiveStream() {
    const PlayerState& s = player_.State();
    const QueueItem* item = queue_.CurrentItem();
    if (!item || !item->live || !s.fileLoaded || s.seekable) return false;
    const std::wstring& path = item->path;
    if (path.rfind(L"http://", 0) != 0 && path.rfind(L"https://", 0) != 0) return false;
    if (!player_.GetPropertyString("file-size").empty()) return false;
    reconnects_ = stability::ReconnectsAfterCut(reconnects_, static_cast<int64_t>(GetTickCount64() - lastLoadTick_));
    return ScheduleReconnect(queue_.Current(), s.loadSerial);
}

bool App::ScheduleReconnect(int index, uint64_t serial) {
    const int wait = stability::ReconnectWaitMs(reconnects_);
    if (wait < 0 || index < 0 || index >= static_cast<int>(queue_.Items().size())) {
        if (reconnecting_) Log("reconnect: gave up after " + std::to_string(reconnects_) + " tries");
        reconnecting_ = false;
        return false;
    }
    Log("reconnect: try " + std::to_string(reconnects_ + 1) + " in " + std::to_string(wait) + " ms");
    if (reconnects_++ == 0) ShowToast(main_.get(), Tr(L"The stream was cut, reconnecting…"), "refresh", 3000);
    reconnecting_ = true;
    reconnectPath_ = queue_.Items()[static_cast<size_t>(index)].path;
    if (reconnectTimer_) main_->CancelTimer(reconnectTimer_);
    reconnectTimer_ = main_->StartTimer(static_cast<UINT>(wait), [this, index, serial] {
        reconnectTimer_ = 0;
        // Anything the person did meanwhile (another file, Stop, a seek to the start) leaves it be.
        const PlayerState& st = player_.State();
        if ((st.fileLoaded && !st.eof) || st.loadSerial != serial || queue_.Current() != index) {
            Log("reconnect: left alone, something else is playing or was asked for");
            reconnecting_ = false;
            return;
        }
        PlayByItself([this, index] { PlayIndex(index, false); });
        reconnecting_ = true;  // PlayIndex took it back: this open is ours
    });
    return true;
}

// A PC that wakes up often has a new sound device and sometimes a new graphics context; mpv and the swap chains
// recover by themselves nearly always. The pictures are asked to draw at once, so a lost device shows now, not at
// the next change. If playback then sits still (the position does not move, nothing is buffering), mpv is asked to
// open the sound output again, and if that does not help either, to seek to where it is.
void App::OnResumeFromSleep() {
    const ULONGLONG now = GetTickCount64();
    if (now - lastResume_ < 3000) return;  // RESUMEAUTOMATIC and RESUMESUSPEND both come
    lastResume_ = now;
    Log("resume from sleep");
    for (Host* h : Host::All())
        if (h->Hwnd()) InvalidateRect(h->Hwnd(), nullptr, FALSE);
    const PlayerState& s = player_.State();
    if (main_ && s.fileLoaded && !s.paused && !s.eof) CheckStalled(s.position, s.loadSerial, 1);
}

void App::CheckStalled(double from, uint64_t serial, int attempt) {
    if (stallTimer_) main_->CancelTimer(stallTimer_);
    stallTimer_ = main_->StartTimer(attempt == 1 ? 3000 : 4000, [this, from, serial, attempt] {
        stallTimer_ = 0;
        const PlayerState& s = player_.State();
        if (!s.fileLoaded || s.paused || s.eof || s.loadSerial != serial) return;
        // MOONBOW_TEST_RESUME_STALL: a test cannot make a real stall, so it says there is one.
        const bool forced = Host::Automation() && GetEnvironmentVariableW(L"MOONBOW_TEST_RESUME_STALL", nullptr, 0) > 0;
        if (!forced && (std::abs(s.position - from) > 0.3 || player_.GetPropertyString("paused-for-cache") == "yes")) return;
        if (attempt == 1) {
            Log("resume from sleep: playback sits still, opening the sound output again");
            player_.Command({"ao-reload"});
            CheckStalled(s.position, serial, 2);
        } else {
            Log("resume from sleep: still sitting, seeking to where it is");
            player_.Command({"seek", std::to_string(s.position), "absolute+exact"});
        }
    });
}

void App::ApplyWindowOptions() {
    if (!main_ || !main_->Hwnd()) return;
    const bool top = config_.GetBool("interface.alwaysOnTop");
    SetWindowPos(main_->Hwnd(), top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void App::FitWindowToVideo() {
    const std::string mode = config_.GetString("interface.autoResize");
    if (mode == "never" || (mode == "first" && fittedOnce_)) return;
    if (!main_ || !playerShown_ || main_->IsFullscreen() || main_->IsWindowMaximized() || main_->UiHidden() || VideoGrid::Get().On()) return;
    const PlayerState& s = player_.State();
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(main_->Hwnd(), MONITOR_DEFAULTTONEAREST), &mi)) return;
    const RECT& work = mi.rcWork;
    const double scale = main_->Scale();
    // Chrome around the video: title bar, control bar and the 10 DIP side frame.
    const double chromeW = 20 * scale, chromeH = (40 + 56) * scale;
    const double maxW = (work.right - work.left) * 0.85 - chromeW, maxH = (work.bottom - work.top) * 0.85 - chromeH;
    const double f = std::min({1.0, maxW / static_cast<double>(s.videoW), maxH / static_cast<double>(s.videoH)});
    int w = static_cast<int>(std::lround(static_cast<double>(s.videoW) * f + chromeW));
    int h = static_cast<int>(std::lround(static_cast<double>(s.videoH) * f + chromeH));
    w = std::max(w, static_cast<int>(760 * scale));
    h = std::max(h, static_cast<int>(440 * scale));
    const SIZE band = main_->FrameBand();  // the window's invisible resize band around the client area
    w += 2 * band.cx;
    h += band.cy;
    RECT cur;
    GetWindowRect(main_->Hwnd(), &cur);
    int x = (cur.left + cur.right) / 2 - w / 2, y = (cur.top + cur.bottom) / 2 - h / 2;
    x = std::clamp(x, static_cast<int>(work.left), std::max<int>(work.left, work.right - w));
    y = std::clamp(y, static_cast<int>(work.top), std::max<int>(work.top, work.bottom - h));
    if (IsRectEmpty(&preFitRect_)) preFitRect_ = cur;
    main_->ChangeSizeAhead(main_->ClientSizeFor(RECT{x, y, x + w, y + h}),
                           [&] { SetWindowPos(main_->Hwnd(), nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE); });
    fittedOnce_ = true;
}

void App::FitIfPending() {
    const PlayerState& s = player_.State();
    // Held back while the player waits for its first frame: ShowPlayer fits in the same step.
    if (!fitPending_ || playerPending_ || s.videoW <= 0 || s.videoH <= 0) return;
    fitPending_ = false;
    FitWindowToVideo();
    const bool full = config_.GetBool("video.startFullscreen") || std::exchange(openFullscreen_, false);
    if (full && s.hasVideo && main_ && !main_->IsFullscreen() && !main_->PictureInPicture() && playerShown_)
        main_->SetFullscreen(true, config_.GetString("interface.fullscreenScreen") == "primary");
    else if (config_.GetBool("video.startPip") && !full && s.hasVideo && main_ &&
             !main_->IsFullscreen() && !main_->PictureInPicture() && playerShown_)
        main_->SetPictureInPicture(true);
}

namespace {
// The longest the screen waits for a file's first frame before it shows the player anyway.
constexpr UINT kPlayerHoldMs = 700;
// A wait shorter than this reads as instant; a longer one shows the clicked item pressed.
constexpr UINT kSlowOpenMs = 150;
}  // namespace

void App::HoldPlayer() {
    holdSerial_ = player_.State().loadSerial;  // Open was just sent: this is the previous file's
    if (playerPending_ || !main_) return;
    playerPending_ = true;
    holdStart_ = ui::AnimFloat::Now();
    holdTimer_ = main_->StartTimer(kPlayerHoldMs, [this] {
        holdTimer_ = 0;
        ShowPlayer(true);
    });
    main_->StartTimer(kSlowOpenMs, [this] { main_->RequestRender(); });
    main_->RequestLayout();
}

std::wstring App::SlowOpeningPath() const {
    const QueueItem* item = queue_.CurrentItem();
    if (!playerPending_ || !item || ui::AnimFloat::Now() - holdStart_ < kSlowOpenMs - 1) return {};
    return item->path;
}

void App::CheckPlayerHold() {
    if (!playerPending_ || !main_) return;
    const PlayerState& s = player_.State();
    const QueueItem* item = queue_.CurrentItem();
    const bool failed = item && !failedPath_.empty() && failedPath_ == item->path;  // its error card shows
    const bool playing = s.fileLoaded && s.loadSerial > holdSerial_ && s.shownSerial == s.loadSerial;
    if (failed || (playing && (s.hasVideo || MusicCoverReady())))
        main_->Post([this] {
            if (playerPending_) ShowPlayer(true);
        });
}

bool App::FirstScreenReady() const {
    if (!started_) return false;
    // A file given at launch: the player's frame at once; its picture and cover fade in themselves.
    if (playerShown_) return true;
    if (OpensFileAtStart() || images_.Busy()) return false;
    // The library is scanned at every start: Home waits for its first results instead of
    // showing "Scanning your library" (or nothing) and then the cards.
    return libraryShown_ || library_.Roots().empty();
}

bool App::HasMedia() const {
    return player_.State().fileLoaded;
}

namespace {

// Subtitle files dropped onto a playing video are added to it.
bool AddedAsSubtitles(const std::vector<std::wstring>& paths) {
    App& app = TheApp();
    if (!app.player().State().fileLoaded) return false;
    for (const auto& p : paths) {
        const wchar_t* ext = PathFindExtensionW(p.c_str());
        bool sub = false;
        for (const wchar_t* e : {L".srt", L".ass", L".ssa", L".vtt", L".sub", L".sup", L".idx", L".smi"})
            if (_wcsicmp(ext, e) == 0) sub = true;
        if (!sub) return false;
    }
    for (const auto& p : paths) app.player().AddSubtitle(p);
    ShowToast(app.main(), Tr(L"Subtitles added"), "subtitles");
    return true;
}

void MissingFile(const std::wstring& path) {
    ShowToast(TheApp().main(), Fmt(Tr(L"File not found: {0}"), {FileNameOf(path)}), "info", 4000);
}

// Read and expand the inputs without touching the UI or the live library. In particular,
// an .m3u8 can contain tens of thousands of entries. Only the result crosses threads.
struct QueueInputs {
    std::vector<QueueItem> items;
    std::wstring missing, unreadable, name;
    size_t blocked = 0;
    std::vector<size_t> streams;  // torrent titles need the UI thread's metadata store

    void Add(std::wstring path) {
        if (torrent::IsStreamUrl(path)) streams.push_back(items.size());
        auto title = IsUrl(path) ? path : FileNameOf(path);
        items.push_back({std::move(path), std::move(title)});
    }

    void Playlist(const std::wstring& path) {
        std::vector<library::PlaylistItem> entries;
        size_t skipped = 0;
        if (!library::ReadM3u(path, &entries, 0, &skipped) || (entries.empty() && !skipped)) {
            if (unreadable.empty()) unreadable = path;
            return;
        }
        blocked += skipped;
        if (items.empty()) items.reserve(entries.size());
        for (auto& e : entries) items.push_back({std::move(e.path), std::move(e.title), e.duration});
    }

    void Finish() {
        if (!missing.empty()) MissingFile(missing);
        if (!unreadable.empty())
            ShowToast(TheApp().main(), Fmt(Tr(L"Couldn't read the playlist {0}"), {FileNameOf(unreadable)}), "info", 4000);
        if (blocked)
            ShowToast(TheApp().main(),
                      Fmt(Tr(L"Skipped lines a playlist may not open: {0}"), {std::to_wstring(blocked)}), "info", 6000);
        for (size_t i : streams) items[i].title = torrents::Title(items[i].path);
    }
};

}  // namespace

void App::CollectInputs(std::vector<std::wstring> paths, bool append) {
    ++folderWalks_;
    launchWalk_ = launchWalk_ || launchAt_ >= 0;
    pendingAdds_ = std::make_shared<std::vector<std::wstring>>();
    collectingRequest_ = openRequest_;
    RunInBackground([this, paths = std::move(paths), append, request = openRequest_, adds = pendingAdds_,
                     recursive = config_.GetString("library.openFolder") != "folder",
                     sort = config_.GetString("playback.folderOrder")]() mutable {
        QueueInputs result;
        result.items.reserve(paths.size());
        std::wstring only;
        size_t found = 0;
        for (auto& path : paths) {
            const bool url = IsUrl(path);
            const DWORD attr = url ? 0 : GetFileAttributesW(library::LongPath(path).c_str());
            if (attr == INVALID_FILE_ATTRIBUTES) {
                if (result.missing.empty()) result.missing = path;
                continue;
            }
            if (++found == 1 && paths.size() > 1) only = path;
            if (attr & FILE_ATTRIBUTE_DIRECTORY) {
                for (auto& file : MediaInFolder(path, recursive, FolderOrder(sort, path))) result.Add(std::move(file));
            } else if (!url && (append || paths.size() == 1) && IsPlaylistFile(path)) {
                if (!append) result.name = library::StemOf(path);
                result.Playlist(path);
            } else {
                result.Add(std::move(path));
            }
        }
        return [this, append, request, adds, found, only = std::move(only), result = std::move(result)]() mutable {
            if (--folderWalks_ == 0) launchWalk_ = false;
            if (pendingAdds_ == adds) pendingAdds_.reset();
            if (request != openRequest_) return;
            result.Finish();
            // Exactly one surviving input from a selection keeps the single-file rules
            // (including discs, playlists and the folder queue).
            if (!append && found == 1 && !only.empty())
                Open({only});
            else if (append && !result.items.empty())
                AppendItems(std::move(result.items));
            else if (!result.items.empty())
                PlayQueueItems(std::move(result.items), 0, std::move(result.name));
            if (!adds->empty()) Enqueue(*adds);
        };
    });
}

void App::Enqueue(const std::vector<std::wstring>& paths) {
    if (paths.empty()) return;
    if (torrents::Any(paths)) {  // into the torrent list: what plays goes on
        torrents::AddOnly(paths);
        std::vector<std::wstring> rest;
        for (const auto& p : paths)
            if (!torrent::IsTorrentInput(p)) rest.push_back(p);
        Enqueue(rest);
        return;
    }
    if (AddedAsSubtitles(paths)) return;
    if (pendingAdds_ && collectingRequest_ == openRequest_) {
        pendingAdds_->insert(pendingAdds_->end(), paths.begin(), paths.end());
        return;
    }
    if (paths.size() == 1 && (IsUrl(paths[0]) || !IsPlaylistFile(paths[0]))) {
        const DWORD attr = IsUrl(paths[0]) ? 0 : GetFileAttributesW(library::LongPath(paths[0]).c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) return MissingFile(paths[0]);
        if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) return AppendItems({ItemFor(paths[0])});
    }
    CollectInputs(paths, true);
}

void App::AppendItems(std::vector<QueueItem> items) {
    const long long added = static_cast<long long>(items.size());
    const int first = static_cast<int>(queue_.Items().size());
    queue_.Add(std::move(items));
    if (!player_.State().fileLoaded && pendingOpen_.empty() && pendingIndex_ < 0 && openAt_ < 0) {
        PlayByItself([this, first] { PlayIndex(first, false); });
        return;
    }
    ShowToast(main_.get(), Fmt(Tr(L"Added to the queue: {0}"), {std::to_wstring(added)}), "list");
}

// A folder's queue in the order the user gave it last time (ui.json "queue.folderOrders":
// {"<folder, lower case>": ["<name relative to it>", ...]}, the latest last, at most 200 folders).
static std::vector<std::wstring> SavedFolderOrder(const std::wstring& folder, const std::string& orders) {
    std::vector<std::wstring> out;
    const auto doc = json::Parse(orders);
    if (!doc) return out;
    if (const json::Value* list = doc->Find(json::ToUtf8(library::PathKey(folder))))
        for (const json::Value& v : list->AsArray())
            if (v.IsString()) out.push_back(v.AsWString());
    return out;
}

// The user moved or sorted the items of a folder's queue: that order comes back next time the
// folder plays (the folder's files only; files added from elsewhere don't count).
void App::RememberFolderOrder() {
    if (folderQueue_.empty() || history_.IsExcluded(folderQueue_ + L"\\")) return;
    const std::wstring prefix = folderQueue_ + L'\\';
    json::Value list = json::Value::MakeArray();
    for (const QueueItem& item : queue_.Items())
        if (item.path.size() > prefix.size() && _wcsnicmp(item.path.c_str(), prefix.c_str(), prefix.size()) == 0)
            list.Push(json::ToUtf8(item.path.substr(prefix.size())));
    json::Value doc = json::Parse(UiValue("queue.folderOrders")).value_or(json::Value::MakeObject());
    if (!doc.IsObject()) doc = json::Value::MakeObject();
    const std::string key = json::ToUtf8(library::PathKey(folderQueue_));
    doc.Erase(key);  // to the end: the latest folders stay when the list is full
    if (list.size() > 0) doc.Set(key, std::move(list));
    json::Value::Object& folders = doc.MutObject();
    if (folders.size() > 200) folders.erase(folders.begin(), folders.end() - 200);
    SetUiValue("queue.folderOrders", json::Serialize(doc));
}

void App::BuildFolderQueue(std::wstring file) {
    if (!config_.GetBool("playback.folderAsPlaylist")) {
        PlayQueueItems({ItemFor(file)}, 0);
        return;
    }
    const std::wstring folder = FolderOf(file);
    // Start the chosen file immediately. The worker only fills in the queue around it.
    PlayQueueItems({ItemFor(file)}, 0, FileNameOf(folder));
    folderQueue_ = folder;
    if (folder.empty() || !(library::IsMediaPath(file) || library::IsAnimationPath(file))) return;
    ++folderWalks_;
    RunInBackground([this, job = ++folderJob_, file = std::move(file), folder,
                     sort = config_.GetString("playback.folderOrder"), orders = UiValue("queue.folderOrders")] {
        auto paths = ApplySavedOrder(ListSiblingMedia(file, FolderOrder(sort, folder)), folder,
                                     SavedFolderOrder(folder, orders));
        const auto kind = library::KindOf(file);
        std::vector<QueueItem> items;
        items.reserve(paths.size());
        int index = -1;
        for (auto& path : paths) {
            if (library::KindOf(path) != kind) continue;
            if (_wcsicmp(path.c_str(), file.c_str()) == 0) index = static_cast<int>(items.size());
            auto title = FileNameOf(path);
            items.push_back({std::move(path), std::move(title)});
        }
        return [this, job, index, items = std::move(items)]() mutable {
            if (--folderWalks_ == 0) launchWalk_ = false;
            if (job != folderJob_ || index < 0 || items.size() < 2 || !queue_.CurrentItem()) return;
            // Keep the exact path handed to mpv and any title/duration learned during the walk.
            items[static_cast<size_t>(index)] = *queue_.CurrentItem();
            if (pendingIndex_ >= 0) pendingIndex_ = index;
            settingCurrent_ = true;
            queue_.Set(std::move(items), index, queue_.Name());
            settingCurrent_ = false;
            // idle-active may still reflect the previous file while loadfile is in flight.
            SyncNextInPlayer(openAt_ >= 0);
        };
    });
}

void App::Open(const std::vector<std::wstring>& paths) {
    if (paths.empty()) return;
    if (AddedAsSubtitles(paths)) return;  // keep an in-flight folder queue for the same video
    if (main_) EnsurePlayerStarted();
    ++openRequest_;
    if (!engineReady_ && !main_) {
        pendingOpen_ = paths;
        pendingIndex_ = -1;  // the newer request wins
        return;
    }
    // Magnet links, info hashes and .torrent files stream (app/Torrents).
    if (torrents::Any(paths)) {
        ++folderJob_;
        const std::vector<std::wstring> inputs = paths;
        // A launch's request is taken here: a link waiting for its file list must not open again
        // once mpv is ready.
        pendingOpen_.clear();
        torrents::Open(inputs);
        return;
    }
    if (paths.size() > 1 || (!IsUrl(paths[0]) && IsPlaylistFile(paths[0]))) {
        pendingOpen_.clear();
        pendingIndex_ = -1;
        ++folderJob_;
        CollectInputs(paths, false);
        return;
    }
    if (!IsUrl(paths[0])) {
        const DWORD attr = GetFileAttributesW(library::LongPath(paths[0]).c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) return MissingFile(paths[0]);
        const bool folderInput = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
        // Ordinary media needs just the one attribute query above, including on a share.
        if (!folderInput && (library::IsMediaPath(paths[0]) || library::IsAnimationPath(paths[0]))) return BuildFolderQueue(paths[0]);
        // A DVD or Blu-ray (an .iso, a disc folder): mpv plays it as a disc, with its menus.
        if (const std::wstring disc = library::DiscEntry(paths[0]); !disc.empty()) {
            std::wstring title = paths[0];
            while (title.size() > 3 && (title.back() == L'\\' || title.back() == L'/')) title.pop_back();
            title = FileNameOf(title);
            if (const size_t dot = title.find_last_of(L'.'); dot != std::wstring::npos && !folderInput)
                title.resize(dot);
            QueueItem item = ItemFor(disc);
            item.title = title;
            PlayQueueItems({item}, 0, title);
            return;
        }
        if (folderInput) {
            std::wstring folder = paths[0];
            while (folder.size() > 3 && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();
            pendingOpen_.clear();  // the walk takes a launch's request (and any queue waiting for mpv)
            pendingIndex_ = -1;
            ++folderJob_;
            ++folderWalks_;
            launchWalk_ = launchWalk_ || launchAt_ >= 0;
            // Build the entire ordered queue on the worker. Posting only paths used to copy
            // thousands of strings and parse every saved folder order on the UI thread.
            RunInBackground([this, folder, request = openRequest_, recursive = config_.GetString("library.openFolder") != "folder",
                             sort = config_.GetString("playback.folderOrder"), orders = UiValue("queue.folderOrders")] {
                auto paths = ApplySavedOrder(MediaInFolder(folder, recursive, FolderOrder(sort, folder)), folder,
                                             SavedFolderOrder(folder, orders));
                std::vector<QueueItem> items;
                items.reserve(paths.size());
                for (auto& path : paths) {
                    auto title = FileNameOf(path);
                    items.push_back({std::move(path), std::move(title)});
                }
                return [this, request, folder, items = std::move(items)]() mutable {
                    if (--folderWalks_ == 0) launchWalk_ = false;
                    if (request != openRequest_) return;
                    if (items.empty()) {
                        ShowToast(main_.get(), Tr(L"No media files in this folder"), "folder");
                        return;
                    }
                    PlayQueueItems(std::move(items), 0, FileNameOf(folder));
                    folderQueue_ = folder;
                };
            });
            return;
        }
        BuildFolderQueue(paths[0]);
        return;
    }
    pendingOpen_.clear();
    pendingIndex_ = -1;
    ++folderJob_;
    PlayQueueItems({ItemFor(paths[0])}, 0);
}

void App::PlayQueueItems(std::vector<QueueItem> items, int index, std::wstring name, bool showPlayer) {
    if (items.empty()) return;
    folderQueue_.clear();  // the callers that play a folder set it again
    ++folderJob_;
    settingCurrent_ = true;  // loadfile replaces the old playlist, including its next item
    SaveHistoryPosition();  // the queue still knows the file this open takes the place of
    auto previous = queue_.Set(std::move(items), index, std::move(name));
    settingCurrent_ = false;
    VideoGrid::Get().OnNewQueue();
    PlayIndex(queue_.Current(), showPlayer);
    // Switching out of a large playlist can free hundreds of thousands of strings.
    // Only the old data goes to the pool. If submission fails, free it here.
    if (previous.size() >= 4096) {
        using Items = std::vector<QueueItem>;
        auto old = std::make_unique<Items>(std::move(previous));
        auto dispose = [](PTP_CALLBACK_INSTANCE, void* data) { delete static_cast<Items*>(data); };
        if (TrySubmitThreadpoolCallback(dispose, old.get(), nullptr)) old.release();
    }
}

void App::SeekTimeline(double seconds, bool exact, bool scrubbing) {
    player_.SeekTimeline(seconds, exact, scrubbing);
    if (!main_) return;  // the window goes, and its seek bar with it
    main_->CancelTimer(seekTimer_);
    // A damaged index can leave mpv without a restart event. Never leave the
    // temporary pause or the optimistic time on screen indefinitely.
    seekTimer_ = main_->StartTimer(scrubbing ? 60 : 3000, [this, exact, scrubbing] {
        seekTimer_ = 0;
        const double target = player_.State().seekTarget;
        if (quitting_ || target < 0) return;
        if (scrubbing) return player_.SeekTimeline(target, exact, true);  // the pointer rests: its exact frame
        player_.FinishTimelineSeek();
        playerChanged.Emit(kChangeSeek | kChangeTime);
    });
}

void App::EndOpening() {
    openAt_ = -1;
    if (main_) {
        main_->CancelTimer(loadingTimer_);
        main_->RequestRender();  // the loading line goes
    }
    loadingTimer_ = 0;
}

void App::PlayIndex(int index, bool showPlayer) {
    EnsurePlayerStarted();
    reconnecting_ = false;  // an open of the person's own (ScheduleReconnect says so again when it is the radio's)
    ++openRequest_;
    settingCurrent_ = true;
    SaveHistoryPosition();
    if (queue_.Current() != index) queue_.SetCurrent(index);
    settingCurrent_ = false;
    const QueueItem* item = queue_.CurrentItem();
    if (!item) return;
    // The wait runs from the launch for a file given at launch; an open still in flight keeps its
    // loading line.
    if (openAt_ < 0) {
        openAt_ = launchAt_ >= 0 ? launchAt_ : ui::AnimFloat::Now();
        if (main_) {
            const double left = kLoadingLineMs - (ui::AnimFloat::Now() - openAt_);
            loadingTimer_ = main_->StartTimer(static_cast<UINT>(std::max(1.0, std::ceil(left))), [this] {
                loadingTimer_ = 0;
                main_->RequestRender();
            });
        }
    }
    openSerial_ = player_.State().loadSerial;
    if (!engineReady_) {
        // Keep the queue (a playlist, a folder) as built: reopening the path would rebuild it
        // from the file's folder.
        pendingOpen_.clear();
        pendingIndex_ = queue_.Current();
        pendingShowPlayer_ = showPlayer;
        // At launch the player's frame comes at once, while mpv starts.
        if (showPlayer && !playerShown_ && main_ && !main_->ContentShown()) ShowPlayer(true);
        return;
    }
    // A jump the user asked for: "replace" (it also drops the queued next file), then queue anew.
    player_.Open(item->path);
    SyncNextInPlayer(true);
    // "Start playing as soon as a file opens"; the next item of a running queue always plays.
    player_.SetPause(!config_.GetBool("playback.autoPlay") && !player_.State().fileLoaded);
    if (showPlayer && !playerShown_) {
        // At launch the player's frame comes at once. Later the current screen stays until the first frame.
        // A torrent's first picture waits for peers: the player comes at once and says so.
        if (main_ && main_->ContentShown() && !torrent::IsStreamUrl(item->path))
            HoldPlayer();
        else
            ShowPlayer(true);
    }
}

void App::SyncNextInPlayer(bool force) {
    if (!engineReady_) return;
    // Nothing plays: an entry left in mpv's playlist would wait there for no reason.
    if (!force && player_.State().idle) return;
    // Repeat One: no entry, OnPlaybackEnded seeks back instead.
    int i = config_.GetBool("playback.stopAfterEach") || !Live().afterFile.empty() ? -1 : queue_.GaplessNextIndex();
    // mpv would open the next episode of a torrent ahead of time and take bandwidth from this one.
    if (i >= 0 && torrent::IsStreamUrl(queue_.Items()[static_cast<size_t>(i)].path)) i = -1;
    // A station never ends by itself: with an entry waiting, mpv would move on the moment the stream is cut and the
    // station would be skipped instead of opened again (ReconnectLiveStream).
    // Nor does an animation, which repeats: the next one would be drawn ahead for nothing.
    if (const QueueItem* now = queue_.CurrentItem(); i >= 0 && now && (now->live || library::IsAnimationPath(now->path))) i = -1;
    if (player_.loopFiles) i = -1;  // in the grid every file repeats
    if (player_.Remoted()) i = -1;  // mpv stands still: OnPlaybackEnded opens the next one
    queuedIndex_ = i;
    player_.QueueNext(i >= 0 ? queue_.Items()[static_cast<size_t>(i)].path : std::wstring());
}

void App::RemoveFromQueue(int index) {
    if (index < 0 || index >= static_cast<int>(queue_.Items().size())) return;
    if (index != queue_.Current() || player_.State().idle) {
        queue_.Remove(index);
        return;
    }
    const bool hasNext = queue_.Items().size() > 1 && queue_.NextIndex(true) >= 0 && queue_.NextIndex(true) != index;
    settingCurrent_ = true;
    queue_.Remove(index);
    settingCurrent_ = false;
    if (hasNext)
        PlayIndex(queue_.Current(), false);
    else
        StopPlayback();
}

void App::OnAdvanced() {
    // The item that just ended gets what Next() saves for it: a finished position, no resume point.
    // Not one mpv skipped because it failed (a NAS asleep, a file only in the cloud): not watched.
    if (const QueueItem* prev = queue_.CurrentItem(); prev && prev->path != player_.State().skippedPath) {
        player_.ForgetPosition(prev->path);
        const double d = player_.AdvancedFromDuration();
        if (d > 0 && config_.GetBool("privacy.saveHistory") && config_.GetBool("privacy.rememberPosition"))
            history_.UpdatePosition(prev->path, d, d);
    }
    lastRestart_ = 0;
    // By path: the queue may have been edited between mpv taking the entry and this event.
    if (const int i = queue_.IndexOfStarted(player_.AdvancedPath(), queuedIndex_); i >= 0) {
        settingCurrent_ = true;
        queue_.SetCurrent(i);
        settingCurrent_ = false;
    }
    queuedIndex_ = -1;
    SyncNextInPlayer(true);
}

bool App::Next(bool userAction) {
    SaveHistoryPosition();
    const int i = queue_.NextIndex(userAction);
    if (i < 0) return false;
    if (i == queue_.Current() && !userAction) {
        player_.SeekAbsolute(0, true);
        player_.SetPause(false);
        return true;
    }
    PlayIndex(i, false);
    return true;
}

bool App::ContinueAfterStop() {
    const PlayerState& s = player_.State();
    const bool stopped = stoppedAfter_ != 0 && stoppedAfter_ == s.loadSerial && s.fileLoaded && s.eof && s.paused;
    stoppedAfter_ = 0;
    return stopped && Next(false);
}

void App::Previous() {
    const double now = ui::AnimFloat::Now();
    const PlayerState& ps = player_.State();
    if (ps.fileLoaded && ps.position > 3 && !ps.eof && now - lastRestart_ > 3000) {
        player_.SeekAbsolute(0, true);
        lastRestart_ = now;
        return;
    }
    lastRestart_ = 0;
    const int i = queue_.PrevIndex();
    if (i >= 0) PlayIndex(i, false);
}

void App::StopPlayback() {
    ++folderJob_;
    pendingIndex_ = -1;
    pendingOpen_.clear();
    ++openRequest_;
    failedPath_.clear();
    EndOpening();
    SaveHistoryPosition();
    if (engineReady_) player_.Stop();
    if (main_ && main_->IsFullscreen()) main_->SetFullscreen(false);
    ShowPlayer(false);
}

void App::OpenFileDialog(bool grid) {
    auto files = FileDialog(main_->Hwnd(), false, true, false);
    if (files.empty()) return;
    if (grid) VideoGrid::Get().OpenNext();
    Open(files);
}

void App::OpenFolderDialog() {
    auto folders = FileDialog(main_->Hwnd(), true, false, false);
    if (!folders.empty()) Open(folders);
}

void App::OpenSubtitleDialog() {
    if (!player_.State().fileLoaded) return;
    // The file the subtitles are for: playback goes on while the dialog is open (B11).
    const std::wstring media = player_.LoadedPath();
    const std::vector<std::wstring> files = FileDialog(main_->Hwnd(), false, true, true);
    if (!files.empty() && (!player_.State().fileLoaded || player_.LoadedPath() != media)) {
        ShowToast(main_.get(), Tr(L"Another file is playing now: nothing was added"), "info", 4000);
        return;
    }
    for (const auto& f : files) player_.AddSubtitle(f);
}

void App::OpenUrl(const std::wstring& url) {
    if (url.empty())
        ShowNetworkStreamDialog();
    else
        Open({url});
}

void App::ScanCurrentLoudness() {
    if (quitting_ || !main_ || !player_.FileSettled() || !player_.Api().mpv_create) return;
    const std::wstring path = player_.LoadedPath();
    if (path.empty() || IsUrl(path)) return;
    ShowToast(main_.get(), Tr(L"Scanning loudness (EBU R128)…"), "waveform_twotone", 3000);
    const MpvApi api = player_.Api();
    const bool useWorker = config_.GetBool("performance.backgroundWorker");
    const double seconds = player_.State().duration;
    RunInBackground([this, api, path, useWorker, seconds]() -> std::function<void()> {
        audio::LoudnessResult res;
        // In the background worker process (a damaged file cannot take the player down), else here.
        if (!useWorker || !audio::worker::Client().Loudness(path, seconds, {}, &res))
            res = audio::ScanFileLoudness(api, path);
        return [this, path, res] {
            if (quitting_ || !main_) return;
            if (!res.ok) {
                ShowToast(main_.get(), Tr(L"Could not scan loudness"), "info");
                return;
            }
            Live().SaveLoudness(path, res.integratedLufs);
            const double gain = audio::LoudnessGainDb(res.integratedLufs, config_.GetDouble("audio.loudnessTarget"));
            if (player_.FileSettled() && _wcsicmp(player_.LoadedPath().c_str(), path.c_str()) == 0)
                LoudnessScan::Get().ApplyToPlayer(path);
            wchar_t lufsBuf[32], gainBuf[32];
            swprintf_s(lufsBuf, L"%.1f", res.integratedLufs);
            swprintf_s(gainBuf, L"%+.1f", gain);
            ShowToast(main_.get(), Fmt(Tr(L"Loudness: {0} LUFS ({1} dB)"), {lufsBuf, gainBuf}), "waveform_twotone", 5000);
        };
    });
}

namespace {

struct SaveType {
    std::wstring label, pattern;
};

// `index` (1-based, as the dialog counts) is the file type shown first and, on return, the one picked.
std::wstring PickSaveTypedPath(HWND owner, const std::wstring& defaultName, const std::vector<SaveType>& types,
                               UINT* index, const wchar_t* defExt) {
    gfx::ComPtr<IFileDialog> dlg;
    if (FAILED(ui::Host::CoCreateDialog(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
        return {};
    std::vector<COMDLG_FILTERSPEC> spec;
    for (const SaveType& t : types) spec.push_back({t.label.c_str(), t.pattern.c_str()});
    dlg->SetFileTypes(static_cast<UINT>(spec.size()), spec.data());
    if (index) dlg->SetFileTypeIndex(*index);
    if (defExt) dlg->SetDefaultExtension(defExt);
    FILEOPENDIALOGOPTIONS opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
    dlg->SetFileName(defaultName.c_str());
    if (FAILED(dlg->Show(owner))) return {};
    if (index) dlg->GetFileTypeIndex(index);
    gfx::ComPtr<IShellItem> item;
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(dlg->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        out = path;
        CoTaskMemFree(path);
    }
    return out;
}

std::wstring PickSaveExportPath(HWND owner, const std::wstring& defaultName, const wchar_t* filterLabel,
                                const wchar_t* pattern, const wchar_t* defExt) {
    return PickSaveTypedPath(owner, defaultName, {{filterLabel, pattern}}, nullptr, defExt);
}

// The save dialog: the file type is the format. Matroska keeps the packets as they are, the others are
// encoded; a song has only the sound formats, a vector animation has no packets. The last pick is remembered.
std::wstring PickClipPath(HWND owner, const std::wstring& stem, bool hasVideo, bool packets, video::ClipFormat* format) {
    struct Kind {
        const char* name;
        const wchar_t* ext;
        video::ClipFormat format;
    };
    std::vector<Kind> kinds = {{"mp3", L".mp3", video::ClipFormat::Mp3}, {"flac", L".flac", video::ClipFormat::Flac}};
    std::vector<SaveType> types = {{Tr(L"Sound only, MP3 (.mp3)"), L"*.mp3"},
                                   {Tr(L"Sound only, lossless FLAC (.flac)"), L"*.flac"}};
    if (hasVideo) {
        kinds.insert(kinds.begin(), {"mp4", L".mp4", video::ClipFormat::Mp4});
        types.insert(types.begin(), {Tr(L"MP4 video, H.264 (.mp4)"), L"*.mp4"});
        kinds.push_back({"gif", L".gif", video::ClipFormat::Gif});
        types.push_back({Tr(L"Animated GIF (.gif)"), L"*.gif"});
    }
    if (hasVideo && packets) {
        kinds.push_back({"mkv", L".mkv", video::ClipFormat::Copy});
        types.push_back({Tr(L"Matroska video, original quality (.mkv)"), L"*.mkv"});
    }
    const std::string last = TheApp().UiValue("clip.format", kinds[0].name);
    UINT index = 1;
    for (UINT i = 0; i < kinds.size(); ++i)
        if (last == kinds[i].name) index = i + 1;
    std::wstring out = PickSaveTypedPath(owner, stem + kinds[index - 1].ext, types, &index, nullptr);
    if (out.empty()) return {};
    const Kind& picked = kinds[std::clamp<UINT>(index, 1, static_cast<UINT>(kinds.size())) - 1];
    // A name typed with another extension (.mov) gets the picked type's; one of the list is kept as typed.
    const size_t dot = out.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? std::wstring() : out.substr(dot);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(std::towlower(c));
    if (std::none_of(kinds.begin(), kinds.end(), [&](const Kind& k) { return ext == k.ext; })) out += picked.ext;
    *format = video::ClipFormatOf(out);
    for (const Kind& k : kinds)
        if (k.format == *format) TheApp().SetUiValue("clip.format", k.name);
    return out;
}

video::ClipSource ClipSourceOf(const PlayerState& s) {
    video::ClipSource c;
    c.fps = s.videoFps;
    c.hdr = s.hdr;
    c.duration = s.duration;
    for (const Track& t : s.tracks)  // the clip reads the file alone; the language is the one that plays
        if (t.type == L"audio" && !t.external) {
            c.hasAudio = true;
            if (t.selected) c.aid = t.id;
        }
    return c;
}

std::wstring StemOf(const std::wstring& path) {
    std::wstring name = FileNameOf(path);
    const size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) name.resize(dot);
    return name;
}

}  // namespace

void App::ExportContactSheet() {
    if (quitting_ || !main_ || ui::Host::Automation() || !player_.FileSettled() || !player_.State().hasVideo ||
        player_.State().duration <= 1.0 || !player_.Api().mpv_create)
        return;
    const std::wstring src = player_.LoadedPath();
    if (src.empty() || IsUrl(src)) return;
    const std::wstring filterLabel = Tr(L"PNG image (.png)");
    const std::wstring out =
        PickSaveExportPath(main_->Hwnd(), StemOf(src) + L" - Contact Sheet.png", filterLabel.c_str(), L"*.png", L"png");
    if (out.empty()) return;

    ShowToast(main_.get(), Tr(L"Generating contact sheet…"), "grid", 4000);
    const MpvApi api = player_.Api();
    const double duration = player_.State().duration;
    RunInBackground([this, api, src, duration, out]() -> std::function<void()> {
        const bool ok = video::GenerateContactSheet(api, nullptr, src, duration, out);
        return [this, ok, out] {
            if (quitting_ || !main_) return;
            if (!ok) {
                ShowToast(main_.get(), Tr(L"Could not create contact sheet"), "info");
                return;
            }
            ShowToast(main_.get(), Tr(L"Contact sheet saved"), "grid", 6000, Tr(L"Open"),
                      [out] { ui::Host::ShellOpen(nullptr, L"open", out.c_str(), nullptr, nullptr, SW_SHOWNORMAL); });
        };
    });
}

void App::SaveAs() {
    if (quitting_ || !main_ || ui::Host::Automation() || !player_.FileSettled() || !player_.Api().mpv_create) return;
    const std::wstring src = player_.LoadedPath();
    if (src.empty() || IsUrl(src)) return;
    if (saveCancel_) {
        ShowToast(main_.get(), Tr(L"Wait until the last file is saved"), "info", 4000);
        return;
    }
    const LiveValues& lv = Live().V();
    const bool part = !std::isnan(lv.abA) && !std::isnan(lv.abB) && lv.abB > lv.abA + 0.1;
    const double a = part ? lv.abA : 0, b = part ? lv.abB : player_.State().duration;
    const video::ClipSource info = ClipSourceOf(player_.State());

    video::ClipFormat format = video::ClipFormat::Copy;
    const std::wstring out = PickClipPath(main_->Hwnd(), StemOf(src) + Tr(part ? L" - Clip" : L" - Copy"),
                                          player_.State().hasVideo, !library::IsAnimationPath(src), &format);
    if (out.empty()) return;
    if ((format == video::ClipFormat::Mp3 || format == video::ClipFormat::Flac) && !info.hasAudio) {
        ShowToast(main_.get(), Tr(L"This file has no sound to save"), "info", 5000);
        return;
    }
    if (format == video::ClipFormat::Gif && b - a > video::kGifMaxSeconds) {
        ShowToast(main_.get(), Tr(L"A GIF can be 60 seconds at most: set an A-B loop first."), "info", 6000);
        return;
    }

    // A film takes minutes: the toast counts and can stop it. It comes back when another one took its place.
    saveCancel_ = std::make_shared<std::atomic<bool>>(false);
    auto done = std::make_shared<std::atomic<int>>(0);
    auto show = [this, done, cancel = saveCancel_, id = uint64_t{0}]() mutable {
        const std::wstring text = Fmt(Tr(L"Saving… {0}%"), done->load());
        if (UpdateToast(main_.get(), id, text) || ToastShown(main_.get())) return;
        id = ShowToast(main_.get(), text, "save", 3600000, Tr(L"Stop"), [cancel] { *cancel = true; });
    };
    show();
    const UINT_PTR ticking = main_->StartTimer(1000, show, true);
    const MpvApi api = player_.Api();
    RunInBackground([this, api, src, a, b, out, info, done, ticking, cancel = saveCancel_]() -> std::function<void()> {
        const bool ok = video::ExportAbClip(api, src, a, b, out, info, cancel.get(), done.get());
        return [this, ok, out, ticking, cancel] {
            if (quitting_ || !main_) return;
            main_->CancelTimer(ticking);
            saveCancel_.reset();
            if (!ok) {
                ShowToast(main_.get(), Tr(*cancel ? L"Stopped, nothing was saved" : L"Could not save the file"), "info");
                return;
            }
            ShowToast(main_.get(), Fmt(Tr(L"Saved: {0}"), {FileNameOf(out)}), "save", 6000, Tr(L"Open folder"), [out] {
                const std::wstring arg = L"/select,\"" + out + L"\"";
                ui::Host::ShellOpen(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
            });
        };
    });
}

void App::OpenCamera() {
    const std::vector<std::wstring> names = desktop::Cameras();
    auto open = [this](const std::wstring& name) {
        // shortcut: a name with ':' or '=' can't be told from lavf's own syntax; use its device path if one turns up.
        PlayQueueItems({QueueItem{L"av://dshow:video=" + name, name}}, 0);
    };
    if (names.empty()) {
        ShowToast(main_.get(), Tr(L"No camera is connected"), "info", 4000);
    } else if (names.size() == 1) {
        open(names[0]);
    } else {
        std::vector<ui::MenuItem> items;
        for (const std::wstring& name : names) {
            ui::MenuItem m{name, L"", "capture-device"};
            m.action = [open, name] { open(name); };
            items.push_back(std::move(m));
        }
        const ui::Size c = main_->ClientSize();
        ui::ShowMenu(main_.get(), {c.w / 2 - 160, c.h / 3, 320, 0}, std::move(items), ui::Place::Below, 320);
    }
}

void App::DeleteCurrent() {
    const QueueItem* item = queue_.CurrentItem();
    if (!item || IsUrl(item->path)) return;
    const std::wstring path = item->path;
    lib::ShowConfirm(Tr(L"Delete this file?"), Fmt(Tr(L"“{0}” will be moved to the Recycle Bin."), {FileNameOf(path)}),
                     Tr(L"Delete"), [this, path] {
                         // The queue may have moved on while the question was open.
                         for (int i = 0; i < static_cast<int>(queue_.Items().size()); ++i)
                             if (queue_.Items()[static_cast<size_t>(i)].path == path) {
                                 RemoveFromQueue(i);
                                 break;
                             }
                         RunInBackground([this, path]() -> std::function<void()> {
                             const bool ok = desktop::Recycle(path);
                             return [this, ok, path] {
                                 ShowToast(main_.get(),
                                           Fmt(Tr(ok ? L"“{0}” is in the Recycle Bin" : L"Could not delete “{0}”"), {FileNameOf(path)}),
                                           ok ? "remove" : "info", 4000);
                             };
                         });
                     });
}

void App::Navigate(Route r) {
    if (!Has(r.section)) r = {};
    if (r == route()) {
        routeChanged.Emit();
        return;
    }
    routeLeaving.Emit();
    nav_.resize(static_cast<size_t>(historyPos_) + 1);
    nav_.push_back(NavEntry{std::move(r), {}});
    if (nav_.size() > 100) nav_.erase(nav_.begin());
    historyPos_ = static_cast<int>(nav_.size()) - 1;
    routeChanged.Emit();
}

// Back and Forward step over the pages of playlists deleted since: they would only say
// "Playlist not found" (UX-9). The last page of the history is kept even then. Pages of a part
// switched off since go the same way.
bool App::DeadRoute(const Route& r) const {
    return !Has(r.section) || r.section == Section::Playlists && !r.path.empty() && !playlists_.Find(WideToUtf8(r.path));
}

void App::GoBack() {
    if (!CanGoBack()) return;
    routeLeaving.Emit();
    --historyPos_;
    while (historyPos_ > 0 && DeadRoute(route())) --historyPos_;
    routeChanged.Emit();
}

void App::GoForward() {
    if (!CanGoForward()) return;
    routeLeaving.Emit();
    ++historyPos_;
    while (CanGoForward() && DeadRoute(route())) ++historyPos_;
    routeChanged.Emit();
}

void App::ShowPlayer(bool show) {
    show = show || !HasLibrary();  // the player is all there is
    if (!show && scanTimer_) StartLibraryScan();
    if (show) EnsurePlayerStarted();
    const bool held = playerPending_;
    if (held) {
        playerPending_ = false;
        if (holdTimer_ && main_) main_->CancelTimer(holdTimer_);
        holdTimer_ = 0;
    }
    if (show == playerShown_) {
        if (held) {
            if (main_) main_->RequestLayout();  // the video window the hold placed goes
            screenChanged.Emit();               // pages and the title kept still for the hold catch up
            ReleaseHeldOsd(show);
        }
        return;
    }
    playerShown_ = show;
    if (!show && main_ && main_->IsFullscreen()) main_->SetFullscreen(false);
    // Space and the arrows belong to the player once it is shown.
    if (show && main_) main_->SetFocus(nullptr);
    // Back in the library: undo the video-sized window.
    if (!show && main_ && !IsRectEmpty(&preFitRect_)) {
        if (!main_->IsWindowMaximized() && !IsIconic(main_->Hwnd())) {
            const RECT r = preFitRect_;
            main_->ChangeSizeAhead(main_->ClientSizeFor(r), [&] {
                SetWindowPos(main_->Hwnd(), nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            });
        }
        preFitRect_ = {};
    }
    if (main_) main_->UpdateScreen();
    if (show && main_ && main_->playerView()) main_->playerView()->CoverPicture(openAt_ >= 0);
    screenChanged.Emit();
    if (held && show) FitIfPending();
    if (held) ReleaseHeldOsd(show);
}

void App::OpenSettings(const std::string& category, const std::string& section) {
    ShowSettingsWindow(category, {}, section);
}

void App::BeginQuit() {
    // The close hides the window first; the final FlushStores skips a hidden one.
    SaveWindowPlacement();
    // The separate windows close with the app and open again next time.
    CloseDetachedWindows();
    VideoGrid::Get().Close();
    Cast::Get().Quit();
    quitting_ = true;
    desktop::SyncScreenRate();
    if (saveCancel_) *saveCancel_ = true;
    StopHangWatch();  // a window that is being closed answers nothing
    LoudnessScan::Get().Stop();
    ipc_.Stop();
    webRemote_.Stop();
    player_.Detach();
}

void App::SyncWebRemote() {
    const bool want = config_.GetBool("network.webRemote") && !ui::Host::Automation() && !quitting_ && main_;
    if (!want) {
        webRemote_.Stop();
        return;
    }
    const int port = std::clamp(config_.GetInt("network.webRemotePort"), 1024, 65535);
    if (webRemote_.Running() && webRemote_.Port() == port) return;
    auto postUi = [this](std::function<std::string()> fn, const std::string& fallback) -> std::string {
        if (quitting_ || !main_) return fallback;
        struct SyncCall {
            HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            std::string reply;
            ~SyncCall() {
                if (done) CloseHandle(done);
            }
        };
        auto call = std::make_shared<SyncCall>();
        if (!call->done) return fallback;
        main_->Post([this, fn = std::move(fn), call, fallback] {
            call->reply = quitting_ ? fallback : fn();
            SetEvent(call->done);
        });
        for (int i = 0; i < 30; ++i) {
            if (quitting_) return fallback;
            if (WaitForSingleObject(call->done, 50) == WAIT_OBJECT_0) return call->reply;
        }
        return fallback;
    };
    webRemote_.Start(
        port, [this, postUi] { return postUi([this] { return WebRemoteStateJson(); }, "{}"); },
        [this, postUi](const net::IpcRequest& req) {
            return postUi([this, req] { return HandleIpcRequest(req); }, net::FormatIpcReply(false, {}, "closing"));
        });
}

std::string App::WebRemoteStateJson() {
    const PlayerState& s = player_.State();
    json::Value d = json::Value::MakeObject();
    d.Set("loaded", s.fileLoaded);
    d.Set("paused", s.paused);
    d.Set("position", s.position);
    d.Set("duration", s.duration);
    d.Set("volume", s.volume);
    d.Set("muted", s.mute);
    d.Set("title", json::ToUtf8(s.title.empty() ? FileNameOf(s.path) : s.title));
    json::Value audioTracks = json::Value::MakeArray();
    json::Value subTracks = json::Value::MakeArray();
    for (const Track& t : s.tracks) {
        if (t.type != L"audio" && t.type != L"sub") continue;
        json::Value row = json::Value::MakeObject();
        row.Set("id", t.id);
        row.Set("label", json::ToUtf8(t.Label()));
        row.Set("selected", t.selected);
        if (t.type == L"audio")
            audioTracks.Push(std::move(row));
        else
            subTracks.Push(std::move(row));
    }
    d.Set("audioTracks", std::move(audioTracks));
    d.Set("subTracks", std::move(subTracks));
    return json::Serialize(d, false);
}

void App::SyncIpcServer() {
    const bool want = config_.GetBool("extensions.ipcServer") && !ui::Host::Automation() && !quitting_ && main_;
    if (!want) {
        ipc_.Stop();
        return;
    }
    if (ipc_.Running()) return;
    ipc_.Start([this](const net::IpcRequest& req) -> std::string {
        if (quitting_ || !main_) return net::FormatIpcReply(false, {}, "closing");
        struct SyncCall {
            HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            std::string reply;
            ~SyncCall() {
                if (done) CloseHandle(done);
            }
        };
        auto call = std::make_shared<SyncCall>();
        if (!call->done) return net::FormatIpcReply(false, {}, "internal");
        main_->Post([this, req, call] {
            call->reply = quitting_ ? net::FormatIpcReply(false, {}, "closing") : HandleIpcRequest(req);
            SetEvent(call->done);
        });
        for (int i = 0; i < 30; ++i) {
            if (quitting_) return net::FormatIpcReply(false, {}, "closing");
            if (WaitForSingleObject(call->done, 50) == WAIT_OBJECT_0) return call->reply;
        }
        return net::FormatIpcReply(false, {}, "timeout");
    });
}

std::string App::HandleIpcRequest(const net::IpcRequest& req) {
    if (quitting_) return net::FormatIpcReply(false, {}, "closing");
    if (req.cmd == "status") {
        const PlayerState& s = player_.State();
        json::Value d = json::Value::MakeObject();
        d.Set("loaded", s.fileLoaded);
        d.Set("paused", s.paused);
        d.Set("position", s.position);
        d.Set("duration", s.duration);
        d.Set("volume", s.volume);
        d.Set("muted", s.mute);
        d.Set("title", json::ToUtf8(s.title.empty() ? FileNameOf(s.path) : s.title));
        d.Set("path", json::ToUtf8(s.path));
        return net::FormatIpcReply(true, d);
    }
    if (req.cmd == "toggle") {
        if (!ContinueAfterStop()) player_.TogglePause();
        return net::FormatIpcReply(true);
    }
    if (req.cmd == "play") {
        if (!ContinueAfterStop()) player_.SetPause(false);
        return net::FormatIpcReply(true);
    }
    if (req.cmd == "pause") {
        player_.SetPause(true);
        return net::FormatIpcReply(true);
    }
    if (req.cmd == "stop") {
        StopPlayback();
        return net::FormatIpcReply(true);
    }
    if (req.cmd == "next") {
        return net::FormatIpcReply(Next());
    }
    if (req.cmd == "prev") {
        Previous();
        return net::FormatIpcReply(true);
    }
    if (req.cmd == "mute") {
        if (req.hasFlag)
            player_.SetMute(req.flag);
        else
            player_.ToggleMute();
        return net::FormatIpcReply(true);
    }
    if (req.cmd == "volume" && req.hasNum) {
        player_.SetVolume(std::clamp(req.num, 0.0, 200.0));
        return net::FormatIpcReply(true);
    }
    if (req.cmd == "seek" && req.hasNum) {
        if (req.relative)
            player_.SeekRelative(req.num);
        else
            player_.SeekAbsolute(std::max(0.0, req.num), true);
        return net::FormatIpcReply(true);
    }
    if (req.cmd == "open" && !req.path.empty()) {
        Open({req.path});
        return net::FormatIpcReply(true);
    }
    if ((req.cmd == "aid" || req.cmd == "sid") && req.hasNum) {
        const long long id = std::llround(req.num);
        player_.SetProperty(req.cmd.c_str(), id <= 0 ? std::string("no") : std::to_string(id));
        OnTrackChoice(req.cmd.c_str());
        return net::FormatIpcReply(true);
    }
    return net::FormatIpcReply(false, {}, "unknown command");
}

void App::EndSession() {
    if (!main_) return;
    Updater::Get().SessionEnding();
    // The usual close (hide, mpv shut down on another thread), unless it already runs.
    if (!quitting_) SendMessageW(main_->Hwnd(), WM_CLOSE, 0, 0);
    FlushStores();
    if (engineReady_) Live().FlushFileSettings();
    Trace("close: session end, stores saved");
    // mpv writes watch-later on the shutdown thread. Its video window is a child of ours, so this
    // thread keeps answering sent messages meanwhile; posted ones wait.
    const ULONGLONG until = GetTickCount64() + 3000;
    while (!player_.Stopped() && GetTickCount64() < until)
        if (MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_SENDMESSAGE) == WAIT_OBJECT_0) {
            MSG m;
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        }
    Trace(player_.Stopped() ? "close: session end, player stopped" : "close: session end, player still stopping");
}

void App::Quit() {
    if (main_) main_->Close();
}

void App::OnCopyData(const std::wstring& payload) {
    if (quitting_) return;
    std::vector<std::wstring> files;
    size_t start = 0;
    while (start < payload.size()) {
        size_t end = payload.find(L'\n', start);
        if (end == std::wstring::npos) end = payload.size();
        if (end > start) files.push_back(payload.substr(start, end - start));
        start = end + 1;
    }
    // Explorer's "Add to the Moonbow queue". With nothing playing yet the files open as below.
    const bool enqueue = TakeOpenOptions(&files);
    if (files.empty()) return;
    if ((enqueue || config_.GetBool("library.enqueue")) && player_.State().fileLoaded) {
        Enqueue(files);
        return;
    }
    // Explorer starts one Moonbow per file when several are opened together, and each hands its
    // file over moments after the others: together they are one queue, as if opened at once.
    const double now = ui::AnimFloat::Now();
    const bool together = now - forwardedAt_ < 1000 && !forwarded_.empty();
    forwardedAt_ = now;
    if (!together) {
        forwarded_ = files;
        Open(files);
        return;
    }
    forwarded_.insert(forwarded_.end(), files.begin(), files.end());
    // The first one plays already: the queue grows around it instead of opening it again.
    const QueueItem* current = queue_.CurrentItem();
    const bool plain = std::all_of(forwarded_.begin(), forwarded_.end(), [](const std::wstring& p) {
        return !IsUrl(p) && !IsPlaylistFile(p) && (library::IsMediaPath(p) || library::IsAnimationPath(p)) &&
               GetFileAttributesW(library::LongPath(p).c_str()) != INVALID_FILE_ATTRIBUTES;
    });
    if (engineReady_ && plain && current && current->path == forwarded_[0]) {
        std::vector<QueueItem> items;
        for (const auto& p : forwarded_) items.push_back(ItemFor(p));
        queue_.Set(std::move(items), 0);
        return;
    }
    Open(forwarded_);
}

// "90", "1:30" or "1:02:03" in seconds; -1 for anything else.
static double ParseClock(const std::wstring& s) {
    double total = 0;
    for (const wchar_t* p = s.c_str();;) {
        wchar_t* end = nullptr;
        const double part = wcstod(p, &end);
        if (end == p || !(part >= 0 && part < 1e6)) return -1;
        total = total * 60 + part;
        if (!*end) return total;
        if (*end != L':') return -1;
        p = end + 1;
    }
}

bool App::TakeOpenOptions(std::vector<std::wstring>* files) {
    bool enqueue = false, full = false, close = false;
    double start = -1;
    std::erase_if(*files, [&](const std::wstring& a) {
        if (a.empty()) return true;
        if (a[0] != L'-') return false;
        if (a == L"--enqueue") enqueue = true;
        if (a == L"--fullscreen") full = true;
        if (a == L"--play-and-exit") close = true;
        for (const wchar_t* name : {L"--start=", L"--start-time="})
            if (a.rfind(name, 0) == 0) start = ParseClock(a.substr(wcslen(name)));
        return true;
    });
    if (!enqueue && !files->empty()) {  // they are about the files that open now
        openFullscreen_ = full;
        closeAtEnd_ = close;
        player_.startNextAt = start;
    }
    return enqueue;
}

void App::OnMainDestroyed() {
    PostQuitMessage(0);
}

// --- automation commands ---------------------------------------------------------------------

namespace {

// First visible widget under `w` (depth first) that matches; hidden subtrees are skipped.
Widget* FindVisible(Widget* w, const std::function<bool(Widget*)>& match) {
    if (!w || !w->visible) return nullptr;
    if (match(w)) return w;
    for (auto& c : w->Children())
        if (Widget* hit = FindVisible(c.get(), match)) return hit;
    return nullptr;
}

bool TypeContains(const Widget* w, const char* part) {
    return strstr(typeid(*w).name(), part) != nullptr;
}

std::string IconOf(Widget* w) {
    if (auto* b = dynamic_cast<IconButton*>(w)) return b->icon;
    if (auto* v = dynamic_cast<IconView*>(w)) return v->icon;
    if (auto* b = dynamic_cast<Button*>(w)) return b->icon;
    return {};
}

bool HasIcon(Widget* w, const char* icon) {
    return dynamic_cast<IconButton*>(w) && IconOf(w) == icon;
}

// "#id", "icon=<name>", "type=<part of the C++ type name>" or "tip=<tooltip>".
std::function<bool(Widget*)> Selector(const std::string& s) {
    if (s.size() > 1 && s[0] == '#') return [id = s.substr(1)](Widget* w) { return w->id == id; };
    if (s.rfind("icon=", 0) == 0) return [icon = s.substr(5)](Widget* w) { return IconOf(w) == icon; };
    if (s.rfind("type=", 0) == 0) return [part = s.substr(5)](Widget* w) { return TypeContains(w, part.c_str()); };
    if (s.rfind("tip=", 0) == 0) return [tip = Utf8ToWide(s.substr(4))](Widget* w) { return w->tooltip == tip; };
    return nullptr;
}

Widget* FindInHost(Host* host, const std::function<bool(Widget*)>& match) {
    // Topmost popup first: that is what a click would reach.
    for (size_t i = host->PopupCount(); i-- > 0;)
        if (Widget* hit = FindVisible(host->PopupAt(i), match)) return hit;
    return FindVisible(host->Root(), match);
}

bool ParseSection(const std::string& name, Section* out) {
    static const std::pair<const char*, Section> kSections[] = {
        {"home", Section::Home},           {"videos", Section::Videos},     {"music", Section::Music},
        {"network", Section::Network},     {"playlists", Section::Playlists}, {"recent", Section::Recent},
        {"torrents", Section::Torrents},
    };
    for (const auto& [n, s] : kSections)
        if (name == n) {
            *out = s;
            return true;
        }
    return false;
}

bool ParsePanel(const std::string& name, PanelKind* out) {
    static const std::pair<const char*, PanelKind> kPanels[] = {
        {"tracks", PanelKind::Tracks},     {"audio", PanelKind::Tracks},       {"subtitles", PanelKind::Subtitles},
        {"settings", PanelKind::Settings}, {"queue", PanelKind::Queue},        {"chapters", PanelKind::Chapters},
        {"bookmarks", PanelKind::Bookmarks}, {"speed", PanelKind::Speed},       {"video", PanelKind::Video},
        {"playback", PanelKind::Settings},
    };
    for (const auto& [n, k] : kPanels)
        if (name == n) {
            *out = k;
            return true;
        }
    return false;
}

}  // namespace

bool App::AutomationCommand(const std::wstring& command, std::string* reply) {
    std::string& r = *reply;
    MainWindow* w = main_.get();
    if (!w || !Host::Automation()) {
        r = "automation off";
        return false;
    }
    const std::string text = WideToUtf8(command);
    const size_t sp = text.find(' ');
    const std::string verb = text.substr(0, sp);
    std::string arg = sp == std::string::npos ? std::string() : text.substr(sp + 1);
    while (!arg.empty() && (arg.back() == ' ' || arg.back() == '\r' || arg.back() == '\n')) arg.pop_back();
    while (!arg.empty() && arg.front() == ' ') arg.erase(arg.begin());
    const std::wstring warg = Utf8ToWide(arg);

    if (verb == "action") {
        for (const ActionInfo& info : AllActions()) {
            if (arg != info.id || info.action == Action::None) continue;
            if (!Enabled(info.action)) {
                r = "disabled: " + arg;
                return false;
            }
            app::Run(info.action);
            r = "ran " + arg;
            return true;
        }
        r = "unknown action: " + arg;
        return false;
    }

    if (verb == "nav") {
        const size_t s2 = arg.find(' ');
        const std::string where = arg.substr(0, s2);
        const std::wstring path = s2 == std::string::npos ? std::wstring() : Utf8ToWide(arg.substr(s2 + 1));
        if (where == "settings") {
            const std::string page = WideToUtf8(path);
            if (!page.empty() && !settings::FindCategory(page)) {
                r = "unknown settings page: " + page;
                return false;
            }
            OpenSettings(page);
            r = "settings " + (page.empty() ? std::string("(last page)") : page);
            return true;
        }
        if (where == "player" || where == "library") {
            ShowPlayer(where == "player");
            r = where;
            return true;
        }
        if (where == "back" || where == "forward") {
            if (where == "back" ? !CanGoBack() : !CanGoForward()) {
                r = "no " + where + " history";
                return false;
            }
            ShowPlayer(false);
            where == "back" ? GoBack() : GoForward();
            r = where;
            return true;
        }
        Section section;
        if (!ParseSection(where, &section)) {
            r = "unknown route: " + where;
            return false;
        }
        ShowPlayer(false);
        Navigate(Route{section, path});
        r = "route " + arg;
        return true;
    }

    if (verb == "sim") {
        // sim audio-lost <form factor> | sim resume: what a test cannot cause by itself
        if (arg.rfind("audio-lost", 0) == 0) {
            SimulateAudioDeviceLoss(atoi(arg.c_str() + 10));
            r = "simulated";
            return true;
        }
        if (arg.rfind("audio-gone ", 0) == 0) {  // an endpoint went away: <endpoint id> <form factor> <default 0|1>
            std::istringstream in(arg.substr(11));
            std::string id;
            int form = audiodevice::Unknown, isDefault = 0;
            in >> id >> form >> isDefault;
            SimulateAudioDeviceGone(Utf8ToWide(id), form, isDefault != 0);
            r = "simulated";
            return true;
        }
        if (arg.rfind("audio-device ", 0) == 0) {  // what the player panel does: mpv's device, the setting stays
            player_.SetProperty("audio-device", arg.substr(13));
            r = "simulated";
            return true;
        }
        if (arg == "resume" && main_) {
            SendMessageW(main_->Hwnd(), WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
            r = "simulated";
            return true;
        }
        if (arg == "gpu-lost" && main_) {  // the next frame's Present fails as a removed device would
            gfx::Gpu::Get().SimulateLossForTests();
            main_->RequestRender();
            r = "simulated";
            return true;
        }
        if (arg == "display" && main_) {  // a screen came, went or changed its mode
            SendMessageW(main_->Hwnd(), WM_DISPLAYCHANGE, 32, MAKELPARAM(1920, 1080));
            r = "simulated";
            return true;
        }
        r = "usage: sim audio-lost <form factor> | sim audio-gone <id> <form factor> <default 0|1> | sim audio-device <mpv name> | "
            "sim resume | sim gpu-lost | sim display";
        return false;
    }

    if (verb == "grid") {
        // grid: the pictures and how they stand | grid choose <cell> | grid open: the next files open as a grid
        VideoGrid& grid = VideoGrid::Get();
        if (arg.rfind("choose ", 0) == 0) grid.Choose(atoi(arg.c_str() + 7));
        if (arg == "open") grid.OpenNext();
        r = grid.DebugText();
        return true;
    }

    if (verb == "hang") {
        // hang <ms>: the window's thread stops for that long (the hang watch's test)
        Sleep(static_cast<DWORD>(std::clamp(atoi(arg.c_str()), 0, 120000)));
        r = "back";
        return true;
    }

    if (verb == "tags") {  // tags <path>[|<path>…]: the Edit Tags dialog for these songs
        std::vector<std::wstring> paths;
        for (size_t at = 0; at <= warg.size();) {
            const size_t bar = std::min(warg.find(L'|', at), warg.size());
            paths.push_back(warg.substr(at, bar - at));
            at = bar + 1;
        }
        ShowTagDialog(std::move(paths));
        r = "tags " + arg;
        return true;
    }

    if (verb == "cast") {  // cast [<part of a device's name>|off|seek <seconds>]: what is found and how it goes
        Cast& c = Cast::Get();
        static bool looking = false;
        if (!std::exchange(looking, true)) c.Look(true);
        if (arg == "off") c.Stop();
        if (arg.rfind("seek ", 0) == 0) player_.SeekAbsolute(atof(arg.c_str() + 5), true);
        for (const cast::Device& d : c.Devices()) {
            r += WideToUtf8(d.name) + " (" + WideToUtf8(d.model) + ")\n";
            if (!arg.empty() && d.name.find(warg) != std::wstring::npos) {
                c.Start(d);
                break;
            }
        }
        const PlayerState& s = player_.State();
        r += "on=" + WideToUtf8(c.DeviceName()) + "\nstate=" + WideToUtf8(c.StateText()) + "\nposition=" + std::to_string(s.position) +
             "\npaused=" + (s.paused ? "1" : "0") + "\nvolume=" + std::to_string(s.volume) + "\neof=" + (s.eof ? "1" : "0") +
             "\nbuffering=" + (s.buffering ? "1" : "0") + "\npath=" + WideToUtf8(s.path);
        return true;
    }

    if (verb == "clip") {
        // clip <from> <to> <path>: write that part of the playing file now, without the dialog; the
        // extension of the path picks the format (.mkv the packets as they are, .mp4, .mp3, .flac, .gif)
        double from = 0, to = 0;
        int used = 0;
        if (sscanf_s(arg.c_str(), "%lf %lf %n", &from, &to, &used) < 2 || used <= 0 || !player_.FileSettled()) {
            r = "usage: clip <from> <to> <path> (with a file loaded)";
            return false;
        }
        const std::wstring out = Utf8ToWide(arg.substr(static_cast<size_t>(used)));
        const bool ok = video::ExportAbClip(player_.Api(), player_.LoadedPath(), from, to, out, ClipSourceOf(player_.State()));
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        GetFileAttributesExW(out.c_str(), GetFileExInfoStandard, &fad);
        r = ok ? "clip " + std::to_string(fad.nFileSizeLow) + " bytes" : "clip export failed";
        return ok;
    }

    if (verb == "colorist") {
        // colorist view <none|falsecolor|zebra|clip|luma|red|green|blue> | guides on|off | picker on|off
        // | sample <fx> <fy> [radius]: the newest frame's R'G'B' (0..255) at 0..1 of the frame (picker on)
        // | state: the view, the guides, the picker and the newest analysis
        const size_t sp2 = arg.find(' ');
        const std::string what = arg.substr(0, sp2), rest = sp2 == std::string::npos ? "" : arg.substr(sp2 + 1);
        Colorist& c = Colorist::Get();
        if (what == "view") {
            const ColoristView views[] = {ColoristView::None, ColoristView::FalseColor, ColoristView::Zebra, ColoristView::Clip,
                                          ColoristView::Luma, ColoristView::Red,        ColoristView::Green, ColoristView::Blue};
            const char* names[] = {"none", "falsecolor", "zebra", "clip", "luma", "red", "green", "blue"};
            for (size_t i = 0; i < std::size(views); ++i)
                if (rest == names[i]) {
                    c.SetView(views[i]);
                    r = "view " + rest + (c.View() == views[i] ? "" : " (refused: tools off)");
                    return c.View() == views[i];
                }
            r = "unknown view: " + rest;
            return false;
        }
        if (what == "guides" || what == "picker") {
            const bool on = rest == "on";
            what == "guides" ? c.SetGuides(on) : c.SetPicker(on);
            r = what + (on ? " on" : " off");
            return (what == "guides" ? c.Guides() : c.Picker()) == on;
        }
        if (what == "sample") {
            double fx = 0, fy = 0;
            int radius = 0;
            if (sscanf_s(rest.c_str(), "%lf %lf %d", &fx, &fy, &radius) < 2) {
                r = "usage: colorist sample <fx> <fy> [radius]";
                return false;
            }
            scopes::Rgb rgb;
            if (!VideoFeed::Get().Sample(fx, fy, radius, &rgb)) {
                r = "no frame (turn the picker on and wait for a frame)";
                return false;
            }
            char t[96];
            snprintf(t, sizeof t, "rgb=%.2f,%.2f,%.2f", rgb.r * 255, rgb.g * 255, rgb.b * 255);
            r = t;
            return true;
        }
        if (what == "state") {
            const auto res = VideoFeed::Get().Latest();
            char t[600];
            snprintf(t, sizeof t,
                     "enabled=%d view=%s guides=%d picker=%d frames=%llu grab=%.1f analyze=%.1f rate=%.1f size=%dx%d "
                     "ymin=%.4f yavg=%.4f ymax=%.4f r=%.4f g=%.4f b=%.4f cb=%.4f cr=%.4f clip=%.4f crush=%.4f wave=%dx%d parade=%dx%d "
                     "vector=%d cie=%d deep=%d step=%d",
                     c.Enabled() ? 1 : 0, settings::ColoristView().empty() ? "none" : settings::ColoristView().c_str(),
                     c.Guides() ? 1 : 0, c.Picker() ? 1 : 0, static_cast<unsigned long long>(VideoFeed::Get().Frames()),
                     VideoFeed::Get().GrabMs(), VideoFeed::Get().AnalyzeMs(), VideoFeed::Get().Rate(), res ? res->frameW : 0,
                     res ? res->frameH : 0, res ? res->stats.yMin : 0, res ? res->stats.yAvg : 0, res ? res->stats.yMax : 0,
                     res ? res->stats.avgR : 0, res ? res->stats.avgG : 0, res ? res->stats.avgB : 0,
                     res ? res->stats.avgCb : 0, res ? res->stats.avgCr : 0, res ? res->stats.clipped : 0,
                     res ? res->stats.crushed : 0, res ? res->waveform.w : 0, res ? res->waveform.h : 0,
                     res ? res->parade.w : 0, res ? res->parade.h : 0, res ? res->vector.w : 0, res ? res->cie.w : 0,
                     res && res->deep ? 1 : 0, res ? res->stepX : 0);
            r = t;
            return true;
        }
        r = "unknown colorist command: " + arg;
        return false;
    }

    if (verb == "window") {
        // window open <id> | window close <id> | window list (app/player/DetachedWindows.h)
        const size_t sp2 = arg.find(' ');
        const std::string what = arg.substr(0, sp2), id = sp2 == std::string::npos ? "" : arg.substr(sp2 + 1);
        if (what == "list") {
            r = PanelWindowsState();
            return true;
        }
        if ((what == "open" || what == "close") && SetPanelWindow(id, what == "open")) {
            r = "window " + what + " " + id;
            return true;
        }
        r = "unknown or unavailable window: " + arg;
        return false;
    }

    if (verb == "panel") {
        if (arg == "close") {
            ClosePlayerPanels();
            r = "panels closed";
            return true;
        }
        PanelKind kind;
        if (!ParsePanel(arg, &kind)) {
            r = "unknown panel: " + arg;
            return false;
        }
        if (!playerShown_) ShowPlayer(true);
        // The second toggle covers the "this click just closed it" guard (Panels.cpp).
        if (!PlayerPanelOpen(kind)) TogglePlayerPanel(kind, {});
        if (!PlayerPanelOpen(kind)) TogglePlayerPanel(kind, {});
        if (!PlayerPanelOpen(kind)) {
            r = "panel did not open: " + arg;
            return false;
        }
        r = "panel " + arg;
        return true;
    }

    if (verb == "drop" && main_ && main_->onDropFiles) {  // as if dropped on the window
        main_->onDropFiles({warg});
        r = "drop " + arg;
        return true;
    }

    if (verb == "series") {  // the library's series words without the dialog: list | clear <path> | set {json}
        std::wstring out;
        const bool ok = RunSeriesTestCommand(warg, &out);
        r = ok ? WideToUtf8(out) : "usage: series list | series clear <path> | series set {\"path\":...,\"file\":true,\"show\":...,\"season\":2}";
        return ok;
    }

    if (verb == "open" || verb == "queue") {
        if (warg.empty() || (!IsUrl(warg) && !torrent::IsTorrentInput(warg) &&
                             GetFileAttributesW(library::LongPath(warg).c_str()) == INVALID_FILE_ATTRIBUTES)) {
            r = "not found: " + arg;
            return false;
        }
        if (verb == "open") {
            Open({warg});
        } else {
            queue_.Add({ItemFor(warg)});
        }
        r = verb + " " + arg;
        return true;
    }

    if (verb == "openlive") {  // a radio station, as the Radio pages start one: opened again when its stream is cut
        if (!IsUrl(warg)) {
            r = "not a URL: " + arg;
            return false;
        }
        QueueItem station = ItemFor(warg);
        station.live = true;
        PlayQueueItems({station}, 0, Tr(L"Radio"), false);
        r = "openlive " + arg;
        return true;
    }

    if (verb == "set") {
        const size_t s2 = arg.find(' ');
        const std::string key = arg.substr(0, s2);
        const std::string value = s2 == std::string::npos ? std::string() : arg.substr(s2 + 1);
        if (!settings::FindItem(key)) {
            r = "unknown setting: " + key;
            return false;
        }
        // JSON first (true, 42, "text"); anything that doesn't parse or fit is tried as a string.
        bool ok = false;
        if (auto parsed = json::Parse(value)) ok = config_.Set(key, *parsed);
        if (!ok) ok = config_.Set(key, json::Value(value));
        r = ok ? "set " + key : "rejected value for " + key + ": " + value;
        return ok;
    }

    if (verb == "menu") {
        Widget* target = nullptr;
        bool context = false;  // open with onContextMenu instead of a click
        if (arg == "close") {
            w->CloseAllPopups();
            r = "menus closed";
            return true;
        } else if (arg == "app") {
            target = FindVisible(w->titleBar(), [](Widget* x) { return TypeContains(x, "AppMenuButton"); });
        } else if (arg == "more" || arg == "sort") {
            target = FindVisible(w->library(), [&](Widget* x) { return HasIcon(x, arg.c_str()); });
        } else if (arg == "add") {
            target = FindVisible(w->sidebar(), [](Widget* x) { return TypeContains(x, "AddItem"); });
        } else if (arg == "player") {
            target = FindVisible(w->Root(), [](Widget* x) { return TypeContains(x, "VideoArea") && x->onContextMenu; });
            context = true;
        } else if (arg == "pip") {
            if (!w->PictureInPicture()) {
                r = "not in picture in picture";
                return false;
            }
            const Size c = w->ClientSize();
            ShowPipContextMenu(w, {c.w / 2, c.h / 2});
            r = "menu pip";
            return true;
        } else {
            r = "unknown menu: " + arg;
            return false;
        }
        if (!target || !target->IsEnabled()) {
            r = "menu not available here: " + arg;
            return false;
        }
        w->CloseAllPopups();
        if (context) {
            MouseEvent e{target->rect.Cx(), target->rect.Cy(), MouseButton::Right, {}};
            target->onContextMenu(e);
        } else {
            target->OnClick();
        }
        r = w->HasPopup() ? "menu " + arg : "menu did not open: " + arg;
        return w->HasPopup();
    }

    if (verb == "click") {
        auto match = Selector(arg);
        if (!match) {
            r = "bad selector (#id, icon=, type=, tip=): " + arg;
            return false;
        }
        Widget* target = FindInHost(w, match);
        while (target && !target->interactive) target = target->Parent();
        if (!target || !target->IsEnabled()) {
            r = "no enabled interactive widget for " + arg;
            return false;
        }
        // The name first: a click that closes its own dialog destroys the widget.
        r = std::string("clicked ") + typeid(*target).name();
        target->OnClick();
        return true;
    }

    if (verb == "wait-idle") {
        std::string busy;
        for (Host* h : Host::All())
            if (h->Hwnd() && IsWindowVisible(h->Hwnd()) && !h->Idle()) busy += h->IsMainWindow() ? " main-window" : " window";
        if (!engineReady_ || !pendingOpen_.empty()) busy += " player-starting";
        if (folderWalks_ > 0) busy += " folder-walk";
        const PlayerState& s = player_.State();
        if (engineReady_ && !s.idle && !s.fileLoaded) busy += " file-loading";
        if (library_.Scanning()) busy += " library-scan";
        if (const size_t n = thumbnails_.PendingCount()) busy += " thumbnails=" + std::to_string(n);
        r = busy.empty() ? "idle" : "busy:" + busy;
        return busy.empty();
    }

    if (verb == "dump") {
        if (arg == "all") {
            for (Host* h : Host::All())
                if (h->Hwnd() && IsWindowVisible(h->Hwnd())) r += WideToUtf8(h->WriteTreeDump()) + "\n";
        } else {
            r = WideToUtf8(w->WriteTreeDump());
        }
        return true;
    }

    if (verb == "state") {
        static const char* const kSectionNames[] = {"home",      "videos", "music",   "network",
                                                    "playlists", "recent", "torrents"};
        static_assert(std::size(kSectionNames) == static_cast<size_t>(Section::Torrents) + 1);
        const Route& rt = route();
        const PlayerState& s = player_.State();
        r = std::string("route=") + kSectionNames[static_cast<int>(rt.section)] +
            (rt.path.empty() ? "" : " " + WideToUtf8(rt.path)) + "\nplayer=" + (playerShown_ ? "1" : "0") +
            "\nfile=" + (s.fileLoaded ? "1" : "0") + "\npaused=" + (s.paused ? "1" : "0") +
            "\nqueue=" + std::to_string(queue_.Items().size()) + "\ncurrent=" + std::to_string(queue_.Current()) +
            "\nfullscreen=" + (w->IsFullscreen() ? "1" : "0") + "\npip=" + (w->PictureInPicture() ? "1" : "0") +
            "\npopups=" + std::to_string(w->PopupCount()) + "\n";
        return true;
    }

    if (verb == "seek-state") {
        const auto& s = player_.State();
        r = "target=" + std::to_string(s.seekTarget) + " position=" + std::to_string(s.position);
        return true;
    }

    if (verb == "prop") {
        // Read-only: tests check mpv's own view (hwdec-current, vf, frame-drop-count...).
        if (!engineReady_ || arg.empty()) {
            r = engineReady_ ? "usage: prop <mpv property>" : "player not ready";
            return false;
        }
        r = arg + "=" + player_.GetPropertyString(arg.c_str());
        return true;
    }

    if (verb == "color") {
        // The colour plan: the screen, the file, the route and the mpv options set from it.
        r = ScreenColor::Get().DebugText();
        for (const auto& row : ScreenColor::Get().Describe().file) r += "file." + WideToUtf8(row.label) + "=" + WideToUtf8(row.value) + "\n";
        for (const auto& row : ScreenColor::Get().Describe().screen) r += "screen." + WideToUtf8(row.label) + "=" + WideToUtf8(row.value) + "\n";
        for (const auto& row : ScreenColor::Get().Describe().picture) r += "picture." + WideToUtf8(row.label) + "=" + WideToUtf8(row.value) + "\n";
        r += "result=" + WideToUtf8(ScreenColor::Get().Describe().result) + "\n";
        return true;
    }

    r = "unknown command: " + verb;
    return false;
}

}  // namespace app
