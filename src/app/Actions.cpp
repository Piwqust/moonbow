#include "app/Actions.h"

#include "app/Torrents.h"

#include "Util.h"
#include "app/App.h"
#include "app/Desktop.h"
#include "app/Dialogs.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/library/LibraryCommon.h"
#include "app/settings/SettingsUi.h"
#include "app/Shell.h"
#include "app/player/Colorist.h"
#include "app/player/GradeView.h"
#include "app/player/PanelTabs.h"
#include "app/player/ControlBar.h"
#include "app/player/DetachedWindows.h"
#include "app/player/Episodes.h"
#include "app/player/LiveState.h"
#include "app/player/PlayerOverlays.h"
#include "app/player/PlayerView.h"
#include "app/player/VideoGrid.h"
#include "audio/LoopbackSupport.h"
#include "core/SettingsSchema.h"

#include <cmath>
#include <cwctype>
#include <map>

namespace app {

using namespace ui;

namespace {

using Keys = std::vector<std::pair<UINT, Mods>>;
constexpr Mods kNone{};
constexpr Mods kCtrl{true, false, false};
constexpr Mods kShift{false, true, false};
constexpr Mods kAlt{false, false, true};
constexpr Mods kCtrlShift{true, true, false};

const std::vector<ActionInfo>& Table() {
    static const std::vector<ActionInfo> table = {
        {Action::None, "none", L"", L"", {}},
        {Action::PlayPause, "playback.play_pause", L"Play / Pause", L"Playback", {{VK_SPACE, kNone}, {VK_MEDIA_PLAY_PAUSE, kNone}}},
        {Action::Stop, "playback.stop", L"Stop", L"Playback", {{'S', kNone}, {VK_MEDIA_STOP, kNone}}},
        {Action::Previous, "playback.previous", L"Previous item", L"Playback", {{'P', kNone}, {VK_PRIOR, kNone}, {VK_MEDIA_PREV_TRACK, kNone}}},
        {Action::Next, "playback.next", L"Next item", L"Playback", {{'N', kNone}, {VK_NEXT, kNone}, {VK_MEDIA_NEXT_TRACK, kNone}}},
        {Action::SeekForward, "playback.seek_forward", L"Seek forward 10 s", L"Playback", {{VK_RIGHT, kNone}}},
        {Action::SeekBackward, "playback.seek_backward", L"Seek backward 10 s", L"Playback", {{VK_LEFT, kNone}}},
        {Action::SeekForwardLong, "playback.seek_forward_long", L"Seek forward 1 min", L"Playback", {{VK_RIGHT, kCtrl}}},
        {Action::SeekBackwardLong, "playback.seek_backward_long", L"Seek backward 1 min", L"Playback", {{VK_LEFT, kCtrl}}},
        {Action::SeekForwardShort, "playback.seek_forward_short", L"Seek forward 3 s", L"Playback", {{VK_RIGHT, kShift}}},
        {Action::SeekBackwardShort, "playback.seek_backward_short", L"Seek backward 3 s", L"Playback", {{VK_LEFT, kShift}}},
        {Action::FrameStep, "playback.frame_step", L"Next frame", L"Playback", {{VK_OEM_PERIOD, kNone}}},
        {Action::FrameBackStep, "playback.frame_back", L"Previous frame", L"Playback", {{VK_OEM_COMMA, kNone}}},
        {Action::SpeedUp, "playback.speed_up", L"Faster", L"Playback", {{VK_OEM_6, kNone}, {VK_OEM_PLUS, kCtrl}}},
        {Action::SpeedDown, "playback.speed_down", L"Slower", L"Playback", {{VK_OEM_4, kNone}, {VK_OEM_MINUS, kCtrl}}},
        {Action::SpeedReset, "playback.speed_reset", L"Normal speed", L"Playback", {{VK_BACK, kNone}, {'0', kCtrl}}},
        {Action::NextChapter, "playback.next_chapter", L"Next chapter", L"Playback", {{VK_NEXT, kShift}}},
        {Action::PreviousChapter, "playback.prev_chapter", L"Previous chapter", L"Playback", {{VK_PRIOR, kShift}}},
        {Action::Replay, "playback.replay", L"Replay from start", L"Playback", {{VK_HOME, kNone}}},
        {Action::ToggleRepeat, "playback.repeat", L"Repeat", L"Playback", {{'L', kNone}}},
        {Action::ToggleShuffle, "playback.shuffle", L"Shuffle", L"Playback", {{'H', kNone}}},
        {Action::ABLoop, "playback.ab_loop", L"A-B loop", L"Playback", {{'L', kShift}}},
        {Action::GoToTime, "playback.go_to_time", L"Go to time", L"Playback", {{'G', kCtrl}}},
        {Action::PlayOnTv, "playback.play_on_tv", L"Play on TV", L"Playback", {}},
        {Action::ShowTime, "playback.show_time", L"Show the time", L"Playback", {{'T', kNone}}},
        // The keyboard's volume keys are Windows' (its flyout), unless audio.volumeKeys (ActionForKey).
        {Action::VolumeUp, "audio.volume_up", L"Volume up", L"Audio", {{VK_UP, kNone}}},
        {Action::VolumeDown, "audio.volume_down", L"Volume down", L"Audio", {{VK_DOWN, kNone}}},
        {Action::Mute, "audio.mute", L"Mute", L"Audio", {{'M', kNone}}},
        {Action::CycleAudio, "audio.cycle", L"Next audio track", L"Audio", {{'A', kNone}, {'B', kNone}}},
        {Action::AudioDelayUp, "audio.delay_up", L"Audio delay +50 ms", L"Audio", {{'K', kNone}}},
        {Action::AudioDelayDown, "audio.delay_down", L"Audio delay −50 ms", L"Audio", {{'J', kNone}}},
        {Action::CycleSubtitles, "subtitles.cycle", L"Next subtitle track", L"Subtitles", {{'V', kNone}}},
        {Action::ToggleSubtitles, "subtitles.toggle", L"Show / hide subtitles", L"Subtitles", {{'V', kShift}}},
        {Action::SubtitleDelayUp, "subtitles.delay_up", L"Subtitle delay +50 ms", L"Subtitles", {{'H', kShift}}},
        {Action::SubtitleDelayDown, "subtitles.delay_down", L"Subtitle delay −50 ms", L"Subtitles", {{'G', kShift}}},
        {Action::SubtitleBigger, "subtitles.bigger", L"Bigger subtitles", L"Subtitles", {{VK_OEM_PLUS, kAlt}}},
        {Action::SubtitleSmaller, "subtitles.smaller", L"Smaller subtitles", L"Subtitles", {{VK_OEM_MINUS, kAlt}}},
        {Action::SubtitlePrevLine, "subtitles.prev_line", L"Previous subtitle line", L"Subtitles", {{VK_OEM_COMMA, kShift}}},
        {Action::SubtitleNextLine, "subtitles.next_line", L"Next subtitle line", L"Subtitles", {{VK_OEM_PERIOD, kShift}}},
        {Action::SubtitleReplayLine, "subtitles.replay_line", L"Replay subtitle line", L"Subtitles", {{'R', kNone}}},
        {Action::SubtitleSyncNext, "subtitles.sync_next", L"The next line is heard now", L"Subtitles", {{VK_NEXT, kAlt}}},
        {Action::SubtitleSyncPrev, "subtitles.sync_prev", L"The previous line is heard now", L"Subtitles", {{VK_PRIOR, kAlt}}},
        {Action::SubtitleHigher, "subtitles.higher", L"Subtitles higher", L"Subtitles", {{VK_UP, kAlt}}},
        {Action::SubtitleLower, "subtitles.lower", L"Subtitles lower", L"Subtitles", {{VK_DOWN, kAlt}}},
        {Action::Fullscreen, "video.fullscreen", L"Fullscreen", L"Video", {{'F', kNone}, {VK_RETURN, kAlt}, {VK_F11, kNone}}},
        {Action::ExitFullscreen, "video.exit_fullscreen", L"Exit fullscreen", L"Video", {{VK_ESCAPE, kNone}}},
        {Action::HideUI, "video.hide_ui", L"Hide UI", L"Video", {{VK_OEM_5, kCtrl}}},
        {Action::PictureInPicture, "video.pip", L"Picture in Picture", L"Video", {{'P', kCtrlShift}}},
        {Action::Grid, "video.grid", L"Show the queue as a grid", L"Video", {{'G', kNone}}},
        {Action::Snapshot, "video.snapshot", L"Snapshot", L"Video", {{'S', kCtrlShift}}},
        {Action::CopyFrame, "video.copy_frame", L"Copy the frame", L"Video", {{'C', kCtrl}}},
        {Action::Record, "video.record", L"Record", L"Video", {{'R', kCtrlShift}}},
        {Action::ZoomIn, "video.zoom_in", L"Zoom in", L"Video", {{'Z', kNone}}},
        {Action::ZoomOut, "video.zoom_out", L"Zoom out", L"Video", {{'Z', kShift}}},
        {Action::ZoomReset, "video.zoom_reset", L"Reset zoom", L"Video", {{'Z', kAlt}}},
        {Action::CycleAspect, "video.aspect", L"Next aspect ratio", L"Video", {{'X', kNone}}},
        {Action::Rotate, "video.rotate", L"Rotate 90°", L"Video", {{'R', kCtrl}}},
        {Action::Deinterlace, "video.deinterlace", L"Deinterlace", L"Video", {{'D', kNone}}},
        {Action::ToggleStats, "video.statistics", L"Statistics", L"Video", {{'I', kCtrlShift}}},
        {Action::ToggleColorReport, "video.color_report", L"Color report", L"Video", {{'H', kCtrlShift}}},
        {Action::OpenFile, "media.open_file", L"Open file", L"Media", {{'O', kCtrl}}},
        {Action::OpenFolder, "media.open_folder", L"Open folder", L"Media", {{'O', kCtrlShift}}},
        {Action::OpenGrid, "media.open_grid", L"Open files in a grid…", L"Media", {}},
        {Action::OpenNetwork, "media.open_network", L"Open network stream", L"Media", {{'N', kCtrl}}},
        {Action::PasteLink, "media.paste_link", L"Open the link in the clipboard", L"Media", {{'V', kCtrl}}},
        {Action::OpenCamera, "media.open_camera", L"Open a camera", L"Media", {}},
        {Action::OpenSubtitles, "media.open_subtitles", L"Add subtitle file", L"Media", {{'L', kCtrlShift}}},
        {Action::SaveAs, "media.save_as", L"Save as MP4, MP3 or GIF…", L"Media", {{'S', kCtrl}}},
        {Action::DeleteFile, "media.delete_file", L"Move the file to the Recycle Bin", L"Media", {{VK_DELETE, kShift}}},
        {Action::CloseMedia, "media.close", L"Close media", L"Media", {{'W', kCtrl}}},
        {Action::GoHome, "media.home", L"Library", L"Media", {{VK_HOME, kAlt}}},
        {Action::ToggleSidebar, "media.sidebar", L"Toggle sidebar", L"Media", {{'B', kCtrl}}},
        {Action::TogglePlaylist, "media.playlist", L"Queue", L"Media", {{'L', kCtrl}}},
        {Action::Search, "media.search", L"Search", L"Media", {{'F', kCtrl}}},
        {Action::Back, "media.back", L"Back", L"Media", {{VK_LEFT, kAlt}, {VK_BROWSER_BACK, kNone}}},
        {Action::Forward, "media.forward", L"Forward", L"Media", {{VK_RIGHT, kAlt}, {VK_BROWSER_FORWARD, kNone}}},
        {Action::AddBookmark, "media.bookmark", L"Add bookmark", L"Media", {{'D', kCtrl}}},
        {Action::ToggleFavorite, "media.favorite", L"Favorite", L"Media", {{'F', kCtrlShift}}},
        {Action::ShowInfo, "media.info", L"Media information", L"Media", {{'I', kCtrl}}},
        {Action::ShowInExplorer, "media.show_in_explorer", L"Show in File Explorer", L"Media", {}},
        {Action::Settings, "app.settings", L"Settings", L"App", {{'P', kCtrl}, {VK_OEM_COMMA, kCtrl}}},
        {Action::KeyboardShortcuts, "app.shortcuts", L"Keyboard shortcuts", L"App", {{VK_F1, kNone}, {VK_OEM_2, kCtrl}}},
        {Action::CommandPalette, "app.commands", L"All commands", L"App", {{'K', kCtrl}}},
        {Action::CustomizePlayer, "app.customize", L"Customize player", L"App", {}},
        {Action::AudioMeters, "app.audio_meters", L"Audio meters", L"App", {{'M', kCtrlShift}}},
        {Action::HidePlayer, "app.hide", L"Pause and hide Moonbow", L"App", {{VK_ESCAPE, kShift}}},
        {Action::ColoristScopes, "colorist.scopes", L"Video scopes", L"Colorist", {{'W', kCtrlShift}}},
        {Action::ColoristViewOff, "colorist.view_off", L"Picture as it is", L"Colorist", {{'X', kCtrlShift}}},
        {Action::ColoristFalseColor, "colorist.false_color", L"False colour", L"Colorist", {{'E', kCtrlShift}}},
        {Action::ColoristZebras, "colorist.zebras", L"Zebras", L"Colorist", {{'Z', kCtrlShift}}},
        {Action::ColoristClipping, "colorist.clipping", L"Clipping", L"Colorist", {{'C', kCtrlShift}}},
        {Action::ColoristGuides, "colorist.guides", L"Frame guides", L"Colorist", {{'G', kCtrlShift}}},
        {Action::ColoristPicker, "colorist.picker", L"Colour picker", L"Colorist", {{'K', kCtrlShift}}},
        {Action::ColoristGrade, "colorist.grade", L"Color grading", L"Colorist", {{'A', kCtrlShift}}},
        {Action::ColoristGradeBypass, "colorist.grade_bypass", L"Apply the grade", L"Colorist", {{'D', kShift}}},
        {Action::ColoristCompare, "colorist.compare", L"Before / after", L"Colorist", {{'D', kCtrlShift}}},
        {Action::ColoristGradeUndo, "colorist.grade_undo", L"Undo in the grade", L"Colorist", {{'Z', kCtrl}}},
        {Action::ColoristGradeRedo, "colorist.grade_redo", L"Redo in the grade", L"Colorist", {{'Y', kCtrl}}},
        {Action::Quit, "app.quit", L"Quit", L"App", {{'Q', kCtrl}}},
        {Action::JumpTo0, "playback.jump_0", L"Jump to 0%", L"Jump to position", {}},
        {Action::JumpTo10, "playback.jump_10", L"Jump to 10%", L"Jump to position", {}},
        {Action::JumpTo20, "playback.jump_20", L"Jump to 20%", L"Jump to position", {}},
        {Action::JumpTo30, "playback.jump_30", L"Jump to 30%", L"Jump to position", {}},
        {Action::JumpTo40, "playback.jump_40", L"Jump to 40%", L"Jump to position", {}},
        {Action::JumpTo50, "playback.jump_50", L"Jump to 50%", L"Jump to position", {}},
        {Action::JumpTo60, "playback.jump_60", L"Jump to 60%", L"Jump to position", {}},
        {Action::JumpTo70, "playback.jump_70", L"Jump to 70%", L"Jump to position", {}},
        {Action::JumpTo80, "playback.jump_80", L"Jump to 80%", L"Jump to position", {}},
        {Action::JumpTo90, "playback.jump_90", L"Jump to 90%", L"Jump to position", {}},
        {Action::SeekForwardXL, "playback.seek_forward_xl", L"Seek forward 5 min", L"Playback", {{VK_RIGHT, kCtrlShift}}},
        {Action::SeekBackwardXL, "playback.seek_backward_xl", L"Seek backward 5 min", L"Playback", {{VK_LEFT, kCtrlShift}}},
    };
    return table;
}

std::map<Action, Keys>& Overrides() {
    static std::map<Action, Keys> overrides;
    return overrides;
}

bool SameMods(const Mods& a, const Mods& b) {
    return a.ctrl == b.ctrl && a.shift == b.shift && a.alt == b.alt;
}

MainWindow* Win() {
    return TheApp().main();
}

constexpr UINT kToastMs = 3000;  // time to read it (WCAG 2.2.1); ShowToast keeps no toast shorter

const PlayerState& PS() {
    return TheApp().player().State();
}

// The last toast and the file it was about, so a file change can replace it (a seek or volume
// toast must not hang over the next file).
double g_toastAt = -1e9;
uint64_t g_toastSerial = 0;

// A file's messages while its player waits for the first frame (App::PlayerPending): the library
// is still on screen, and the switch to the player would close them at once. They show with it.
std::wstring g_heldText;
const char* g_heldIcon = "";

void Toast(const std::wstring& text, const char* icon = "") {
    if (!Win() || !TheApp().config().GetBool("interface.osdMessages")) return;
    if (TheApp().PlayerPending()) {
        g_heldText = text;
        g_heldIcon = icon;
        return;
    }
    ShowToast(Win(), text, icon, kToastMs);
    g_toastAt = ui::AnimFloat::Now();
    g_toastSerial = PS().loadSerial;
}

// A saved snapshot or recording: the toast stays longer and offers "Open folder" (`show` is the
// file to select in Explorer, or the folder to open).
void SavedToast(const std::wstring& text, const char* icon, const std::wstring& show, bool selectFile) {
    if (!Win() || !TheApp().config().GetBool("interface.osdMessages")) return;
    ShowToast(Win(), text, icon, 4000, Tr(L"Open folder"), [show, selectFile] {
        if (selectFile)
            lib::ShowInExplorer(show);
        else
            ui::Host::ShellOpen(nullptr, L"open", show.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    });
    g_toastAt = ui::AnimFloat::Now();
    g_toastSerial = PS().loadSerial;
}

// Creates `dir` with its parents and checks that a file can be written there. mpv creates neither
// the screenshot folder nor the recording's and reports failures only in its log, so the toast
// said "saved" for files that never appeared.
bool PrepareOutputFolder(const std::wstring& dir) {
    if (dir.empty()) return false;
    const int made = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (made != ERROR_SUCCESS && made != ERROR_ALREADY_EXISTS && made != ERROR_FILE_EXISTS) return false;
    const DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return false;
    const std::wstring probe = dir + L"\\.moonbow-write-test";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

// `category`: the Settings page with the folder setting, one click away.
void CantSaveToast(const std::wstring& dir, const char* category) {
    if (!Win()) return;
    const std::string page = category;
    ShowToast(Win(), Fmt(Tr(L"Can't save to {0}"), {dir}), "info", 5000, Tr(L"Settings"),
              [page] { TheApp().OpenSettings(page); });
}

// Messages about things mpv reports back a moment later.
enum class PendingOsd { None, Audio, Subtitles, Chapter };
PendingOsd g_pendingOsd = PendingOsd::None;
double g_pendingUntil = 0;

void ExpectOsd(PendingOsd kind) {
    g_pendingOsd = kind;
    g_pendingUntil = ui::AnimFloat::Now() + 1500;
}

// A track for the OSD: its title and language name ("Русский" rather than "rus").
std::wstring SelectedTrackText(const wchar_t* type) {
    for (const Track& t : PS().tracks) {
        if (!t.selected || t.type != type) continue;
        if (t.lang.empty()) return t.Name();
        const std::wstring lang = LanguageName(t.lang);
        if (t.TitleFromFileName() || t.title.empty()) {
            if (t.TitleFromFileName()) return FileNameOf(t.file) + L" (" + lang + L")";
            return lang;
        }
        // "Русский 660 Hz" already says it.
        if (library::SearchFold(t.title).find(library::SearchFold(lang)) != std::wstring::npos) return t.title;
        return t.title + L" (" + lang + L")";
    }
    return Tr(L"off");
}

// "Audio 2/2: Russian", "Subtitles: off": which of the file's tracks plays now.
std::wstring TrackToastText(const wchar_t* type) {
    long long count = 0, at = 0;
    for (const Track& t : PS().tracks)
        if (t.type == type) {
            ++count;
            if (t.selected && !at) at = count;
        }
    const bool audio = std::wcscmp(type, L"audio") == 0;
    if (!at) return Fmt(Tr(audio ? L"Audio: {0}" : L"Subtitles: {0}"), {SelectedTrackText(type)});
    return Fmt(Tr(audio ? L"Audio {0}/{1}: {2}" : L"Subtitles {0}/{1}: {2}"),
               {std::to_wstring(at), std::to_wstring(count), SelectedTrackText(type)});
}

std::wstring Clock(double t) {
    return FormatTime(t, PS().duration >= 3600);
}

double Skip(const char* key, double fallback) {
    const double v = TheApp().config().GetDouble(key);
    return v >= 1 ? v : fallback;
}

}  // namespace

void SeekBy(double seconds) {
    const PlayerState& s = PS();
    if (!s.fileLoaded) return;
    TheApp().player().SeekRelative(seconds);
    // Quick repeats (wheel notches, held keys) land before mpv reports the first seek: count on
    // from the previous target, so the message shows where playback goes.
    static double lastTarget = 0, lastAt = -1e9;
    static uint64_t lastSerial = 0;
    const double now = ui::AnimFloat::Now();
    const double from = now - lastAt < 400 && lastSerial == s.loadSerial ? lastTarget : s.position;
    const double target = std::clamp(from + seconds, 0.0, s.duration > 0 ? s.duration : from + seconds);
    lastTarget = target, lastAt = now, lastSerial = s.loadSerial;
    if (s.duration > 0)
        Toast(Clock(target) + L" / " + Clock(s.duration), seconds >= 0 ? "forward-10-sec" : "backward-10-sec");
}

std::wstring LanguageName(const std::wstring& code) {
    // ISO 639-2 (B and T) and 639-1 codes of the languages releases usually carry.
    static const struct {
        const wchar_t* codes;  // space-separated
        const wchar_t* name;   // English, translated with Tr()
    } kLanguages[] = {
        {L"eng en", L"English"},      {L"rus ru", L"Russian"},        {L"ukr uk", L"Ukrainian"},
        {L"bel be", L"Belarusian"},   {L"kaz kk", L"Kazakh"},         {L"jpn ja", L"Japanese"},
        {L"chi zho zh", L"Chinese"},  {L"kor ko", L"Korean"},         {L"ger deu de", L"German"},
        {L"fre fra fr", L"French"},   {L"spa es", L"Spanish"},        {L"ita it", L"Italian"},
        {L"por pt", L"Portuguese"},   {L"pol pl", L"Polish"},         {L"cze ces cs", L"Czech"},
        {L"dut nld nl", L"Dutch"},    {L"swe sv", L"Swedish"},        {L"fin fi", L"Finnish"},
        {L"nor nob nno no nb", L"Norwegian"}, {L"dan da", L"Danish"}, {L"hun hu", L"Hungarian"},
        {L"gre ell el", L"Greek"},    {L"tur tr", L"Turkish"},        {L"ara ar", L"Arabic"},
        {L"heb he", L"Hebrew"},       {L"hin hi", L"Hindi"},          {L"tha th", L"Thai"},
        {L"vie vi", L"Vietnamese"},   {L"ind id", L"Indonesian"},     {L"rum ron ro", L"Romanian"},
        {L"bul bg", L"Bulgarian"},    {L"srp sr", L"Serbian"},        {L"hrv hr", L"Croatian"},
    };
    std::wstring key = code.substr(0, code.find_first_of(L"-_"));
    for (wchar_t& c : key) c = static_cast<wchar_t>(std::towlower(c));
    if (key.empty()) return code;
    for (const auto& l : kLanguages) {
        const std::wstring codes = std::wstring(L" ") + l.codes + L" ";
        if (codes.find(L" " + key + L" ") != std::wstring::npos) return Tr(l.name);
        // A track titled with the English name ("English") reads in the interface language too.
        if (_wcsicmp(key.c_str(), l.name) == 0) return Tr(l.name);
    }
    return code;
}

namespace {

void ChangeSpeed(double delta, bool reset = false) {
    const double steps[] = {0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0, 4.0};
    double cur = PS().speed, next = 1.0;
    if (!reset) {
        next = cur;
        if (delta > 0) {
            for (double s : steps)
                if (s > cur + 0.01) { next = s; break; }
        } else {
            for (auto it = std::rbegin(steps); it != std::rend(steps); ++it)
                if (*it < cur - 0.01) { next = *it; break; }
        }
    }
    TheApp().player().SetSpeed(next);
    wchar_t buf[48];
    swprintf_s(buf, L"%s %g×", Tr(L"Speed"), next);
    for (wchar_t* c = buf; *c; ++c)  // decimal comma in Russian, as everywhere else
        if (*c == L'.' && CurrentLanguage() == Language::Russian) *c = L',';
    Toast(buf, "speed");
}

}  // namespace

void ZoomVideo(double delta, double x, double y) {
    if (!PS().hasVideo) return;
    const double scale = Live().ZoomPictureAt(delta, x, y);
    Toast(Fmt(Tr(L"Zoom {0}%"), static_cast<long long>(std::lround(scale * 100))), "zoom");
}

const std::vector<ActionInfo>& AllActions() {
    return Table();
}

const ActionInfo& Info(Action a) {
    static const auto index = [] {
        std::map<Action, size_t> m;
        for (size_t i = 0; i < Table().size(); ++i) m[Table()[i].action] = i;
        return m;
    }();
    auto it = index.find(a);
    return Table()[it != index.end() ? it->second : 0];
}

const Keys& Bindings(Action a) {
    auto it = Overrides().find(a);
    return it != Overrides().end() ? it->second : Info(a).keys;
}

void SetBindings(Action a, Keys keys) {
    if (keys.empty())
        Overrides().erase(a);
    else
        Overrides()[a] = std::move(keys);
}

std::wstring KeyText(UINT vk, const Mods& mods, bool localized) {
    if (vk == 0) return {};  // "unassigned" marker set by Settings > Controls
    std::wstring s;
    if (mods.ctrl) s += L"Ctrl + ";
    if (mods.alt) s += L"Alt + ";
    if (mods.shift) s += L"Shift + ";
    // Names Windows translates; keycap labels (Esc, Home, PgUp, Del...) stay as printed.
    auto tr = [localized](const wchar_t* english) { return localized ? Tr(english) : english; };
    switch (vk) {
        case VK_SPACE: return s + tr(L"Space");
        case VK_LEFT: return s + L"←";
        case VK_RIGHT: return s + L"→";
        case VK_UP: return s + L"↑";
        case VK_DOWN: return s + L"↓";
        case VK_PRIOR: return s + L"PgUp";
        case VK_NEXT: return s + L"PgDn";
        case VK_HOME: return s + L"Home";
        case VK_END: return s + L"End";
        case VK_RETURN: return s + L"Enter";
        case VK_ESCAPE: return s + L"Esc";
        case VK_BACK: return s + L"Backspace";
        case VK_TAB: return s + L"Tab";
        case VK_DELETE: return s + L"Del";
        case VK_OEM_PERIOD: return s + L".";
        case VK_OEM_COMMA: return s + L",";
        case VK_OEM_4: return s + L"[";
        case VK_OEM_6: return s + L"]";
        case VK_OEM_5: return s + L"\\";
        case VK_OEM_2: return s + L"/";
        case VK_OEM_PLUS: return s + L"+";
        case VK_OEM_MINUS: return s + L"−";
        case VK_MEDIA_PLAY_PAUSE: return s + tr(L"Media Play");
        case VK_MEDIA_STOP: return s + tr(L"Media Stop");
        case VK_MEDIA_NEXT_TRACK: return s + tr(L"Media Next");
        case VK_MEDIA_PREV_TRACK: return s + tr(L"Media Prev");
        case VK_VOLUME_UP: return s + tr(L"Volume Up");
        case VK_VOLUME_DOWN: return s + tr(L"Volume Down");
        case VK_VOLUME_MUTE: return s + tr(L"Volume Mute");
        case VK_BROWSER_BACK: return s + tr(L"Browser Back");
        case VK_BROWSER_FORWARD: return s + tr(L"Browser Forward");
        default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F24) return s + L"F" + std::to_wstring(vk - VK_F1 + 1);
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return s + static_cast<wchar_t>(vk);
    wchar_t name[64] = {};
    const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    if (GetKeyNameTextW(static_cast<LONG>(scan << 16), name, 64) > 0) return s + name;
    return s + L"?";
}

std::wstring ShortcutText(Action a) {
    for (const auto& [vk, mods] : Bindings(a))
        if (vk != 0) return KeyText(vk, mods);
    return L"";
}

std::wstring WithKey(const std::wstring& tip, Action a) {
    const std::wstring key = a == Action::None ? L"" : ShortcutText(a);
    return key.empty() ? tip : tip + L" (" + key + L")";
}

Action ActionForKey(const KeyEvent& e) {
    for (const ActionInfo& info : Table())
        for (const auto& [vk, mods] : Bindings(info.action))
            if (vk == e.key && SameMods(mods, e.mods)) return info.action;
    if (TheApp().config().GetBool("audio.volumeKeys")) {
        if (e.key == VK_VOLUME_UP) return Action::VolumeUp;
        if (e.key == VK_VOLUME_DOWN) return Action::VolumeDown;
        if (e.key == VK_VOLUME_MUTE) return Action::Mute;
    }
    return Action::None;
}

namespace {

std::optional<double> ParseTimecodeJump(std::wstring_view raw, double pos, double duration) {
    while (!raw.empty() && std::iswspace(raw.front())) raw.remove_prefix(1);
    while (!raw.empty() && std::iswspace(raw.back())) raw.remove_suffix(1);
    if (raw.empty() || !(duration > 0)) return std::nullopt;

    auto parseClock = [](std::wstring_view s, double* out) -> bool {
        if (s.empty()) return false;
        double parts[3] = {};
        int count = 0;
        size_t i = 0;
        while (i < s.size() && count < 3) {
            size_t start = i;
            bool dot = false;
            while (i < s.size() && (std::iswdigit(s[i]) || (!dot && s[i] == L'.'))) {
                if (s[i] == L'.') dot = true;
                ++i;
            }
            if (i == start) return false;
            wchar_t* end = nullptr;
            const std::wstring tok(s.substr(start, i - start));
            const double v = std::wcstod(tok.c_str(), &end);
            if (!end || *end != L'\0' || !std::isfinite(v) || v < 0) return false;
            parts[count++] = v;
            if (i == s.size()) break;
            if (s[i] != L':') return false;
            ++i;
            if (i == s.size()) return false;
        }
        if (i != s.size() || count < 2) return false;
        if (count == 2) {
            if (parts[1] >= 60.0) return false;
            *out = parts[0] * 60.0 + parts[1];
        } else {
            if (parts[1] >= 60.0 || parts[2] >= 60.0) return false;
            *out = parts[0] * 3600.0 + parts[1] * 60.0 + parts[2];
        }
        return true;
    };

    // Percentage: e.g. "45%" or "12.5%"
    if (raw.back() == L'%') {
        std::wstring_view body = raw.substr(0, raw.size() - 1);
        if (body.empty()) return std::nullopt;
        for (wchar_t c : body)
            if (!std::iswdigit(c) && c != L'.' && c != L',') return std::nullopt;
        std::wstring num(body);
        for (wchar_t& c : num)
            if (c == L',') c = L'.';
        wchar_t* end = nullptr;
        const double pct = std::wcstod(num.c_str(), &end);
        if (!end || *end != L'\0' || !std::isfinite(pct) || pct < 0.0 || pct > 100.0) return std::nullopt;
        return std::clamp(duration * pct / 100.0, 0.0, duration);
    }

    // Relative jump: +15m, -30s, +1h10m, +1:30
    if (raw.front() == L'+' || raw.front() == L'-' || raw.front() == L'−') {
        const double sign = (raw.front() == L'-' || raw.front() == L'−') ? -1.0 : 1.0;
        std::wstring_view rest = raw.substr(1);
        while (!rest.empty() && std::iswspace(rest.front())) rest.remove_prefix(1);
        double clockSec = 0;
        if (parseClock(rest, &clockSec)) return std::clamp(pos + sign * clockSec, 0.0, duration);

        double total = 0;
        bool anyUnit = false;
        size_t i = 0;
        while (i < rest.size()) {
            size_t start = i;
            bool dot = false;
            while (i < rest.size() && (std::iswdigit(rest[i]) || (!dot && (rest[i] == L'.' || rest[i] == L',')))) {
                if (rest[i] == L'.' || rest[i] == L',') dot = true;
                ++i;
            }
            if (i == start || i >= rest.size()) return std::nullopt;
            std::wstring num(rest.substr(start, i - start));
            for (wchar_t& c : num)
                if (c == L',') c = L'.';
            wchar_t* end = nullptr;
            const double val = std::wcstod(num.c_str(), &end);
            if (!end || *end != L'\0' || !std::isfinite(val) || val < 0) return std::nullopt;
            const wchar_t u = static_cast<wchar_t>(std::towlower(rest[i++]));
            if (u == L'h' || u == L'ч') total += val * 3600.0;
            else if (u == L'm' || u == L'м') total += val * 60.0;
            else if (u == L's' || u == L'с') total += val;
            else return std::nullopt;
            anyUnit = true;
        }
        if (!anyUnit) return std::nullopt;
        return std::clamp(pos + sign * total, 0.0, duration);
    }

    // Absolute clock: MM:SS or H:MM:SS
    double absSec = 0;
    if (parseClock(raw, &absSec)) return std::clamp(absSec, 0.0, duration);
    return std::nullopt;
}

}  // namespace

void ShowCommandPalette(bool time) {
    MainWindow* w = TheApp().main();
    if (!w) return;
    const PlayerState& s = PS();
    // The commands by group, in the order of the shortcut list; typing finds them inside.
    static const std::pair<const wchar_t*, const char*> kGroups[] = {
        {L"Playback", "playback"}, {L"Audio", "audio-tracks"}, {L"Subtitles", "subtitles"},
        {L"Video", "video"},       {L"Colorist", "colorist"},  {L"Media", "open"},
        {L"App", "preferences"}};
    std::vector<MenuItem> items;
    for (const auto& [group, icon] : kGroups) {
        MenuItem g{Tr(group), L"", icon};
        for (const ActionInfo& info : AllActions()) {
            const Action a = info.action;
            if (std::wcscmp(info.group, group) != 0 || a == Action::CommandPalette || a == Action::ExitFullscreen ||
                !Enabled(a))
                continue;
            MenuItem m{Tr(info.label), ShortcutText(a)};
            m.action = [a] { Run(a); };
            g.submenu.push_back(std::move(m));
        }
        if (!g.submenu.empty()) items.push_back(std::move(g));
    }
    if (s.fileLoaded) {
        const bool hours = s.duration >= 3600;
        if (!s.chapters.empty()) {
            MenuItem chGroup{Tr(L"Chapters"), L"", "chapters"};
            for (size_t k = 0; k < s.chapters.size(); ++k) {
                const Chapter& ch = s.chapters[k];
                std::wstring title =
                    ch.title.empty() ? Fmt(Tr(L"Chapter {0}"), {std::to_wstring(k + 1)}) : ch.title;
                MenuItem m{std::move(title), FormatTime(ch.time, hours)};
                m.checked = static_cast<long long>(k) == s.chapter;
                m.action = [t = ch.time] {
                    if (!PS().fileLoaded) return;
                    TheApp().player().SeekAbsolute(t, true);
                    Toast(Clock(t) + L" / " + Clock(PS().duration), t < PS().position ? "backward-10-sec" : "forward-10-sec");
                };
                chGroup.submenu.push_back(std::move(m));
            }
            items.push_back(std::move(chGroup));
        }
        MenuItem audioGroup{Tr(L"Audio tracks"), L"", "audio-tracks"};
        for (const Track& t : s.tracks) {
            if (t.type != L"audio") continue;
            MenuItem m{t.Label(), t.selected ? std::wstring(Tr(L"On")) : L""};
            m.checked = t.selected;
            m.action = [id = t.id] {
                TheApp().player().SetProperty("aid", std::to_string(id));
                OnTrackChoice("aid");
            };
            audioGroup.submenu.push_back(std::move(m));
        }
        if (!audioGroup.submenu.empty()) items.push_back(std::move(audioGroup));

        MenuItem subGroup{Tr(L"Subtitle tracks"), L"", "subtitles"};
        bool anySub = false;
        for (const Track& t : s.tracks)
            if (t.type == L"sub" && t.selected) anySub = true;
        {
            MenuItem off{Tr(L"Off"), L""};
            off.checked = !anySub;
            off.action = [] {
                TheApp().player().SetProperty("sid", std::string("no"));
                OnTrackChoice("sid");
            };
            subGroup.submenu.push_back(std::move(off));
        }
        for (const Track& t : s.tracks) {
            if (t.type != L"sub") continue;
            MenuItem m{t.Label(), L""};
            m.checked = t.selected;
            m.action = [id = t.id] {
                TheApp().player().SetProperty("sid", std::to_string(id));
                OnTrackChoice("sid");
            };
            subGroup.submenu.push_back(std::move(m));
        }
        if (subGroup.submenu.size() > 1) items.push_back(std::move(subGroup));

        const QueueItem* qItem = TheApp().queue().CurrentItem();
        const std::wstring curPath = qItem ? qItem->path : s.path;
        if (!curPath.empty()) {
            const auto marks = TheApp().bookmarks().For(curPath);
            if (!marks.empty()) {
                MenuItem bmGroup{Tr(L"Bookmarks"), L"", "bookmarks"};
                for (size_t k = 0; k < marks.size(); ++k) {
                    const library::Bookmark& bm = marks[k];
                    std::wstring name =
                        bm.name.empty() ? Fmt(Tr(L"Bookmark {0}"), {std::to_wstring(k + 1)}) : bm.name;
                    MenuItem m{std::move(name), FormatTime(bm.time, true)};
                    m.action = [t = bm.time] {
                        if (!PS().fileLoaded) return;
                        TheApp().player().SeekAbsolute(t, true);
                        Toast(Clock(t) + L" / " + Clock(PS().duration), t < PS().position ? "backward-10-sec" : "forward-10-sec");
                    };
                    bmGroup.submenu.push_back(std::move(m));
                }
                items.push_back(std::move(bmGroup));
            }
        }
    }
    const settings::Lang lang = sui::Lang();
    {
        MenuItem toggles{Tr(L"Quick toggles"), L"", "settings"};
        Config& cfg = TheApp().config();
        static const char* kQuickKeys[] = {
            "audio.nightMode", "audio.dialogueBoost", "audio.loudnessAutoGain", "audio.normalize", "audio.eq",
            "video.smoothMotion", "subtitles.enabled", "interface.alwaysOnTop",
            "colorist.gradeOn", "video.colorReport", "general.developerMode",
        };
        for (const char* key : kQuickKeys) {
            const settings::Item* item = settings::FindItem(key);
            if (!item || !cfg.Shown(*item)) continue;
            const std::wstring label = item->Label(lang);
            const bool cur = cfg.GetBool(key);
            MenuItem m{label, Tr(cur ? L"On" : L"Off")};
            m.checked = cur;
            m.action = [keyStr = std::string(key), label] {
                const bool next = !TheApp().config().GetBool(keyStr);
                TheApp().config().SetBool(keyStr, next);
                Toast(label + L": " + Tr(next ? L"On" : L"Off"), "settings");
            };
            toggles.submenu.push_back(std::move(m));
        }
        if (!toggles.submenu.empty()) items.push_back(std::move(toggles));
        {
            const std::wstring loaded = TheApp().player().LoadedPath();
            const bool canScan = PS().fileLoaded && !loaded.empty() && loaded.find(L"://") == std::wstring::npos;
            MenuItem scan{Tr(L"Scan loudness (EBU R128)"), L"", "waveform_twotone"};
            scan.enabled = canScan;
            scan.action = [] { TheApp().ScanCurrentLoudness(); };
            items.push_back(std::move(scan));
        }
        {
            const bool local = Enabled(Action::SaveAs);
            MenuItem sheet{Tr(L"Export contact sheet (4×4 PNG)…"), L"", "grid"};
            sheet.enabled = local && PS().hasVideo && PS().duration > 1.0;
            sheet.action = [] { TheApp().ExportContactSheet(); };
            items.push_back(std::move(sheet));
        }
        {
            MenuItem remote{Tr(L"Mobile remote (QR & PIN)…"), L"", "streaming"};
            remote.action = [] { ShowWebRemoteDialog(); };
            items.push_back(std::move(remote));
        }
    }
    // Any part of the player in a window of its own (app/player/DetachedWindows.h).
    MenuItem windows{Tr(L"Separate windows"), L"", "window"};
    windows.submenu = PanelWindowItems();
    std::erase_if(windows.submenu, [](const MenuItem& m) { return m.separator; });
    items.push_back(std::move(windows));
    // Every row of the Settings window; one opens the window on a search for its name.
    MenuItem all{Tr(L"Settings"), L"", "settings"};
    for (const settings::Category& cat : settings::Categories()) {
        MenuItem c{cat.Label(lang)};
        for (const settings::Section& sec : cat.sections)
            for (const settings::Item& it : sec.items) {
                if (!TheApp().config().Shown(it) || it.Label(lang).empty()) continue;
                MenuItem m{it.Label(lang)};
                const std::string id = cat.id;
                const std::wstring q = it.Label(lang);
                m.action = [id, q] { ShowSettingsWindow(id, q); };
                c.submenu.push_back(std::move(m));
            }
        if (!c.submenu.empty()) all.submenu.push_back(std::move(c));
    }
    items.push_back(MenuItem::Separator());
    items.push_back(std::move(all));

    auto timeJump = [](const std::wstring& query) -> std::optional<MenuItem> {
        const PlayerState& st = PS();
        if (!st.fileLoaded || !st.seekable || !(st.duration > 0)) return std::nullopt;
        const std::optional<double> target = ParseTimecodeJump(query, st.position, st.duration);
        if (!target) return std::nullopt;
        const double t = *target;
        MenuItem m{Fmt(Tr(L"Jump to {0}"), {Clock(t)}), Clock(st.duration), "forward-10-sec"};
        m.action = [t] {
            if (!PS().fileLoaded || !PS().seekable) return;
            const bool back = t < PS().position;
            TheApp().player().SeekAbsolute(t, true);
            Toast(Clock(t) + L" / " + Clock(PS().duration), back ? "backward-10-sec" : "forward-10-sec");
        };
        return m;
    };

    // Only a time: the list is the places to pick without typing, the start and the chapters.
    if (time) {
        MenuItem start{Tr(L"Replay from start"), Clock(0), "replay"};
        start.action = [] { Run(Action::Replay); };
        std::vector<MenuItem> places{std::move(start)};
        for (MenuItem& group : items)
            if (group.label == Tr(L"Chapters"))
                for (MenuItem& chapter : group.submenu) places.push_back(std::move(chapter));
        items = std::move(places);
    }
    constexpr float kW = 560;
    const Size client = w->ClientSize();
    ShowSearchMenu(w, {std::max(8.0f, (client.w - kW) / 2), 64, std::min(kW, client.w - 16), 0}, std::move(items),
                   Tr(time ? L"1:23:45, +90s, −5m or 45%" : L"Find a command or setting"), std::min(kW, client.w - 16), 460,
                   std::move(timeJump));
}

bool Has(Action a) {
    switch (a) {
        case Action::GoHome:
        case Action::ToggleSidebar:
        case Action::Search:
        case Action::Back:
        case Action::Forward: return HasLibrary();
        case Action::ToggleFavorite: return Has(parts::Playlists);
        case Action::PlayOnTv: return Has(parts::Tv);
        case Action::AudioMeters: return Has(parts::Meters);
        default: return std::wcscmp(Info(a).group, L"Colorist") != 0 || Has(parts::Colorist);
    }
}

bool Enabled(Action a) {
    if (!Has(a)) return false;
    const PlayerState& s = PS();
    switch (a) {
        case Action::Snapshot:
        case Action::CopyFrame: return s.fileLoaded && s.hasVideo;
        case Action::SaveAs: {
            const std::wstring& loaded = TheApp().player().LoadedPath();
            return s.fileLoaded && !loaded.empty() && !lib::IsUrl(loaded);
        }
        case Action::DeleteFile: {
            // Not a disc: its entry is one small file of many.
            const QueueItem* item = TheApp().queue().CurrentItem();
            return TheApp().PlayerShown() && item && !lib::IsUrl(item->path) &&
                   (library::IsMediaPath(item->path) || library::IsAnimationPath(item->path));
        }
        case Action::PlayPause:
        case Action::Stop:
        case Action::Record:
        case Action::SeekForward:
        case Action::SeekBackward:
        case Action::SeekForwardXL:
        case Action::SeekBackwardXL:
        case Action::CloseMedia:
        case Action::AddBookmark:
        case Action::ShowInfo:
        case Action::ShowTime:
        case Action::SubtitleHigher:
        case Action::SubtitleLower:
        case Action::SubtitleSyncNext:
        case Action::SubtitleSyncPrev:
        case Action::OpenSubtitles: return s.fileLoaded;
        case Action::ShowInExplorer: {
            const QueueItem* item = TheApp().queue().CurrentItem();
            return item && !lib::IsUrl(item->path);
        }
        case Action::Previous: return TheApp().queue().PrevIndex() >= 0 || s.fileLoaded;
        case Action::Next: {
            NextEpisodeCard* card = NextEpisodeCard::Instance();
            return TheApp().queue().NextIndex(true) >= 0 || (card && card->HasNext());
        }
        case Action::NextChapter:
        case Action::PreviousChapter: return !s.chapters.empty();
        case Action::SubtitlePrevLine:
        case Action::SubtitleNextLine:
        case Action::SubtitleReplayLine: return s.fileLoaded && s.seekable;
        case Action::GoToTime:
        case Action::JumpTo0: case Action::JumpTo10: case Action::JumpTo20: case Action::JumpTo30:
        case Action::JumpTo40: case Action::JumpTo50: case Action::JumpTo60: case Action::JumpTo70:
        case Action::JumpTo80: case Action::JumpTo90: return s.fileLoaded && s.seekable && s.duration > 0;
        case Action::ColoristScopes:
        case Action::ColoristGrade:
        case Action::ColoristGradeUndo:
        case Action::ColoristGradeRedo:
        case Action::ColoristGradeBypass: return Colorist::Get().Enabled();
        case Action::ColoristCompare: return Colorist::Get().HasPicture();
        case Action::ColoristViewOff: return Colorist::Get().Enabled() && Colorist::Get().View() != ColoristView::None;
        case Action::ColoristFalseColor:
        case Action::ColoristZebras:
        case Action::ColoristClipping:
        case Action::ColoristGuides:
        case Action::ColoristPicker: return Colorist::Get().HasPicture();
        default: return true;
    }
}

void Run(Action a) {
    if (!Has(a)) return;
    App& app = TheApp();
    Player& p = app.player();
    MainWindow* w = Win();
    const PlayerState& s = PS();
    switch (a) {
        case Action::None:
        case Action::Count: break;
        case Action::PlayPause:
            if (s.fileLoaded) {
                if (app.ContinueAfterStop()) break;
                const double back = s.paused ? p.StopPosition() : 0;
                p.TogglePause();
                if (back >= 1) Toast(Fmt(Tr(L"Resuming from {0}"), {FormatTime(back, s.duration >= 3600)}), "play");
            } else if (app.queue().CurrentItem()) {
                app.PlayIndex(app.queue().Current());
            } else {
                app.OpenFileDialog();
            }
            break;
        case Action::Stop:
            if (!s.fileLoaded) {
                app.StopPlayback();
                break;
            }
            app.StopAtStart();
            Toast(Tr(L"Stopped"), "stop");
            break;
        case Action::Previous: app.Previous(); break;
        case Action::Next:
            if (app.Next(true)) break;
            // A lone episode (the folder is not the queue): the episode the card found.
            if (NextEpisodeCard* card = NextEpisodeCard::Instance(); card && card->HasNext())
                card->PlayNext();
            else
                Toast(Tr(L"End of the list"), "next");
            break;
        case Action::SeekForward: SeekBy(Skip("controls.skipShort", 10)); break;
        case Action::SeekBackward: SeekBy(-Skip("controls.skipShort", 10)); break;
        case Action::SeekForwardLong: SeekBy(Skip("controls.skipMedium", 60)); break;
        case Action::SeekBackwardLong: SeekBy(-Skip("controls.skipMedium", 60)); break;
        case Action::SeekForwardShort: SeekBy(Skip("controls.skipVeryShort", 3)); break;
        case Action::SeekBackwardShort: SeekBy(-Skip("controls.skipVeryShort", 3)); break;
        case Action::SeekForwardXL: SeekBy(Skip("controls.skipLong", 300)); break;
        case Action::SeekBackwardXL: SeekBy(-Skip("controls.skipLong", 300)); break;
        case Action::FrameStep: p.FrameStep(false); break;
        case Action::FrameBackStep: p.FrameStep(true); break;
        case Action::SpeedUp: ChangeSpeed(+1); break;
        case Action::SpeedDown: ChangeSpeed(-1); break;
        case Action::SpeedReset:
            if (!app.PlayerShown()) {
                app.GoBack();
                break;
            }
            ChangeSpeed(0, true);
            break;
        case Action::NextChapter:
        case Action::PreviousChapter:
            if (s.chapters.empty()) {
                Toast(Tr(L"No chapters"), "chapters");
                break;
            }
            p.SeekChapter(a == Action::NextChapter ? 1 : -1);
            ExpectOsd(PendingOsd::Chapter);
            break;
        case Action::Replay: p.SeekAbsolute(0, true); p.SetPause(false); break;
        case Action::ToggleRepeat: {
            PlayQueue& q = app.queue();
            const Repeat next = q.RepeatMode() == Repeat::Off ? Repeat::All : q.RepeatMode() == Repeat::All ? Repeat::One : Repeat::Off;
            // Through the setting: it persists and drives mpv's loop-file.
            app.config().SetString("playback.repeat", next == Repeat::One ? "one" : next == Repeat::All ? "all" : "off");
            Toast(next == Repeat::Off ? Tr(L"Repeat off") : next == Repeat::All ? Tr(L"Repeat all") : Tr(L"Repeat one"),
                  "repeat_right");
            break;
        }
        case Action::ToggleShuffle:
            app.config().SetBool("playback.shuffle", !app.queue().Shuffle());
            Toast(app.queue().Shuffle() ? Tr(L"Shuffle on") : Tr(L"Shuffle off"), "shuffle_right");
            break;
        case Action::ABLoop: {
            // mpv's ab-loop cycles: set A, set B, clear.
            const double a0 = Live().V().abA, b0 = Live().V().abB;  // NaN = not set
            p.Command({"ab-loop"});
            if (std::isnan(a0))
                Toast(Fmt(Tr(L"Loop start {0}"), {Clock(s.position)}), "repeat_right");
            else if (std::isnan(b0))
                Toast(Fmt(Tr(L"Loop {0} – {1}"), {Clock(a0), Clock(s.position)}), "repeat_right");
            else
                Toast(Tr(L"Loop off"), "repeat_right");
            break;
        }
        case Action::VolumeUp:
        case Action::VolumeDown:
        {
            if (s.mute) p.SetMute(false);
            const double step = std::clamp(app.config().GetDouble("audio.volumeStep"), 1.0, 25.0);
            p.SetVolume(std::round(s.volume + (a == Action::VolumeUp ? step : -step)));
            Toast(Fmt(Tr(L"Volume {0}%"), static_cast<long long>(std::lround(PS().volume))),
                  VolumeIcon(PS().volume, false));
            break;
        }
        case Action::Mute:
            p.ToggleMute();
            Toast(PS().mute ? Tr(L"Muted") : Tr(L"Sound on"), VolumeIcon(PS().volume, PS().mute));
            break;
        case Action::CycleAudio: {
            // Real tracks only: mpv's "cycle aid" also passes through "no", which silenced
            // files with a single track (turning sound off is M / the tracks panel).
            std::vector<int64_t> ids;
            int current = -1;
            for (const Track& t : p.State().tracks)
                if (t.type == L"audio") {
                    if (t.selected) current = static_cast<int>(ids.size());
                    ids.push_back(t.id);
                }
            if (ids.size() <= 1) {
                Toast(ids.empty() ? std::wstring(Tr(L"No audio tracks")) : TrackToastText(L"audio"), "audio");
                break;
            }
            // OnTrackChoice names the new track once mpv has switched.
            p.SetProperty("aid", std::to_string(ids[static_cast<size_t>(current + 1) % ids.size()]));
            break;
        }
        case Action::AudioDelayUp:
        case Action::AudioDelayDown: {
            const double d = Live().V().audioDelay + (a == Action::AudioDelayUp ? 0.05 : -0.05);
            p.SetProperty("audio-delay", d);
            Toast(Fmt(Tr(L"Audio delay {0} ms"), static_cast<long long>(std::lround(d * 1000))), "audio");
            break;
        }
        case Action::CycleSubtitles: p.CycleTrack("sid"); break;  // named by OnTrackChoice
        case Action::ToggleSubtitles: {
            const bool shown = Live().V().subVisible;
            p.Command({"cycle", "sub-visibility"});
            Toast(shown ? Tr(L"Subtitles hidden") : Tr(L"Subtitles shown"), "subtitles");
            break;
        }
        case Action::SubtitleDelayUp:
        case Action::SubtitleDelayDown: {
            const double d = Live().V().subDelay + (a == Action::SubtitleDelayUp ? 0.05 : -0.05);
            p.SetProperty("sub-delay", d);
            Toast(Fmt(Tr(L"Subtitle delay {0} ms"), static_cast<long long>(std::lround(d * 1000))), "subtitles");
            break;
        }
        case Action::SubtitleBigger: p.Command({"add", "sub-scale", "0.1"}); break;
        case Action::SubtitleSmaller: p.Command({"add", "sub-scale", "-0.1"}); break;
        case Action::SubtitlePrevLine:
        case Action::SubtitleNextLine:
        case Action::SubtitleReplayLine: {
            // mpv's sub-seek says nothing when no subtitle track is on. For subtitles inside the video it finds
            // only lines already shown or just ahead; a separate .srt or .ass file is known whole.
            const bool anySub = std::any_of(s.tracks.begin(), s.tracks.end(),
                                            [](const Track& t) { return t.type == L"sub" && t.selected; });
            if (!anySub) {
                Toast(Tr(L"No subtitle track is on"), "subtitles");
                break;
            }
            p.Command({"sub-seek", a == Action::SubtitlePrevLine ? "-1" : a == Action::SubtitleNextLine ? "1" : "0"});
            break;
        }
        case Action::SubtitleHigher:
        case Action::SubtitleLower: {
            const double pos = std::clamp(Live().V().subPos + (a == Action::SubtitleHigher ? -2 : 2), 0.0, 150.0);
            p.SetProperty("sub-pos", pos);
            Toast(Fmt(Tr(L"Subtitle position {0}%"), static_cast<long long>(std::lround(pos))), "subtitles");
            break;
        }
        case Action::SubtitleSyncNext:
        case Action::SubtitleSyncPrev:
            // mpv moves the delay so that the line shows at once.
            p.Command({"sub-step", a == Action::SubtitleSyncNext ? "1" : "-1"});
            Toast(Tr(L"Subtitles shifted to this line"), "subtitles");
            break;
        case Action::GoToTime: ShowCommandPalette(true); break;
        case Action::PlayOnTv:
            app.ShowPlayer(true);
            if (!PlayerPanelOpen(PanelKind::Settings)) TogglePlayerPanel(PanelKind::Settings, {});
            panel::ShowPanelPage(panel::kPlayCast);
            break;
        case Action::ShowTime: {
            std::wstring text = Clock(s.position);
            if (s.duration > 0) {
                SYSTEMTIME t;
                GetLocalTime(&t);
                const double left = std::max(0.0, s.duration - s.position) / std::max(0.1, s.speed);
                const int end = (t.wHour * 60 + t.wMinute + static_cast<int>(std::lround((left + t.wSecond) / 60))) % 1440;
                wchar_t clock[8];
                swprintf_s(clock, L"%d:%02d", end / 60, end % 60);
                text += L" / " + Clock(s.duration) + L" · " + Fmt(Tr(L"ends at {0}"), {clock});
            }
            Toast(text, "recent");
            break;
        }
        case Action::Fullscreen:
            if (!w) break;
            if (!app.PlayerShown() && s.fileLoaded) app.ShowPlayer(true);
            w->SetFullscreen(!w->IsFullscreen(), app.config().GetString("interface.fullscreenScreen") == "primary");
            w->PokeChrome();
            break;
        case Action::ExitFullscreen:
            if (w && w->IsFullscreen()) w->SetFullscreen(false);
            else if (w && w->UiHidden()) w->SetUiHidden(false);
            break;
        case Action::Grid: {
            VideoGrid& grid = VideoGrid::Get();
            if (!grid.On() && !VideoGrid::Possible()) {
                Toast(Tr(L"A grid needs two videos or animations in the queue"), "grid");
                break;
            }
            grid.Set(!grid.On());
            break;
        }
        case Action::HideUI:
            if (w) w->SetUiHidden(!w->UiHidden());
            break;
        case Action::PictureInPicture:
            if (!w) break;
            if (!w->PictureInPicture() && !s.fileLoaded) {
                Toast(Tr(L"Nothing is playing"), "pip");
                break;
            }
            w->SetPictureInPicture(!w->PictureInPicture());
            break;
        case Action::Snapshot: {
            if (!Enabled(a)) break;  // a song has no picture
            std::wstring dir = Utf8ToWide(app.config().GetString("video.screenshotDir"));
            if (dir.empty()) dir = KnownFolderPath(FOLDERID_Pictures, L"Moonbow");
            if (!PrepareOutputFolder(dir)) {
                CantSaveToast(dir, "video");
                break;
            }
            p.Screenshot({}, app.config().GetBool("video.screenshotSubtitles"), [dir](bool saved) {
                if (saved)
                    SavedToast(Fmt(Tr(L"Snapshot saved to {0}"), {dir}), "snapshot", dir, false);
                else
                    CantSaveToast(dir, "video");
            });
            break;
        }
        case Action::Record: {
            static std::wstring dir, file;  // where the running recording goes
            // mpv's option is the truth: it is cleared when the file changes or closes
            // (reset-on-next-file), where a flag of our own went stale.
            if (!Live().V().recording) {
                dir = Utf8ToWide(app.config().GetString("recording.folder"));
                if (dir.empty()) dir = KnownFolderPath(FOLDERID_Videos, L"Moonbow");
                if (!PrepareOutputFolder(dir)) {
                    CantSaveToast(dir, "recording");
                    break;
                }
                SYSTEMTIME t;
                GetLocalTime(&t);
                wchar_t name[64];
                swprintf_s(name, L"\\Moonbow %04d-%02d-%02d %02d-%02d-%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                           t.wSecond);
                // Two recordings within one second: mpv would overwrite the first.
                file = dir + name + L".mkv";
                for (int n = 2; GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES; ++n)
                    file = dir + name + L" (" + std::to_wstring(n) + L").mkv";
                Live().SetRecording(file);
                Toast(Tr(L"Recording started"), "record");
            } else {
                Live().SetRecording(L"");
                SavedToast(Fmt(Tr(L"Recording saved to {0}"), {dir}), "record", file, true);
            }
            break;
        }
        case Action::ZoomIn: ZoomVideo(0.1); break;
        case Action::ZoomOut: ZoomVideo(-0.1); break;
        case Action::ZoomReset:
            Live().SetZoomMode("fit");
            Toast(Fmt(Tr(L"Zoom {0}%"), 100), "zoom");
            break;
        case Action::CopyFrame: {
            if (!Enabled(a) || !w) break;
            wchar_t dir[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, dir);
            const std::wstring png = std::wstring(dir) + L"moonbow-frame-" + std::to_wstring(GetCurrentProcessId()) + L".png";
            p.Screenshot(png, app.config().GetBool("video.screenshotSubtitles"), [png](bool saved) {
                const bool ok = saved && Win() && desktop::CopyPng(Win()->Hwnd(), png);
                DeleteFileW(png.c_str());
                Toast(Tr(ok ? L"Frame copied" : L"Could not copy the frame"), ok ? "snapshot" : "info");
            });
            break;
        }
        case Action::CycleAspect: {
            const char* values[] = {"no", "16:9", "4:3", "2.35:1", "1:1"};
            const wchar_t* labels[] = {L"Default", L"16:9", L"4:3", L"2.35:1", L"1:1"};
            // Continue from the real override (it resets per file and can be set elsewhere).
            const double ratios[] = {-1, 16.0 / 9, 4.0 / 3, 2.35, 1};
            const double cur = Live().V().aspectOverride;
            int i = 0;
            for (int k = 0; k < 5; ++k)
                if (std::abs(cur - ratios[k]) < 0.01) i = k;
            i = (i + 1) % 5;
            Live().SetAspect(i == 0 ? "auto" : values[i]);  // through LiveState: the Video tab agrees
            Toast(Fmt(Tr(L"Aspect ratio: {0}"), {Tr(labels[i])}), "video");
            break;
        }
        case Action::Rotate: {
            const int r = (static_cast<int>(Live().V().rotate) + 90) % 360;
            p.SetProperty("video-rotate", std::to_string(r));  // a choice option: mpv rejects a double
            Toast(Fmt(Tr(L"Rotation {0}°"), r), "refresh");
            break;
        }
        case Action::Deinterlace: {
            const std::string& d = Live().ToggleDeinterlace();
            Toast(std::wstring(Tr(L"Deinterlace")) + L": " + Tr(d == "yes" ? L"On" : d == "no" ? L"Off" : L"Auto"), "video");
            break;
        }
        case Action::ToggleStats: {
            // "Developer mode" is the persistent switch; PlayerView shows the panel while it is on.
            const bool on = !app.config().GetBool("general.developerMode");
            app.config().SetBool("general.developerMode", on);
            if (on && !app.PlayerShown() && s.fileLoaded) app.ShowPlayer(true);
            break;
        }
        case Action::ToggleColorReport: {
            const bool on = !app.config().GetBool("video.colorReport");
            app.config().SetBool("video.colorReport", on);
            if (on && !app.PlayerShown() && s.fileLoaded) app.ShowPlayer(true);
            break;
        }
        case Action::OpenFile: app.OpenFileDialog(); break;
        case Action::OpenFolder: app.OpenFolderDialog(); break;
        case Action::OpenGrid: app.OpenFileDialog(true); break;
        case Action::OpenNetwork: app.OpenUrl(L""); break;
        case Action::PasteLink: torrents::PasteFromClipboard(); break;
        case Action::OpenSubtitles: ShowAddSubtitlesDialog(); break;
        case Action::OpenCamera: app.OpenCamera(); break;
        case Action::SaveAs: app.SaveAs(); break;
        case Action::DeleteFile: if (Enabled(a)) app.DeleteCurrent(); break;
        case Action::HidePlayer:
            for (Host* h : Host::All())  // the separate windows too
                if (h->Hwnd() && IsWindowVisible(h->Hwnd()) && !IsIconic(h->Hwnd())) h->Minimize();
            // Last, so that playback.pauseOnMinimize doesn't take the pause for its own and play on later.
            if (s.fileLoaded) p.SetPause(true);
            break;
        case Action::CloseMedia: app.StopPlayback(); break;
        case Action::GoHome: app.ShowPlayer(false); app.Navigate(Route{Section::Home, {}}); break;
        case Action::ToggleSidebar:
            if (!w) break;
            if (app.PlayerShown() && w->playerView())
                w->playerView()->SetSidePanel(!w->playerView()->SidePanel());
            else if (w->sidebar())
                w->sidebar()->Toggle();
            break;
        case Action::TogglePlaylist: TogglePlayerPanel(PanelKind::Queue, {}); break;
        case Action::Search:
            if (!w) break;
            app.ShowPlayer(false);
            if (w->library()) w->library()->FocusSearch();
            break;
        // Not under the open player: the library behind it would change pages unseen.
        case Action::Back: if (!app.PlayerShown()) app.GoBack(); break;
        case Action::Forward: if (!app.PlayerShown()) app.GoForward(); break;
        case Action::AddBookmark: {
            if (!s.fileLoaded) break;
            const QueueItem* item = app.queue().CurrentItem();
            const std::wstring path = item ? item->path : s.path;
            if (path.empty()) break;
            app.bookmarks().Add(path, s.position);
            Toast(Fmt(Tr(L"Bookmark added at {0}"), {FormatTime(s.position, true)}), "bookmark");
            break;
        }
        case Action::ToggleFavorite: {
            const QueueItem* item = app.queue().CurrentItem();
            const std::wstring path = item ? item->path : s.path;
            if (path.empty()) break;
            const bool on = app.favorites().Toggle(path);
            Toast(on ? Tr(L"Added to favorites") : Tr(L"Removed from favorites"), on ? "favorite_active" : "favorite");
            break;
        }
        case Action::ShowInfo: ShowMediaInfoDialog(); break;
        case Action::ShowInExplorer:
            // Explorer is a native window: ShowInExplorer skips it in background test runs.
            if (const QueueItem* item = app.queue().CurrentItem()) lib::ShowInExplorer(item->path);
            break;
        case Action::Settings: app.OpenSettings(); break;
        case Action::KeyboardShortcuts: ShowKeyboardShortcutsDialog(); break;
        case Action::CustomizePlayer: ShowCustomizePlayerDialog(); break;
        case Action::AudioMeters:
            // Without process loopback (Windows before 10 2004) the window can't measure anything.
            if (audio::ProcessLoopbackSupported())
                app.config().SetBool("interface.metersWindow", !app.config().GetBool("interface.metersWindow"));
            break;
        case Action::ColoristScopes:
            if (Colorist::Get().Enabled())
                app.config().SetBool("colorist.scopesWindow", !app.config().GetBool("colorist.scopesWindow"));
            break;
        case Action::ColoristGrade:
            if (Colorist::Get().Enabled())
                app.config().SetBool("colorist.gradeWindow", !app.config().GetBool("colorist.gradeWindow"));
            break;
        case Action::ColoristGradeBypass:
            if (Colorist::Get().Enabled()) {
                const bool on = !app.config().GetBool("colorist.gradeOn");
                app.config().SetBool("colorist.gradeOn", on);
                Toast(on ? Tr(L"Grade on") : Tr(L"Grade off: the picture as it is"), "colorist");
            }
            break;
        case Action::ColoristCompare: Colorist::Get().SetCompare(!Colorist::Get().Compare()); break;
        case Action::ColoristGradeUndo:
            if (Colorist::Get().Enabled() && !GradeUndo()) Toast(Tr(L"Nothing to undo"), "colorist");
            break;
        case Action::ColoristGradeRedo:
            if (Colorist::Get().Enabled() && !GradeRedo()) Toast(Tr(L"Nothing to redo"), "colorist");
            break;
        case Action::ColoristViewOff: Colorist::Get().SetView(ColoristView::None); break;
        case Action::ColoristFalseColor: Colorist::Get().ToggleView(ColoristView::FalseColor); break;
        case Action::ColoristZebras: Colorist::Get().ToggleView(ColoristView::Zebra); break;
        case Action::ColoristClipping: Colorist::Get().ToggleView(ColoristView::Clip); break;
        case Action::ColoristGuides: Colorist::Get().SetGuides(!Colorist::Get().Guides()); break;
        case Action::ColoristPicker: Colorist::Get().SetPicker(!Colorist::Get().Picker()); break;
        case Action::Quit: app.Quit(); break;
        case Action::CommandPalette: ShowCommandPalette(); break;
        case Action::JumpTo0: case Action::JumpTo10: case Action::JumpTo20: case Action::JumpTo30:
        case Action::JumpTo40: case Action::JumpTo50: case Action::JumpTo60: case Action::JumpTo70:
        case Action::JumpTo80: case Action::JumpTo90: {
            if (!Enabled(a)) break;
            const double target = s.duration * (static_cast<int>(a) - static_cast<int>(Action::JumpTo0)) / 10.0;
            const bool back = target < s.position;
            p.SeekAbsolute(target, true);
            Toast(Clock(target) + L" / " + Clock(s.duration), back ? "backward-10-sec" : "forward-10-sec");
            break;
        }
    }
}

bool VideoSingleClick() {
    const std::string mode = TheApp().config().GetString("controls.singleClick");
    if (mode == "none") return false;
    if (mode == "showControls") {
        if (MainWindow* w = Win()) w->PokeChrome();
        return true;
    }
    if (!PS().fileLoaded) return false;
    Run(Action::PlayPause);
    return true;
}

bool VideoDoubleClick() {
    const std::string mode = TheApp().config().GetString("controls.doubleClick");
    if (mode == "none") return false;
    Run(mode == "playPause" ? Action::PlayPause : Action::Fullscreen);
    return true;
}

bool VideoWheel(float delta, bool horizontal) {
    const Config& c = TheApp().config();
    if (c.GetBool("controls.reverseScroll")) delta = -delta;
    const std::string mode = c.GetString(horizontal ? "controls.hwheel" : "controls.wheel");
    if (mode == "seek") {
        SeekBy(delta * Skip("controls.skipVeryShort", 3));  // up / right = forward
        return true;
    }
    if (mode == "volume") {
        WheelVolume(delta, true);
        return true;
    }
    return false;
}

void WheelVolume(float delta, bool toast) {
    const double step = std::clamp(TheApp().config().GetDouble("audio.volumeStep"), 1.0, 25.0);
    // A touchpad sends tenths of a notch: they add up to whole percents instead of each one
    // rounding back to the same volume.
    static double carry = 0;
    if ((carry > 0 && delta < 0) || (carry < 0 && delta > 0)) carry = 0;
    carry += step * delta;
    const double whole = std::trunc(carry);
    if (whole == 0) return;
    carry -= whole;
    Player& p = TheApp().player();
    if (PS().mute) p.SetMute(false);
    p.SetVolume(std::round(PS().volume) + whole);
    if (toast)
        Toast(Fmt(Tr(L"Volume {0}%"), static_cast<long long>(std::lround(PS().volume))), VolumeIcon(PS().volume, false));
}

const char* VolumeIcon(double volume, bool mute) {
    if (mute || volume <= 0) return "close_value-none";
    if (volume < 34) return "close_value-low";
    if (volume < 67) return "close_value-medium";
    return "volume_value-high";
}

namespace {

// Messages a file shows as it opens: the next-episode card's (ShowOsd) and "Resuming from 0:40".
// Each one joins the other while that is still on screen, so neither hides the other.
struct OpenNote {
    std::wstring text;
    double at = -1e9;
    uint64_t serial = 0;
};
OpenNote g_cardNote, g_resumeNote;
uint64_t g_resumeChecked = 0;

void ShowOpenNote(OpenNote& note, const std::wstring& text, const char* icon) {
    note = {text, ui::AnimFloat::Now(), PS().loadSerial};
    std::wstring out;
    for (const OpenNote* n : {&g_cardNote, &g_resumeNote})
        if (!n->text.empty() && n->serial == note.serial && note.at - n->at < kToastMs)
            out += (out.empty() ? L"" : L" · ") + n->text;
    Toast(out, icon);
}

// Once per file: mpv's watch-later put it back where it was left (its file-local "start").
void ResumeToast() {
    const PlayerState& s = PS();
    if (!TheApp().player().InfoSettled() || s.loadSerial == g_resumeChecked) return;
    g_resumeChecked = s.loadSerial;
    if (s.startAt >= 1 && !VideoGrid::Get().ChoseLoaded()) ShowOpenNote(g_resumeNote, Fmt(Tr(L"Resuming from {0}"), {Clock(s.startAt)}), "play");
}

}  // namespace

void OnTrackChoice(const char* prop) {
    const std::string_view p = prop;
    if (p == "aid") ExpectOsd(PendingOsd::Audio);
    if (p == "sid") ExpectOsd(PendingOsd::Subtitles);
}

void ShowOsd(const std::wstring& text, const char* icon) {
    ShowOpenNote(g_cardNote, text, icon);
}

void ReleaseHeldOsd(bool show) {
    std::wstring text = std::move(g_heldText);
    g_heldText.clear();
    if (show && !text.empty()) Toast(text, g_heldIcon);
}

void OnPlayerChangeForOsd(unsigned changes) {
    // Same text as the title bar: the episode, the tag title, or the file name without its extension.
    auto titleNow = [] {
        const std::wstring file = FileNameOf(PS().path);
        std::wstring title = episodes::Title(PS().path);
        if (title.empty()) title = PS().title.empty() ? file : PS().title;
        if (_wcsicmp(title.c_str(), file.c_str()) == 0) {
            const size_t dot = title.find_last_of(L'.');
            if (dot != std::wstring::npos && dot > 0) title.resize(dot);
        }
        return title;
    };
    // With the new file's own title (kChangeSettled): right after a move on, the old one lingers.
    // Screen readers hear the new track as it starts (the title bar changes silently).
    static uint64_t announced = 0;
    if ((changes & kChangeSettled) && PS().loadSerial != announced) {
        announced = PS().loadSerial;
        ui::a11y::Announce(Win(), titleNow());
    }
    if ((changes & kChangeSettled) && PS().loadSerial != g_toastSerial) {
        // Whatever was pending or on screen was about the previous file.
        g_pendingOsd = PendingOsd::None;
        if (ui::AnimFloat::Now() - g_toastAt < kToastMs) {
            const std::wstring title = titleNow();
            if (!title.empty()) Toast(title, "play");
            g_toastSerial = PS().loadSerial;
        }
        ResumeToast();
        return;
    }
    if (changes & kChangeSettled) ResumeToast();
    if (g_pendingOsd == PendingOsd::None) return;
    if (ui::AnimFloat::Now() > g_pendingUntil) {
        g_pendingOsd = PendingOsd::None;
        return;
    }
    const PlayerState& s = PS();
    if (g_pendingOsd == PendingOsd::Audio && (changes & kChangeTracks)) {
        Toast(TrackToastText(L"audio"), "audio");
    } else if (g_pendingOsd == PendingOsd::Subtitles && (changes & kChangeTracks)) {
        Toast(TrackToastText(L"sub"), "subtitles");
    } else if (g_pendingOsd == PendingOsd::Chapter && (changes & kChangeChapters) && s.chapter >= 0 &&
               s.chapter < static_cast<long long>(s.chapters.size())) {
        const std::wstring& title = s.chapters[static_cast<size_t>(s.chapter)].title;
        std::wstring text = Fmt(Tr(L"Chapter {0}/{1}"), {std::to_wstring(s.chapter + 1), std::to_wstring(s.chapters.size())});
        if (!title.empty()) text += L": " + title;
        Toast(text, "chapters");
    } else {
        return;
    }
    g_pendingOsd = PendingOsd::None;
}

}  // namespace app
