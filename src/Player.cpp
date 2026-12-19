#include "Player.h"

#include "Trace.h"
#include "Util.h"
#include "anim/AnimStream.h"
#include "audio/CrossfadeMath.h"
#include "audio/Crossfader.h"
#include "app/player/Lyrics.h"
#include "core/Json.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "core/SettingsSchema.h"
#include "library/MediaTypes.h"
#include "torrent/TorrentEngine.h"
#include "torrent/TorrentSource.h"
#include "torrent/TorrentStream.h"

#include <share.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

namespace {

enum PropId : uint64_t {
    kPropTimePos = 1,
    kPropDuration,
    kPropPause,
    kPropVolume,
    kPropMute,
    kPropTitle,
    kPropPath,
    kPropTrackList,
    kPropIdle,
    kPropWidth,
    kPropHeight,
    kPropSpeed,
    kPropEof,
    kPropSeekable,
    kPropPausedForCache,
    kPropBuffering,
    kPropCacheTime,
    kPropChapter,
    kPropChapterList,
    kPropMetadata,
    kPropHwdec,
    kPropGamma,
    kPropVolumeMax,
    kPropSpdif,
    kPropAbLoopA,
    kPropAbLoopB,
    kPropStart,
    kPropContainerFps,
};

// ReadFileInfo's reads (Player::InfoSettled).
constexpr struct {
    PropId id;
    const char* name;
    mpv_format format;
} kInfoProps[] = {
    {kPropTimePos, "time-pos", MPV_FORMAT_DOUBLE},  {kPropDuration, "duration", MPV_FORMAT_DOUBLE},
    {kPropTitle, "media-title", MPV_FORMAT_STRING}, {kPropMetadata, "metadata", MPV_FORMAT_NODE},
    {kPropPath, "path", MPV_FORMAT_STRING},         {kPropStart, "start", MPV_FORMAT_STRING},
};

const mpv_node* MapGet(const mpv_node& map, const char* key) {
    if (map.format != MPV_FORMAT_NODE_MAP) return nullptr;
    for (int i = 0; i < map.u.list->num; ++i)
        if (_stricmp(map.u.list->keys[i], key) == 0) return &map.u.list->values[i];
    return nullptr;
}

std::wstring NodeString(const mpv_node* n) {
    return n && n->format == MPV_FORMAT_STRING ? Utf8ToWide(n->u.string) : std::wstring();
}

int64_t NodeInt(const mpv_node* n) {
    return n && n->format == MPV_FORMAT_INT64 ? n->u.int64 : 0;
}

double NodeDouble(const mpv_node* n) {
    if (!n) return 0;
    if (n->format == MPV_FORMAT_DOUBLE) return n->u.double_;
    if (n->format == MPV_FORMAT_INT64) return static_cast<double>(n->u.int64);
    return 0;
}

// reply_userdata of QueueNext's loadfile; the low bits carry Player::queueGen_.
constexpr uint64_t kAppendReply = 1ull << 40;
// reply_userdata of the track list read after a file loads; the low bits carry its loadSerial.
constexpr uint64_t kTracksReply = 1ull << 41;
// reply_userdata of ReadFileInfo's reads: loadSerial * 8 + the index in kInfoProps.
constexpr uint64_t kInfoReply = 1ull << 42;
// reply_userdata of the "af" read for the passthrough fallback.
constexpr uint64_t kAfReply = 1ull << 43;
// reply_userdata of Screenshot's command, plus a counter.
constexpr uint64_t kShotReply = 1ull << 44;
constexpr uint64_t kSeekReply = 1ull << 45;
// reply_userdata of the "time-pos" read after a keyframe seek from the seek bar.
constexpr uint64_t kLandedReply = 1ull << 46;

double Seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool NodeFlag(const mpv_node* n) {
    return n && n->format == MPV_FORMAT_FLAG && n->u.flag;
}

// Writes the GPU shaders embedded in the exe (res/shaders) to <data>\cache\shaders, where the
// glsl-shaders setting points (core/SettingsSchema.cpp). Runs on the init thread; rewrites a file
// only when the exe carries a different version.
void InstallBuiltinShaders(const std::wstring& dataDir) {
    if (dataDir.empty()) return;
    auto resource = [](const wchar_t* name) {
        HRSRC res = FindResourceW(nullptr, name, RT_RCDATA);
        HGLOBAL mem = res ? LoadResource(nullptr, res) : nullptr;
        const char* data = mem ? static_cast<const char*>(LockResource(mem)) : nullptr;
        return data ? std::string(data, SizeofResource(nullptr, res)) : std::string();
    };
    const std::wstring dir = dataDir + L"\\cache\\shaders";
    CreateDirectoryW((dataDir + L"\\cache").c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    auto install = [&dir](const std::wstring& name, const std::string& text) {
        const std::wstring path = dir + L"\\" + name;
        std::string current;
        if (json::ReadFileUtf8(path, &current) && current == text) return;
        json::WriteFileAtomic(path, text);
    };
    if (const std::string cas = resource(L"MOONBOW_CAS"); !cas.empty()) install(L"moonbow-cas.glsl", cas);
    if (const std::string grade = resource(L"MOONBOW_GRADE"); !grade.empty()) install(L"moonbow-grade.glsl", grade);
    if (const std::string look = resource(L"MOONBOW_360"); !look.empty()) install(L"moonbow-360.glsl", look);
    // The colorist's views: one file per view, the view's number in MOONBOW_VIEW.
    const std::string view = resource(L"MOONBOW_VIEW");
    const std::string marker = "#define MOONBOW_VIEW 0";
    const size_t at = view.find(marker);
    if (at == std::string::npos) return;
    for (int i = 0; i < settings::kColoristViewCount; ++i) {
        std::string text = view;
        text.replace(at, marker.size(), "#define MOONBOW_VIEW " + std::to_string(i + 1));
        install(L"moonbow-view-" + Utf8ToWide(settings::kColoristViews[i]) + L".glsl", text);
    }
}

// The torrent's subtitle files for the video at `url`, as a loadfile option: mpv then treats them
// as it treats files next to a video (loaded with it, one chosen by the language settings).
// "%<bytes>%" quotes the list: file names may hold commas.
std::string TorrentSubtitles(const std::wstring& url) {
    std::string hash;
    int index = 0;
    if (!torrent::ParseStreamUrl(url, &hash, &index)) return {};
    const auto entry = torrent::Engine::Get().Find(hash);
    const torrent::File* video = entry ? entry->Find(index) : nullptr;
    if (!video) return {};
    std::string list;
    for (const torrent::File& f : torrent::CompanionFiles(*entry, *video, true)) {
        if (!list.empty()) list += ';';
        list += WideToUtf8(torrent::StreamUrl(hash, f.index, f.path));
    }
    return list.empty() ? list : "sub-files=%" + std::to_string(list.size()) + "%" + list;
}

}  // namespace

void SetQuietMpvOptions(const MpvApi& api, mpv_handle* mpv) {
    for (const char* name : {"terminal", "config", "osc", "ytdl", "load-scripts", "load-stats-overlay", "load-console",
                             "load-auto-profiles", "load-select", "load-commands", "load-positioning",
                             "load-context-menu", "media-controls", "input-default-bindings", "input-vo-keyboard",
                             "resume-playback", "save-position-on-quit", "stop-screensaver", "sub-auto",
                             "audio-file-auto", "cover-art-auto", "autoload-files", "cache"})
        api.mpv_set_option_string(mpv, name, "no");
}

std::wstring Track::Label() const {
    std::wstring label = Name();
    if (!codec.empty()) label += L" · " + codec;
    return label;
}

bool Track::TitleFromFileName() const {
    // mpv titles a sidecar file with the part of its name that differs from the video's: for
    // "Movie.srt" next to "Movie.mp4" that is just "srt".
    if (!external || file.empty()) return false;
    if (title.empty()) return true;
    const std::wstring name = FileNameOf(file);
    return name.size() > title.size() && name.compare(name.size() - title.size(), title.size(), title) == 0;
}

std::wstring Track::Name() const {
    std::wstring label;
    if (TitleFromFileName())
        label = FileNameOf(file);
    else if (!title.empty())
        label = title;
    else if (!lang.empty())
        label = lang;
    else
        label = L"#" + std::to_wstring(id);
    if ((!title.empty() || TitleFromFileName()) && !lang.empty()) label += L" (" + lang + L")";
    return label;
}

Player::Player() = default;

Player::~Player() {
    Shutdown();
}

void Player::StartAsync(HWND notifyWnd, HWND videoWnd) {
    notify_ = notifyWnd;
    int64_t wid = static_cast<int64_t>(reinterpret_cast<intptr_t>(videoWnd));
    init_ = std::thread([this, wid] {
        bool ok = InitOnWorker(wid);
        PostMessageW(notify_, WM_APP_MPV_READY, ok ? 1 : 0, 0);
    });
}

bool Player::InitOnWorker(int64_t wid) {
    Trace("mpv load dll");
    if (!api_.Load(ExeDir() + L"libmpv-2.dll", &error_)) return false;
    Trace("mpv dll loaded");
    getAsync_ = reinterpret_cast<decltype(getAsync_)>(GetProcAddress(api_.module, "mpv_get_property_async"));
    commandNode_ = reinterpret_cast<decltype(commandNode_)>(GetProcAddress(api_.module, "mpv_command_node"));
    freeNode_ = reinterpret_cast<decltype(freeNode_)>(GetProcAddress(api_.module, "mpv_free_node_contents"));

    mpv_ = api_.mpv_create();
    if (!mpv_) {
        error_ = L"mpv_create failed";
        return false;
    }

    auto opt = [this](const char* name, const std::string& value) {
        api_.mpv_set_option_string(mpv_, name, value.c_str());
    };

    // torrent:// plays from the torrent engine's memory (src/torrent).
    if (!torrent::RegisterMpvProtocol(api_.module, mpv_)) Log("mpv: torrent:// could not be registered");
    if (!anim::RegisterMpvProtocol(api_.module, mpv_)) Log("mpv: anim:// could not be registered");

    api_.mpv_set_option(mpv_, "wid", MPV_FORMAT_INT64, &wid);
    opt("vo", "gpu-next");
    // Defaults for the settings below (performance.hwdec / decodeThreads); see SettingsSchema.h.
    opt("hwdec", settings::kAutoHwdec);
    opt("vd-lavc-threads", std::to_string(settings::AutoDecodeThreads()));
    opt("keep-open", "yes");
    opt("idle", "yes");
    opt("osc", "no");
    opt("osd-level", "0");
    opt("input-default-bindings", "no");
    opt("input-vo-keyboard", "no");
    opt("input-cursor", "no");
    opt("cursor-autohide", "no");
    opt("load-scripts", "no");
    // mpv's built-in clients Moonbow has its own UI for: each is a Lua VM (or thread) to start and
    // tear down with every launch and exit. mpv's own media session would also sit next to
    // Moonbow's in the Windows media flyout (app/SystemIntegration).
    for (const char* name : {"load-stats-overlay", "load-console", "load-select", "load-positioning",
                             "load-commands", "load-context-menu", "media-controls"})
        opt(name, "no");
    opt("ytdl", "no");
    opt("terminal", "no");
    opt("volume-max", "150");
    opt("volume-gain-min", "-150");  // the crossfade's silent end (audio/CrossfadeMath.h kMinDb)
    // Moonbow writes watch-later itself (SaveWatchLater / Shutdown): mpv's own save also fired
    // when a finished file was replaced by the next one, so finished files resumed at the end.
    opt("save-position-on-quit", "no");
    // Per file only the position and the chosen tracks; delays, mute and the
    // A-B loop are for the current file, not the next one.
    opt("watch-later-options", "start,aid,sid,secondary-sid");
    // The picture transforms (zoom with its 1:1 mode, pan, rotation, aspect; LiveState drops
    // the flip filter) are per file too. A recording stops with its file: mpv would reopen the
    // same name for the next one and truncate what was recorded.
    opt("reset-on-next-file",
        "audio-delay,sub-delay,ab-loop-a,ab-loop-b,video-aspect-override,video-zoom,video-unscaled,video-pan-x,"
        "video-pan-y,video-rotate,stream-record");
    opt("audio-display", "no");  // cover art is shown by our music view
    opt("background-color", "#000000");
    // Under a picture with transparency (stickers, Lottie, SVG): two greys that show black and white drawings alike.
    opt("background", "tiles");
    opt("background-tile-color-0", "#8E8E8E");
    opt("background-tile-color-1", "#9A9A9A");

    std::wstring appData = DataDir();
    InstallBuiltinShaders(appData);
    if (!appData.empty()) {
        opt("config-dir", WideToUtf8(appData));
        opt("config", "yes");
        std::wstring watchLater = appData + L"\\watch_later";
        CreateDirectoryW(watchLater.c_str(), nullptr);
        opt("watch-later-dir", WideToUtf8(watchLater));
    }
    std::wstring shots = KnownFolderPath(FOLDERID_Pictures, L"Moonbow");
    if (!shots.empty()) opt("screenshot-dir", WideToUtf8(shots));

    std::string hwdec = settings::kAutoHwdec, vf, logFile;
    for (const auto& [name, value] : startOptions_) {
        if (CrossfadeOption(name, value)) continue;
        if (name == "log-file") {  // SetLogFile writes it
            logFile = value;
            continue;
        }
        opt(name.c_str(), value);
        if (name == "hwdec") hwdec = value;
        if (name == "vf") vf = value;
    }
    // CPU filters (a Bwdif/Yadif deinterlacer, deblocking) need the frames in RAM: on zero-copy
    // d3d11 frames mpv drops the filter. app/player/LiveState switches this live.
    if (!vf.empty() && vf.find("d3d11vpp") == std::string::npos) opt("hwdec", CopyBackHwdec(hwdec));

    SetLogFile(logFile);  // before mpv_initialize: its start belongs in the log
    Trace("mpv initialize");
    int err = api_.mpv_initialize(mpv_);
    Trace("mpv initialized");
    if (err < 0) {
        error_ = L"mpv_initialize: " + Utf8ToWide(api_.mpv_error_string(err));
        Log("mpv: " + WideToUtf8(error_));
        StopLogFile();  // mpv_terminate_destroy waits for every client, and an unstarted core tells none to go
        return false;
    }
    // client.h allows mpv_create_client only from here on; ours takes it earlier today. A no-op then.
    SetLogFile(logFile);
    // The end of a file is known by keep-open's pause (CheckEnded): an mpv.conf in the data folder
    // must not turn it off.
    opt("keep-open-pause", "yes");
    // Warnings and errors go to Moonbow's log. Not verbose: that makes every mpv module format its
    // verbose lines (+2% of a core at 1080p).
    api_.mpv_request_log_messages(mpv_, "warn");
    // A .lrc next to a song is its lyrics (the music view shows them), not a subtitle track.
    const char* noLrc[] = {"change-list", "sub-auto-exts", "remove", "lrc", nullptr};
    api_.mpv_command(mpv_, noLrc);
    return true;
}

bool Player::FinishStart(bool ok) {
    if (init_.joinable()) init_.join();
    if (!ok) {
        if (mpv_) {
            api_.mpv_terminate_destroy(mpv_);
            mpv_ = nullptr;
        }
        return false;
    }

    struct {
        PropId id;
        const char* name;
        mpv_format format;
    } const props[] = {
        {kPropTimePos, "time-pos", MPV_FORMAT_DOUBLE},
        {kPropDuration, "duration", MPV_FORMAT_DOUBLE},
        {kPropPause, "pause", MPV_FORMAT_FLAG},
        {kPropVolume, "volume", MPV_FORMAT_DOUBLE},
        {kPropMute, "mute", MPV_FORMAT_FLAG},
        {kPropTitle, "media-title", MPV_FORMAT_STRING},
        {kPropPath, "path", MPV_FORMAT_STRING},
        {kPropTrackList, "track-list", MPV_FORMAT_NODE},
        {kPropIdle, "idle-active", MPV_FORMAT_FLAG},
        // The decoder's display size: dwidth/dheight would also count video-crop and the
        // AI upscaler's d3d11vpp scaling (app/player/LiveState), which must not resize the window.
        {kPropWidth, "video-params/dw", MPV_FORMAT_INT64},
        {kPropHeight, "video-params/dh", MPV_FORMAT_INT64},
        {kPropSpeed, "speed", MPV_FORMAT_DOUBLE},
        {kPropEof, "eof-reached", MPV_FORMAT_FLAG},
        {kPropSeekable, "seekable", MPV_FORMAT_FLAG},
        {kPropPausedForCache, "paused-for-cache", MPV_FORMAT_FLAG},
        {kPropBuffering, "cache-buffering-state", MPV_FORMAT_DOUBLE},
        {kPropCacheTime, "demuxer-cache-time", MPV_FORMAT_DOUBLE},
        {kPropChapter, "chapter", MPV_FORMAT_INT64},
        {kPropChapterList, "chapter-list", MPV_FORMAT_NODE},
        {kPropMetadata, "metadata", MPV_FORMAT_NODE},
        {kPropHwdec, "hwdec-current", MPV_FORMAT_STRING},
        {kPropGamma, "video-params/gamma", MPV_FORMAT_STRING},
        {kPropVolumeMax, "volume-max", MPV_FORMAT_DOUBLE},
        {kPropSpdif, "audio-spdif", MPV_FORMAT_STRING},
        {kPropAbLoopA, "ab-loop-a", MPV_FORMAT_STRING},
        {kPropAbLoopB, "ab-loop-b", MPV_FORMAT_STRING},
        {kPropContainerFps, "container-fps", MPV_FORMAT_DOUBLE},
    };
    for (const auto& p : props) api_.mpv_observe_property(mpv_, p.id, p.name, p.format);
    api_.mpv_set_wakeup_callback(mpv_, &Player::Wakeup, this);
    grabMpv_ = mpv_;

    state_.ready = true;
    return true;
}

void Player::Wakeup(void* ctx) {
    auto* self = static_cast<Player*>(ctx);
    if (!self->wakePending_.exchange(true)) PostMessageW(self->notify_, WM_APP_MPV_WAKEUP, 0, 0);
}

unsigned Player::ProcessEvents() {
    wakePending_ = false;
    if (!mpv_) return 0;
    unsigned changes = 0;
    for (;;) {
        mpv_event* ev = api_.mpv_wait_event(mpv_, 0);
        if (ev->event_id == MPV_EVENT_NONE) break;
        switch (ev->event_id) {
            case MPV_EVENT_PROPERTY_CHANGE: {
                auto* prop = static_cast<mpv_event_property*>(ev->data);
                if (ev->reply_userdata >= 1000) {
                    auto it = observers_.find(ev->reply_userdata);
                    if (it != observers_.end()) it->second(*prop);
                } else {
                    changes |= OnProperty(prop, ev->reply_userdata);
                }
                break;
            }
            case MPV_EVENT_START_FILE: {
                FinishTimelineSeek();
                scrub_ = {};
                settledSerial_ = 0;
                state_.startAt = 0;
                mpvLogLines_ = 0;
                // Another file before the fade began (mpv went on by itself): the plan is void.
                if (crossfader_ && !crossfader_->Switched()) CancelCrossfade();
                // Forget the previous file's size, so window fitting waits for this one's.
                state_.videoW = state_.videoH = 0;
                state_.videoFps = 0;
                changes |= kChangeVideoSize;
                // mpv went on to the queued file by itself.
                const auto* start = static_cast<const mpv_event_start_file*>(ev->data);
                const auto it = std::find_if(appended_.begin(), appended_.end(), [start](const auto& e) {
                    return start && e.first == start->playlist_entry_id;
                });
                // A file that failed right before: mpv skipped it on its own (the UI says so).
                state_.skippedPath = it != appended_.end() && !state_.failedPath.empty() ? state_.failedPath
                                                                                          : std::wstring();
                if (it != appended_.end()) startedPath_ = it->second;
                if (it != appended_.end()) {
                    advancedDuration_ = endedDuration_;
                    advancedPath_ = it->second;
                    // Also when this was not the latest entry: App queues the next one anew.
                    queuedNext_.clear();
                    queuedEntry_ = 0;
                    appended_.clear();
                    ++queueGen_;
                    changes |= kChangeAdvance;
                }
                break;
            }
            case MPV_EVENT_COMMAND_REPLY:
                if (ev->reply_userdata == kSeekReply + seekId_ && state_.seekTarget >= 0) {
                    seekStep_ = SeekStep::Queued;
                    if (ev->error < 0) {
                        FinishTimelineSeek();
                        changes |= kChangeSeek | kChangeTime;
                    }
                }
                if (const auto shot = shots_.find(ev->reply_userdata); shot != shots_.end()) {
                    const auto done = std::move(shot->second);
                    shots_.erase(shot);
                    done(ev->error >= 0);
                }
                if (ev->reply_userdata == kAppendReply + queueGen_ && ev->error >= 0 && !queuedNext_.empty()) {
                    const auto* cmd = static_cast<const mpv_event_command*>(ev->data);
                    queuedEntry_ = cmd ? NodeInt(MapGet(cmd->result, "playlist_entry_id")) : 0;
                    if (queuedEntry_ > 0) {
                        if (appended_.size() >= 8) appended_.erase(appended_.begin());
                        appended_.emplace_back(queuedEntry_, queuedNext_);
                    }
                }
                break;
            case MPV_EVENT_GET_PROPERTY_REPLY:
                // The list as mpv had it after the file loaded: a track-list change event may still
                // be on its way, and none comes when the list equals the previous file's.
                if (ev->reply_userdata == kTracksReply + state_.loadSerial && ev->error >= 0) {
                    changes |= OnProperty(static_cast<mpv_event_property*>(ev->data), kPropTrackList);
                    tracksSerial_ = state_.loadSerial;
                }
                if (const uint64_t i = ev->reply_userdata - (kInfoReply + state_.loadSerial * 8);
                    i < std::size(kInfoProps) && infoLeft_ > 0) {
                    // A property the file lacks (a live stream's duration) reads as none.
                    mpv_event_property none{kInfoProps[i].name, MPV_FORMAT_NONE, nullptr};
                    changes |= OnProperty(ev->error >= 0 && ev->data ? static_cast<mpv_event_property*>(ev->data) : &none,
                                          kInfoProps[i].id);
                    if (--infoLeft_ == 0) {
                        infoSerial_ = state_.loadSerial;
                        changes |= kChangeSettled | kChangeMeta;
                    }
                }
                if (ev->reply_userdata == kLandedReply && ev->error >= 0) {
                    const double landed = *static_cast<double*>(static_cast<mpv_event_property*>(ev->data)->data);
                    scrub_.Landed(keyTarget_ - landed);
                }
                if (ev->reply_userdata == kAfReply) {
                    // The passthrough fallback dropped the audio filters: set them again, then seek.
                    const auto* p = ev->error >= 0 ? static_cast<const mpv_event_property*>(ev->data) : nullptr;
                    const char* af = p && p->format == MPV_FORMAT_STRING ? *static_cast<char**>(p->data) : nullptr;
                    if (af && *af) {
                        const std::string chain = af;
                        SetString("af", "");
                        SetString("af", chain);
                    }
                    Cmd({"seek", "0", "relative+exact"});
                }
                break;
            case MPV_EVENT_FILE_LOADED:
                Trace("file loaded");
                state_.fileLoaded = true;
                ++state_.loadSerial;
                settledSerial_ = state_.loadSerial;
                holdResume_ = false;
                loadedPath_ = startedPath_;
                if ((confirmTracks || remote_) && getAsync_)
                    getAsync_(mpv_, kTracksReply + state_.loadSerial, "track-list", MPV_FORMAT_NODE);
                state_.eof = false;
                endReported_ = false;
                state_.lastError.clear();
                state_.failedPath.clear();
                changes |= kChangeFile | kChangeState;
                break;
            case MPV_EVENT_SEEK:
                // The restart of an earlier seek can come after the reply to the latest one.
                if (seekStep_ == SeekStep::Queued) seekStep_ = SeekStep::Running;
                break;
            case MPV_EVENT_PLAYBACK_RESTART:
                if (seekStep_ == SeekStep::Running) {
                    seekStep_ = SeekStep::None;
                    state_.position = sentTarget_;  // mpv's own time-pos comes a moment later
                    const double now = Seconds();
                    scrub_.Took(sentExact_, now - seekSentAt_);
                    if (!sentExact_ && getAsync_) {
                        keyTarget_ = sentTarget_;
                        getAsync_(mpv_, kLandedReply, "time-pos", MPV_FORMAT_DOUBLE);
                    }
                    // The pointer moved on meanwhile, or it rests on a keyframe: the next one.
                    const bool refine = timelineExact_ && !sentExact_ && (!scrubbing_ || scrub_.Resting(now));
                    if (state_.seekTarget != sentTarget_ || refine)
                        SendTimelineSeek(timelineExact_ && (!scrubbing_ || scrub_.Exact(now)));
                    else if (!scrubbing_)
                        FinishTimelineSeek();
                    changes |= state_.seekTarget < 0 ? kChangeSeek | kChangeTime : kChangeTime;
                }
                if (state_.fileLoaded && state_.shownSerial != state_.loadSerial) {
                    Trace("playback started");
                    state_.shownSerial = state_.loadSerial;
                    ReadFileInfo();
                    changes |= kChangeState;
                }
                break;
            case MPV_EVENT_LOG_MESSAGE: {
                // On a device without passthrough mpv falls back to decoding the track, but then never
                // restarts playback: the picture stays on its first frame until a seek. Seek in place.
                // The audio filters failed on the undecoded data and mpv dropped them; set them again.
                // The fallback itself is logged at verbose level, which makes every mpv module format its
                // verbose lines (+2% of a core at 1080p), so wait for the error just before it instead.
                // mpv falls back in the same call, before it reads these commands.
                const auto* m = static_cast<const mpv_event_log_message*>(ev->data);
                // A broken file can repeat a warning every frame: 50 lines per file are enough.
                if (++mpvLogLines_ <= 50) {
                    std::string text = m->text;
                    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
                    Log(std::string("mpv [") + m->prefix + "] " + m->level + ": " + text);
                    if (mpvLogLines_ == 50) Log("mpv: further messages for this file are not logged");
                }
                if (spdif_ && std::strcmp(m->prefix, "ao") == 0 &&
                    std::strncmp(m->text, "Failed to initialize audio driver", 33) == 0) {
                    Trace("passthrough unsupported, audio decoded instead");
                    // Read async (a sync read waits on mpv's core): the reply sets "af" again and seeks.
                    if (getAsync_)
                        getAsync_(mpv_, kAfReply, "af", MPV_FORMAT_STRING);
                    else
                        Cmd({"seek", "0", "relative+exact"});
                }
                break;
            }
            case MPV_EVENT_END_FILE: {
                FinishTimelineSeek();
                auto* end = static_cast<mpv_event_end_file*>(ev->data);
                // Property changes come after queued events, so the duration is still this
                // file's; by START_FILE of the next one it can already be gone.
                endedDuration_ = state_.duration;
                settledSerial_ = 0;
                if (end->reason == MPV_END_FILE_REASON_ERROR) {
                    state_.lastError = Utf8ToWide(api_.mpv_error_string(end->error));
                    state_.failedPath = startedPath_;
                    // Redacted first: after the last "/" of "rtsp://user:password@camera" stands the password.
                    std::string name = RedactSecrets(WideToUtf8(startedPath_));
                    if (const size_t slash = name.find_last_of("\\/"); slash != std::string::npos) name.erase(0, slash + 1);
                    Log("playback error: " + WideToUtf8(state_.lastError) + " (" + name + ")");
                    // The previous file's "loaded" must not outlive it: opened after a playing file,
                    // the path change would otherwise count as a load and clear the error at once.
                    state_.fileLoaded = false;
                    changes |= kChangeError | kChangeState;
                }
                break;
            }
            default:
                break;
        }
    }
    changes |= std::exchange(remoteChanges_, 0u);
    if (changes & (kChangeTime | kChangeState)) CheckCrossfade();
    return changes;
}

unsigned Player::OnProperty(const mpv_event_property* prop, uint64_t id) {
    const bool has = prop->format != MPV_FORMAT_NONE && prop->data;
    auto dbl = [&] { return has ? *static_cast<double*>(prop->data) : 0.0; };
    auto flag = [&] { return has && *static_cast<int*>(prop->data) != 0; };
    auto str = [&] { return has ? Utf8ToWide(*static_cast<char**>(prop->data)) : std::wstring(); };
    auto i64 = [&] { return has ? *static_cast<int64_t*>(prop->data) : int64_t{0}; };
    auto node = [&]() -> const mpv_node* {
        return has && prop->format == MPV_FORMAT_NODE ? static_cast<mpv_node*>(prop->data) : nullptr;
    };

    switch (id) {
        case kPropTimePos:
            if (RemoteShown()) return 0;
            state_.position = dbl();
            return kChangeTime;
        case kPropDuration: state_.duration = dbl(); return kChangeTime;
        case kPropPause:
            if (seekHold_ || remote_) return 0;  // internal pause, no play-button flash
            state_.paused = flag();
            if (!state_.paused) holdResume_ = false;
            SyncCrossfade();
            return kChangeState | CheckEnded();
        case kPropVolume:
            if (remote_) return 0;
            state_.volume = has ? dbl() : 100.0;
            // Volume 0 from anywhere (the startup volume, a setting) becomes the tap's stand-in.
            if (has && state_.volume <= 0 && signalTap_) SetDouble("volume", kTapVolume);
            if (state_.volume < kTapVolume * 10) state_.volume = 0;  // SetSignalTap's stand-in for 0
            SyncCrossfade();
            return kChangeVolume;
        case kPropMute:
            if (remote_) return 0;
            state_.mute = flag();
            SyncCrossfade();
            return kChangeVolume;
        case kPropTitle: state_.title = str(); return kChangeMeta;
        case kPropPath: state_.path = anim::PlainPath(str()); return kChangeFile;
        case kPropStart: state_.startAt = has ? std::atof(*static_cast<char**>(prop->data)) : 0.0; return 0;
        case kPropIdle:
            state_.idle = flag();
            if (state_.idle) {
                state_.fileLoaded = false;
                state_.position = state_.duration = 0;
                state_.videoFps = 0;
                const bool hadChapters = !state_.chapters.empty();
                state_.chapters.clear();
                if (hadChapters) return kChangeState | kChangeChapters | kChangeChapterList;
            }
            return kChangeState;
        case kPropWidth: state_.videoW = i64(); return kChangeVideoSize;
        case kPropHeight: state_.videoH = i64(); return kChangeVideoSize;
        case kPropContainerFps: state_.videoFps = dbl(); return kChangeVideoSize;
        case kPropSpeed: state_.speed = has ? dbl() : 1.0; SyncCrossfade(); return kChangeState;
        case kPropEof:
            if (RemoteShown()) return 0;
            state_.eof = flag();
            return kChangeState | CheckEnded();
        case kPropSeekable: state_.seekable = !has || flag(); return kChangeState;
        case kPropPausedForCache:
            if (RemoteShown()) return 0;
            state_.buffering = flag();
            return kChangeState;
        case kPropBuffering: state_.bufferPercent = dbl(); return kChangeState;
        case kPropCacheTime: state_.cacheTime = dbl(); return kChangeTime;
        case kPropChapter:
            if (RemoteShown()) return 0;
            state_.chapter = has ? i64() : -1;
            return kChangeChapters;
        case kPropHwdec: state_.hwdec = str(); return kChangeState;
        case kPropVolumeMax: volumeMax_ = has ? dbl() : 100.0; return 0;
        case kPropSpdif: {
            spdif_ = has && !str().empty();  // see MPV_EVENT_LOG_MESSAGE
            return 0;
        }
        case kPropAbLoopA:
        case kPropAbLoopB:
            // A loop that reaches into the fade would be cut by the move to the next song.
            abLoop_[id - kPropAbLoopA] = has && str() != L"no";
            if (abLoop_[id - kPropAbLoopA]) CancelCrossfade();
            return 0;
        case kPropGamma: {
            const std::wstring g = str();
            state_.hdr = g == L"pq" || g == L"hlg";
            return kChangeState;
        }
        case kPropChapterList: {
            state_.chapters.clear();
            if (const mpv_node* n = node(); n && n->format == MPV_FORMAT_NODE_ARRAY) {
                state_.chapters.reserve(static_cast<size_t>(n->u.list->num));
                for (int i = 0; i < n->u.list->num; ++i) {
                    const mpv_node& c = n->u.list->values[i];
                    state_.chapters.push_back({NodeString(MapGet(c, "title")), NodeDouble(MapGet(c, "time"))});
                }
            }
            return kChangeChapters | kChangeChapterList;
        }
        case kPropMetadata: {
            state_.artist.clear();
            state_.album.clear();
            state_.lyricsTags.clear();
            if (const mpv_node* n = node()) {
                state_.artist = NodeString(MapGet(*n, "artist"));
                if (state_.artist.empty()) state_.artist = NodeString(MapGet(*n, "album_artist"));
                state_.album = NodeString(MapGet(*n, "album"));
                // Kept here, so the music view never reads the tags one by one from mpv.
                for (int i = 0; n->format == MPV_FORMAT_NODE_MAP && i < n->u.list->num; ++i)
                    if (app::IsLyricsTag(n->u.list->keys[i]))
                        state_.lyricsTags.push_back(NodeString(&n->u.list->values[i]));
            }
            return kChangeMeta;
        }
        case kPropTrackList: {
            state_.tracks.clear();
            state_.hasVideo = false;
            if (const mpv_node* n = node(); n && n->format == MPV_FORMAT_NODE_ARRAY) {
                for (int i = 0; i < n->u.list->num; ++i) {
                    const mpv_node& t = n->u.list->values[i];
                    Track track;
                    track.id = NodeInt(MapGet(t, "id"));
                    track.type = NodeString(MapGet(t, "type"));
                    track.title = NodeString(MapGet(t, "title"));
                    track.lang = NodeString(MapGet(t, "lang"));
                    track.codec = NodeString(MapGet(t, "codec"));
                    if (track.type == L"video") {
                        track.codecProfile = NodeString(MapGet(t, "codec-profile"));
                        track.dolbyVisionProfile = static_cast<int>(NodeInt(MapGet(t, "dolby-vision-profile")));
                    }
                    track.channels = static_cast<int>(NodeInt(MapGet(t, "demux-channel-count")));
                    track.selected = NodeFlag(MapGet(t, "selected"));
                    track.external = NodeFlag(MapGet(t, "external"));
                    track.isDefault = NodeFlag(MapGet(t, "default"));
                    track.file = NodeString(MapGet(t, "external-filename"));
                    if (track.type == L"video" && !NodeFlag(MapGet(t, "albumart"))) state_.hasVideo = true;
                    state_.tracks.push_back(std::move(track));
                }
            }
            return kChangeTracks;
        }
        default:
            return 0;
    }
}

void Player::ReadFileInfo() {
    infoSerial_ = 0;
    if (!getAsync_) {
        infoSerial_ = state_.loadSerial;
        return;
    }
    infoLeft_ = std::size(kInfoProps);
    for (size_t i = 0; i < std::size(kInfoProps); ++i)
        getAsync_(mpv_, kInfoReply + state_.loadSerial * 8 + i, kInfoProps[i].name, kInfoProps[i].format);
}

// Commands from the UI thread are async: mpv's video window is a child of our
// window, so a synchronous call that waits on mpv's VO thread could deadlock.
void Player::Cmd(std::initializer_list<const char*> args) {
    if (!mpv_) return;
    const char* argv[10] = {};
    size_t n = 0;
    for (const char* a : args)
        if (n < std::size(argv) - 1) argv[n++] = a;
    api_.mpv_command_async(mpv_, 0, argv);
}

void Player::Command(const std::vector<std::string>& args) {
    if (!mpv_ || args.empty()) return;
    std::vector<const char*> argv;
    for (const std::string& a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    api_.mpv_command_async(mpv_, 0, argv.data());
}

void Player::SetDouble(const char* name, double value) {
    if (mpv_) api_.mpv_set_property_async(mpv_, 0, name, MPV_FORMAT_DOUBLE, &value);
}

void Player::SetString(const char* name, const std::string& value) {
    if (!mpv_) return;
    const char* v = value.c_str();
    api_.mpv_set_property_async(mpv_, 0, name, MPV_FORMAT_STRING, &v);
}

void Player::SetProperty(const char* name, double value) {
    SetDouble(name, value);
}

void Player::SetProperty(const char* name, bool value) {
    if (!mpv_) return;
    int flag = value ? 1 : 0;
    api_.mpv_set_property_async(mpv_, 0, name, MPV_FORMAT_FLAG, &flag);
}

void Player::SetProperty(const char* name, const std::string& value) {
    CountTrackChoice(name);
    ApplySetting(name, value);
}

void Player::ApplySetting(const std::string& name, const std::string& value) {
    if (CrossfadeOption(name, value)) return;
    if (name == "log-file") {
        if (state_.ready) SetLogFile(value);
        return;
    }
    // The colorist's grade maps these on every change of a wheel or a curve: an unchanged list would
    // make mpv reload the shaders for nothing.
    if (name == "glsl-shaders" || name == "glsl-shader-opts") {
        std::string& last = shaderValues_[name];
        if (last == value) return;
        last = value;
    }
    SetString(name.c_str(), value);
}

std::string Player::GetPropertyString(const char* name) {
    if (!mpv_) return {};
    char* v = nullptr;
    if (api_.mpv_get_property(mpv_, name, MPV_FORMAT_STRING, &v) < 0 || !v) return {};
    std::string out = v;
    api_.mpv_free(v);
    return out;
}

uint64_t Player::Observe(const char* name, mpv_format format, PropertyCallback cb) {
    if (!mpv_) return 0;
    const uint64_t id = nextObserver_++;
    observers_[id] = std::move(cb);
    api_.mpv_observe_property(mpv_, id, name, format);
    return id;
}

void Player::Unobserve(uint64_t id) {
    if (!mpv_ || !id) return;
    api_.mpv_unobserve_property(mpv_, id);
    observers_.erase(id);
}

void Player::Open(const std::wstring& path) {
    ++touches_;
    FinishTimelineSeek();
    CancelCrossfade();
    if (beforeLeave) beforeLeave();
    settledSerial_ = 0;
    if (state_.fileLoaded) SaveWatchLater();
    // "replace" clears mpv's playlist, the queued next file included.
    queuedNext_.clear();
    queuedEntry_ = 0;
    appended_.clear();
    ++queueGen_;
    startedPath_ = path;
    // libmpv takes a path over 260 characters only in its "\\?\" form (State().path reads it back plain).
    const std::string utf8 = WideToUtf8(anim::MpvPath(path));
    std::string opts = LoadfileOptions(path);
    if (const double at = std::exchange(startNextAt, -1.0); at >= 0)
        opts += (opts.empty() ? "" : ",") + std::string("resume-playback=no,start=") + json::FormatNumber(at);
    if (opts.empty())
        Cmd({"loadfile", utf8.c_str(), "replace"});
    else
        Cmd({"loadfile", utf8.c_str(), "replace", "-1", opts.c_str()});
}

std::string Player::LoadfileOptions(const std::wstring& path) const {
    std::string opts = fileOptions && !path.empty() ? fileOptions(path) : std::string();
    // mpv does not know a torrent stream is a network one: with its cache on, reads that wait for
    // peers don't stall playback, and the seek bar shows what is buffered. After a stall it waits
    // for 5 s of video, not 1: a swarm slower than the video then stops it now and then instead
    // of every couple of seconds. The torrent engine already holds the pieces in memory, so mpv's
    // own cache stays small (by default another 150 MiB ahead and 50 MiB behind).
    if (torrent::IsStreamUrl(path)) {
        if (!opts.empty()) opts += ',';
        opts += "cache=yes,cache-pause-wait=5,demuxer-max-bytes=48MiB,demuxer-max-back-bytes=8MiB";
        if (const std::string subs = TorrentSubtitles(path); !subs.empty()) opts += "," + subs;
    }
    // A camera (App::OpenCamera): what it sees now, not what it saw a second ago. DirectShow's own buffer
    // of 3 MB is less than one raw 1080p frame.
    constexpr std::wstring_view kCamera = L"av://dshow:video=";
    if (path.rfind(kCamera, 0) == 0) {
        const std::string name = WideToUtf8(path.substr(kCamera.size()));
        opts += std::string(opts.empty() ? "" : ",") +
                "cache=no,cache-pause=no,untimed=yes,demuxer-readahead-secs=0,demuxer-lavf-o=rtbufsize=64M,"
                "force-media-title=%" + std::to_string(name.size()) + "%" + name;
    }
    // Songs always start from the top, also when an older Moonbow saved a position for them. Long
    // audio starts where the history left it (mpv's watch-later can't tell a song from a podcast
    // before the file is open).
    if (IsMusic(path)) {
        opts += opts.empty() ? "resume-playback=no" : ",resume-playback=no";
        const double at = audioResumeAt ? audioResumeAt(path) : 0;
        if (at >= 1) opts += ",start=" + std::to_string(static_cast<long long>(at));
    }
    // A vector animation lasts seconds and is made to repeat. Its frames come uncompressed: a short read-ahead.
    if (library::IsAnimationPath(path)) {
        const std::string name = WideToUtf8(FileNameOf(path));
        opts += std::string(opts.empty() ? "" : ",") +
                "resume-playback=no,loop-file=inf,demuxer-max-bytes=48MiB,demuxer-max-back-bytes=0,"
                "force-media-title=%" + std::to_string(name.size()) + "%" + name;
    } else if (loopFiles && !IsMusic(path)) {  // a song between the pictures plays once and the queue goes on
        opts += opts.empty() ? "loop-file=inf" : ",loop-file=inf";
    }
    return opts;
}

// Positions are remembered for videos only: a three-minute song is heard again from its start.
bool Player::IsMusic(const std::wstring& path) {
    return library::KindOf(path) == library::MediaKind::Audio;
}
bool Player::StartsOver(const std::wstring& path) {
    return IsMusic(path) || library::IsAnimationPath(path);
}

void Player::Stop() {
    ++touches_;
    FinishTimelineSeek();
    CancelCrossfade();
    if (beforeLeave) beforeLeave();
    settledSerial_ = 0;
    if (state_.fileLoaded) SaveWatchLater();
    queuedNext_.clear();
    queuedEntry_ = 0;
    appended_.clear();
    ++queueGen_;
    Cmd({"stop"});
}

void Player::QueueNext(const std::wstring& path) {
    if (!mpv_ || path == queuedNext_) return;
    // The fade about to start was planned for the file queued before.
    if (crossfader_ && !crossfader_->Switched()) CancelCrossfade();
    queuedNext_ = path;
    queuedEntry_ = 0;
    ++queueGen_;
    // Everything but the playing entry: the file queued before, or the one that just ended.
    Cmd({"playlist-clear"});
    if (path.empty()) return;
    const std::string utf8 = WideToUtf8(anim::MpvPath(path));
    const std::string opts = LoadfileOptions(path);
    const char* argv[] = {"loadfile", utf8.c_str(), "append", opts.empty() ? nullptr : "-1", opts.c_str(), nullptr};
    api_.mpv_command_async(mpv_, kAppendReply + queueGen_, argv);
}

void Player::RequeueNext() {
    const std::wstring path = queuedNext_;
    if (path.empty()) return;
    queuedNext_.clear();
    QueueNext(path);
}

void Player::ForgetPosition(const std::wstring& path) {
    if (path.empty()) return;
    const std::string utf8 = WideToUtf8(anim::MpvPath(path));  // the name loadfile got
    Cmd({"delete-watch-later-config", utf8.c_str()});
}

std::string Player::CopyBackHwdec(const std::string& hwdec) {
    std::string out;
    size_t start = 0;
    while (start <= hwdec.size()) {
        size_t comma = hwdec.find(',', start);
        if (comma == std::string::npos) comma = hwdec.size();
        std::string api = hwdec.substr(start, comma - start);
        start = comma + 1;
        if (api.empty()) continue;
        if (api == "no" || api == "yes") {
            if (api == "yes") api = "auto-copy";
        } else if (api.rfind("auto", 0) == 0) {
            api = "auto-copy";
        } else if (api.size() < 5 || api.compare(api.size() - 5, 5, "-copy") != 0) {
            api += "-copy";
        }
        if (("," + out + ",").find("," + api + ",") == std::string::npos) out += (out.empty() ? "" : ",") + api;
    }
    return out.empty() ? hwdec : out;
}

void Player::TogglePause() {
    if (seekHold_) return SetPause(!state_.paused);
    ++touches_;
    if (!state_.fileLoaded) return;
    // Play after Stop continues where Stop was pressed: Stop shows 0:00 but loses nothing.
    if (holdResume_ && state_.paused && stopPos_ >= 1) {
        SeekAbsolute(stopPos_, true);
        SetPause(false);
        return;
    }
    if (remote_) return SetPause(!state_.paused);
    if (state_.eof && state_.paused) Cmd({"seek", "0", "absolute"});
    Cmd({"cycle", "pause"});
}

void Player::SetPause(bool paused) {
    ++touches_;
    if (remote_) {
        state_.paused = paused;
        if (!paused) state_.eof = holdResume_ = false;
        remoteChanges_ |= kChangeState;
        if (startedPath_ == loadedPath_) remote_->OnPause(paused);  // else another file is on its way: it says how it begins
        return;
    }
    if (seekHold_) {
        // A key press, audio focus change or unplugged headset wins over auto-resume.
        state_.paused = paused;
        return;
    }
    SetProperty("pause", paused);
}

void Player::StopAtStart() {
    if (!state_.fileLoaded) return;
    SaveWatchLater();
    stopPos_ = state_.position;
    SetPause(true);
    SeekAbsolute(0, true);
    holdResume_ = true;
}

void Player::SeekAbsolute(double seconds, bool exact) {
    ++touches_;
    FinishTimelineSeek();
    if (!state_.fileLoaded) return;
    holdResume_ = false;
    if (remote_) return SeekRemote(seconds);
    CancelCrossfade();
    std::string pos = std::to_string(seconds < 0 ? 0 : seconds);
    Cmd({"seek", pos.c_str(), exact ? "absolute+exact" : "absolute+keyframes"});
    if (onSeek) onSeek(seconds, exact);
}

void Player::SeekTimeline(double seconds, bool exact, bool scrubbing) {
    if (!mpv_ || !FileSettled() || !state_.seekable || !(state_.duration > 0)) return FinishTimelineSeek();
    ++touches_;
    holdResume_ = false;
    CancelCrossfade();
    // Click feedback is immediate, even if a long GOP is still decoding. Only
    // the most recent request can hand the playhead back to mpv on restart.
    state_.seekTarget = std::clamp(seconds, 0.0, state_.duration);
    if (remote_) {  // the TV goes there when the button is let go
        if (!scrubbing) SeekRemote(std::exchange(state_.seekTarget, -1.0));
        return;
    }
    timelineExact_ = exact;
    scrubbing_ = scrubbing;
    const double now = Seconds();
    if (!seekHold_) {
        // Silent and still from the press until the release has landed; mpv takes commands in order.
        seekHold_ = true;
        if (!state_.paused) SetProperty("pause", true);
        scrub_.Press(now, state_.seekTarget);
    } else {
        scrub_.Move(now, state_.seekTarget);
    }
    const bool fine = exact && (!scrubbing || scrub_.Exact(now));
    if (state_.seekTarget == sentTarget_ && (sentExact_ || !fine)) {
        if (seekStep_ == SeekStep::None && !scrubbing) FinishTimelineSeek();  // let go where it stands
        return;
    }
    // One seek at a time while the button is down: the next one starts where the pointer is when
    // this one's frame is up. Newer seeks cut off older ones in mpv, and the picture would freeze
    // until the hand stops. Out at once: the release, the first keyframe when the hand speeds up
    // (mpv drops an exact seek for it), and a move when mpv is stuck.
    if (scrubbing && seekStep_ != SeekStep::None && now - seekSentAt_ < 1 && (fine || !sentExact_)) return;
    SendTimelineSeek(fine);
}

void Player::FinishTimelineSeek() {
    state_.seekTarget = sentTarget_ = -1;
    seekStep_ = SeekStep::None;
    scrubbing_ = false;
    if (seekHold_) {
        seekHold_ = false;
        if (!state_.paused) SetProperty("pause", false);
    }
}

void Player::SendTimelineSeek(bool exact) {
    seekStep_ = SeekStep::Sent;
    sentTarget_ = state_.seekTarget;
    sentExact_ = exact;
    seekSentAt_ = Seconds();
    const std::string pos = std::to_string(sentTarget_);
    const char* args[] = {"seek", pos.c_str(), sentExact_ ? "absolute+exact" : "absolute+keyframes", nullptr};
    if (api_.mpv_command_async(mpv_, kSeekReply + ++seekId_, args) < 0) FinishTimelineSeek();
    else if (onSeek) onSeek(sentTarget_, exact);
}

void Player::SeekRelative(double seconds) {
    ++touches_;
    FinishTimelineSeek();
    if (!state_.fileLoaded) return;
    holdResume_ = false;
    if (remote_) return SeekRemote(state_.position + seconds);
    CancelCrossfade();
    std::string delta = std::to_string(seconds);
    // No "+exact": the precision is the "Seek precisely" setting (hr-seek). With it off a step
    // lands on a keyframe, about twice as fast; forcing "exact" here made the setting do nothing.
    Cmd({"seek", delta.c_str(), "relative"});
    if (onSeek) onSeek(state_.position + seconds, true);
}

void Player::SeekChapter(int delta) {
    ++touches_;
    FinishTimelineSeek();
    if (!state_.fileLoaded || state_.chapters.empty()) return;
    holdResume_ = false;
    if (remote_) {
        const int64_t last = static_cast<int64_t>(state_.chapters.size()) - 1, to = state_.chapter + delta;
        if (to <= last) SeekRemote(to < 0 ? 0 : state_.chapters[static_cast<size_t>(to)].time);
        return;
    }
    CancelCrossfade();
    std::string d = std::to_string(delta);
    Cmd({"add", "chapter", d.c_str()});
}

void Player::FrameStep(bool back) {
    ++touches_;
    FinishTimelineSeek();
    if (!state_.fileLoaded || remote_) return;
    CancelCrossfade();
    Cmd({back ? "frame-back-step" : "frame-step"});
    if (onSeek && state_.videoFps > 0) onSeek(state_.position + (back ? -1 : 1) / state_.videoFps, true);
}

void Player::SetVolume(double volume) {
    if (volume < 0) volume = 0;
    if (volume > volumeMax_) volume = volumeMax_;  // audio.maxVolume
    if (remote_) {
        state_.volume = std::min(volume, 100.0);
        state_.mute = false;
        remoteChanges_ |= kChangeVolume;
        remote_->OnVolume(state_.volume);
        return;
    }
    state_.volume = volume;  // optimistic, so repeated wheel steps accumulate
    SetDouble("volume", MpvVolume(volume));
}

void Player::SetMute(bool mute) {
    state_.mute = mute;
    if (remote_) {
        remoteChanges_ |= kChangeVolume;
        remote_->OnVolume(mute ? 0 : state_.volume);
        return;
    }
    SetProperty("mute", mute);
}

void Player::ToggleMute() {
    SetMute(!state_.mute);
}

void Player::SetRemote(Remote* remote) {
    if (remote == remote_) return;
    FinishTimelineSeek();
    CancelCrossfade();
    if (remote) {
        ownVolume_ = state_.volume, ownMute_ = state_.mute;
        remote_ = remote;
        SetProperty("pause", true);  // State().paused stays what the person wants
        if (getAsync_ && state_.fileLoaded) getAsync_(mpv_, kTracksReply + state_.loadSerial, "track-list", MPV_FORMAT_NODE);
        return;
    }
    const bool shown = RemoteShown();
    remote_ = nullptr;
    remoteSerial_ = 0;
    state_.volume = ownVolume_, state_.mute = ownMute_;
    state_.buffering = false;
    remoteChanges_ |= kChangeState | kChangeVolume | kChangeTime;
    if (!state_.fileLoaded) return;
    if (shown && !state_.eof) Cmd({"seek", std::to_string(state_.position).c_str(), "absolute+exact"});
    if (!state_.eof) SetProperty("pause", state_.paused);
}

void Player::SeekRemote(double seconds) {
    if (state_.duration > 0) seconds = std::min(seconds, state_.duration);
    state_.position = std::max(0.0, seconds);
    state_.eof = false;
    remoteChanges_ |= kChangeSeek | kChangeTime;
    remote_->OnSeek(state_.position);
}

void Player::ShowRemote(const RemoteState& r) {
    if (!remote_) return;
    auto set = [this](auto& value, auto now, unsigned change) {
        if (value == now) return;
        value = now;
        remoteChanges_ |= change;
    };
    if (r.volume >= 0 && !(state_.mute && r.volume == 0)) {
        set(state_.volume, std::round(r.volume), kChangeVolume);
        set(state_.mute, false, kChangeVolume);
    }
    if (!state_.fileLoaded) return;
    remoteSerial_ = state_.loadSerial;
    set(state_.paused, r.paused, kChangeState);
    set(state_.buffering, r.buffering, kChangeState);
    set(state_.position, r.position, kChangeTime);
    if (r.ended && !state_.eof) state_.eof = true, remoteChanges_ |= kChangeState | kChangeEnd;
    if (!state_.chapters.empty()) {
        int64_t chapter = -1;
        for (const Chapter& c : state_.chapters) chapter += c.time <= state_.position + 0.01;
        set(state_.chapter, chapter, kChangeChapters);
    }
    // mpv follows in steps: its resume point stays close, and the frame under the card is the scene that plays.
    if (std::abs(state_.position - followedTo_) > 15 && !state_.eof) {
        followedTo_ = state_.position;
        Cmd({"seek", std::to_string(followedTo_).c_str(), "absolute+keyframes"});
    }
}

void Player::SetSpeed(double speed) {
    if (remote_) return;  // TVs play at their own
    if (speed < 0.1) speed = 0.1;
    if (speed > 8.0) speed = 8.0;
    state_.speed = speed;
    SetDouble("speed", speed);
}

void Player::CountTrackChoice(const char* prop) {
    const std::string_view p = prop;
    if (p == "aid") ++trackChoices_[0];
    if (p == "sid") ++trackChoices_[1];
    if (p == "secondary-sid") ++trackChoices_[2];
    if (onTrackChoice && (p == "aid" || p == "sid" || p == "secondary-sid")) onTrackChoice(prop);
}

void Player::SetTrack(const char* prop, int64_t id, bool quiet) {
    if (!quiet) CountTrackChoice(prop);
    SetString(prop, id > 0 ? std::to_string(id) : "no");
}

void Player::CycleTrack(const char* prop) {
    CountTrackChoice(prop);
    Cmd({"cycle", prop});
}

void Player::AddSubtitle(const std::wstring& path, bool quiet) {
    if (!quiet) CountTrackChoice("sid");
    const std::string p = WideToUtf8(library::LongPath(path));
    Cmd({"sub-add", p.c_str(), "select"});
}

void Player::AddAudio(const std::wstring& path, bool quiet) {
    if (!quiet) CountTrackChoice("aid");
    const std::string p = WideToUtf8(library::LongPath(path));
    Cmd({"audio-add", p.c_str(), "select"});
}

void Player::Screenshot(const std::wstring& file, bool withSubtitles, std::function<void(bool)> done) {
    if (!state_.fileLoaded || !mpv_) return;
    const char* mode = withSubtitles ? "subtitles" : "video";
    const std::string f = WideToUtf8(file);
    const char* shot[] = {"screenshot", mode, nullptr};
    const char* toFile[] = {"screenshot-to-file", f.c_str(), mode, nullptr};
    const uint64_t reply = done ? kShotReply + ++nextShot_ : 0;
    if (done) shots_[reply] = std::move(done);
    // A scopes' frame grab sets mpv's screenshot options for itself: let it put them back first
    // (at most one grab, tens of milliseconds; its analysis runs unlocked). mpv then runs this
    // before the next grab's changes.
    std::lock_guard serial(grabSerial_);
    api_.mpv_command_async(mpv_, reply, file.empty() ? shot : toFile);
}

void Player::SetRecording(const std::wstring& file) {
    SetString("stream-record", WideToUtf8(file));
}

// eof-reached is not yet the end that was heard. With gapless-audio mpv reports it as soon as the
// last audio is handed to the sound device and lets the device play it out (player/audio.c): some
// 50-250 ms of sound are still to come, more with a long audio buffer. A seek or another file
// then (Repeat One, the next file in the folder, the next episode) drops that audio: the song's
// last note, the video's last word. keep-open pauses once the device has played everything
// (ao_drain), so the end is eof-reached plus that pause. A next file in mpv's playlist is played
// by mpv itself without a cut: App's end handling then does nothing, so that end is not waited for.
unsigned Player::CheckEnded() {
    if (!state_.eof) {
        endReported_ = false;
        return 0;
    }
    if (endReported_ || !(state_.paused || HasQueuedNext())) return 0;
    endReported_ = true;
    return kChangeEnd;
}

// A file that was (nearly) finished starts from the beginning next time, the
// way mpv and MPC-HC treat it.
bool Player::NearEnd() const {
    if (state_.eof) return true;
    if (state_.duration <= 0) return false;
    return state_.position >= state_.duration - std::max(5.0, state_.duration * 0.05);
}

void Player::SaveWatchLater() {
    if (!state_.fileLoaded || holdResume_) return;
    if (NearEnd() || StartsOver(state_.path))
        Cmd({"delete-watch-later-config"});
    else if (rememberPosition)
        Cmd({"write-watch-later-config"});
}

bool Player::GrabFrame(GrabMode mode, bool deep, const FrameUse& use) {
    std::shared_lock lock(grabLock_);
    mpv_handle* mpv = grabMpv_.load();
    if (!mpv || !commandNode_ || !freeNode_) return false;
    std::unique_lock serial(grabSerial_);
    // mpv's screenshot options decide what the grab is (player/screenshot.c): with a format that can
    // carry a colour space (PNG, tagged) the GPU renders the frame in the video's own space, not
    // converted to sRGB; screenshot-sw skips the GPU. Set around the grab and put back after, so the
    // user's screenshots keep their own settings.
    auto get = [&](const char* name) {
        std::string value;
        char* s = nullptr;
        if (api_.mpv_get_property(mpv, name, MPV_FORMAT_STRING, &s) >= 0 && s) {
            value = s;
            api_.mpv_free(s);
        }
        return value;
    };
    struct Saved {
        const char* name;
        std::string value, want;
    } opts[] = {{"screenshot-sw", {}, mode == GrabMode::Decoded ? "yes" : "no"},
                {"screenshot-format", {}, "png"},
                {"screenshot-tag-colorspace", {}, "yes"},
                {"screenshot-high-bit-depth", {}, deep ? "yes" : "no"},
                // screenshot-raw converts every frame with a new zimg context, whose "auto" starts a thread
                // per core each time: one thread converts a frame sooner (1080p 39 -> 24 ms) and cheaper.
                {"zimg-threads", {}, "1"}};
    // MOONBOW_GRAB=srgb: the plain GPU screenshot (converted to sRGB), for comparing in tests.
    static const bool srgb = [] {
        wchar_t v[16] = {};
        return GetEnvironmentVariableW(L"MOONBOW_GRAB", v, 16) && wcscmp(v, L"srgb") == 0;
    }();
    if (srgb) opts[1].want = "jpg";
    for (Saved& o : opts) {
        o.value = get(o.name);
        if (o.value != o.want) api_.mpv_set_option_string(mpv, o.name, o.want.c_str());
    }
    const char* args[] = {"screenshot-raw", "video", deep ? "rgba64" : "bgr0", nullptr};
    mpv_node cmd{}, items[3]{}, result{};
    mpv_node_list list{};
    for (int i = 0; i < 3; ++i) {
        items[i].format = MPV_FORMAT_STRING;
        items[i].u.string = const_cast<char*>(args[i]);
    }
    list.num = 3;
    list.values = items;
    cmd.format = MPV_FORMAT_NODE_ARRAY;
    cmd.u.list = &list;
    bool ok = commandNode_(mpv, &cmd, &result) >= 0;
    for (const Saved& o : opts)
        if (o.value != o.want && !o.value.empty()) api_.mpv_set_option_string(mpv, o.name, o.value.c_str());
    serial.unlock();  // `use` reads this grab's own pixels: a screenshot needn't wait for it
    if (!ok) return false;
    int64_t w = NodeInt(MapGet(result, "w")), h = NodeInt(MapGet(result, "h")), stride = NodeInt(MapGet(result, "stride"));
    const mpv_node* data = MapGet(result, "data");
    ok = w > 0 && h > 0 && stride >= w * (deep ? 8 : 4) && data && data->format == MPV_FORMAT_BYTE_ARRAY && data->u.ba &&
         data->u.ba->size >= static_cast<size_t>(stride * h);
    if (ok) use(static_cast<const uint8_t*>(data->u.ba->data), static_cast<int>(w), static_cast<int>(h), static_cast<int>(stride));
    freeNode_(&result);
    return ok;
}

int64_t Player::DroppedFrames() {
    std::shared_lock lock(grabLock_);
    mpv_handle* mpv = grabMpv_.load();
    int64_t n = -1;
    if (!mpv || api_.mpv_get_property(mpv, "frame-drop-count", MPV_FORMAT_INT64, &n) < 0) return -1;
    return n;
}

void Player::Detach() {
    // Still starting: the init thread owns mpv_ until Shutdown joins it.
    if (init_.joinable()) return;
    grabMpv_ = nullptr;  // a grab in flight finishes; Shutdown waits for it
    detached_ = mpv_;
    mpv_ = nullptr;
    detachedFader_ = std::move(crossfader_);
    state_.ready = false;
}

void Player::Shutdown() {
    if (init_.joinable()) init_.join();
    {
        // No frame grab (VideoFeed's thread) may use mpv from here on.
        std::unique_lock lock(grabLock_);
        grabMpv_ = nullptr;
    }
    // The crossfade's helper instance goes first; it also uses the main one.
    detachedFader_.reset();
    crossfader_.reset();
    mpv_handle* mpv = detached_;
    detached_ = nullptr;
    if (mpv_) std::swap(mpv, mpv_);  // never detached (the destructor, a close during the cold start)
    if (mpv) {
        Trace("close: player shutdown");
        // Runs off the UI thread (see App shutdown), so a blocking call is fine here.
        const bool forget = NearEnd() || StartsOver(state_.path);
        if (state_.fileLoaded && !holdResume_ && (forget || rememberPosition)) {
            const char* argv[] = {forget ? "delete-watch-later-config" : "write-watch-later-config", nullptr};
            api_.mpv_command(mpv, argv);
        }
        Trace("close: watch-later written");
        api_.mpv_set_wakeup_callback(mpv, nullptr, nullptr);
        api_.mpv_terminate_destroy(mpv);
        Trace("close: mpv destroyed");
    }
    if (logThread_.joinable()) logThread_.join();  // ended with mpv's shutdown event
    if (state_.ready) state_.ready = false;
    stopped_ = true;
}

// --- mpv.log -----------------------------------------------------------------------------------

void Player::SetLogFile(const std::string& path) {
    if (path == logPath_) return;
    StopLogFile();
    logPath_.clear();
    if (path.empty() || !mpv_) return;
    mpv_handle* client = api_.mpv_create_client(mpv_, "moonbow-log");
    if (!client) return;
    FILE* file = _wfsopen(Utf8ToWide(path).c_str(), L"wb", _SH_DENYWR);
    if (!file) {
        api_.mpv_destroy(client);
        return;
    }
    api_.mpv_request_log_messages(client, "debug");  // what mpv's own log-file holds
    logPath_ = path;  // only a log that is open: a failed try is made again
    logClient_ = client;
    logStop_ = false;
    logThread_ = std::thread([this, client, file] {
        const auto start = std::chrono::steady_clock::now();
        while (!logStop_) {
            const mpv_event* ev = api_.mpv_wait_event(client, -1);
            if (ev->event_id == MPV_EVENT_SHUTDOWN) break;
            if (ev->event_id != MPV_EVENT_LOG_MESSAGE) continue;
            const auto* m = static_cast<const mpv_event_log_message*>(ev->data);
            const std::string text = RedactSecrets(m->text);  // the text ends with "\n"
            fprintf(file, "[%8.3f][%c][%s] %s",
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), m->level[0],
                    m->prefix, text.c_str());
            fflush(file);  // a crash right after must not lose the line
        }
        fclose(file);
        api_.mpv_destroy(client);
    });
}

void Player::StopLogFile() {
    if (!logThread_.joinable()) return;
    logStop_ = true;
    api_.mpv_wakeup(logClient_);
    logThread_.join();
    logPath_.clear();
}

// --- crossfade ---------------------------------------------------------------------------------

bool Player::CrossfadeOption(const std::string& name, const std::string& value) {
    if (name == "audio-exclusive") exclusive_ = value == "yes";  // passed on to mpv as well
    if (name == "user-data/moonbow/crossfade") {
        xfSeconds_ = std::atof(value.c_str());
        if (xfSeconds_ <= 0) CancelCrossfade();
        return true;
    }
    if (name == "user-data/moonbow/crossfade-albums") {
        xfAlbums_ = value == "yes";
        return true;
    }
    return false;
}

// On time updates: starts the crossfade worker a few seconds before the fade of a song whose
// next song mpv already has queued (QueueNext).
void Player::CheckCrossfade() {
    if (crossfader_ && crossfader_->Finished()) {
        const bool again = crossfader_->Result() == audio::Crossfader::Outcome::Cancelled;
        crossfader_.reset();      // the worker has ended: no wait
        if (again) xfEntry_ = 0;  // a seek or a pause: try again if there is still time
    }
    if (crossfader_ || xfSeconds_ <= 0 || !mpv_ || !state_.fileLoaded || state_.paused || state_.eof) return;
    if (queuedEntry_ <= 0 || queuedNext_.empty()) return;  // the last song, Repeat One, Stop after each
    if (abLoop_[0] || abLoop_[1]) return;
    if (xfSerial_ == state_.loadSerial && xfEntry_ == queuedEntry_) return;
    const double fade = audio::EffectiveFade(xfSeconds_, state_.duration);
    const audio::ArmDecision decision = audio::DecideArm(state_.position, state_.duration, fade);
    if (decision == audio::ArmDecision::Wait) return;
    xfSerial_ = state_.loadSerial;
    xfEntry_ = queuedEntry_;
    if (decision == audio::ArmDecision::TooLate) return;
    // Songs only: a video never fades into anything. Streams have no reliable end.
    auto isSong = [](const std::wstring& p) {
        return p.find(L"://") == std::wstring::npos && library::KindOf(p) == library::MediaKind::Audio;
    };
    if (state_.hasVideo || !isSong(state_.path) || !isSong(queuedNext_)) return;
    // Exclusive mode and passthrough give the device to one stream.
    if (exclusive_ || spdif_) return;
    audio::CrossfadePlan plan;
    plan.outgoing = state_.path;
    plan.incoming = queuedNext_;
    plan.outgoingAlbum = state_.album;
    plan.duration = state_.duration;
    plan.fade = fade;
    plan.differentAlbumsOnly = xfAlbums_;
    plan.volume = MpvVolume(state_.volume);
    plan.mute = state_.mute;
    plan.speed = state_.speed;
    crossfader_ = std::make_unique<audio::Crossfader>(api_, mpv_, std::move(plan));
}

void Player::CancelCrossfade() {
    if (crossfader_) crossfader_->Cancel();
}

void Player::SyncCrossfade() {
    if (!crossfader_) return;
    crossfader_->SetPaused(state_.paused);
    crossfader_->SetVolume(MpvVolume(state_.volume), state_.mute);
    crossfader_->SetSpeed(state_.speed);
}

// --- visualizer tap ----------------------------------------------------------------------------

void Player::SetSignalTap(bool on, unsigned listener) {
    tapListeners_ = on ? tapListeners_ | listener : tapListeners_ & ~listener;
    on = tapListeners_ != 0;
    if (on == signalTap_) return;
    signalTap_ = on;
    if (state_.ready && state_.volume <= 0) SetDouble("volume", MpvVolume(0));
}

double Player::OutputGain() const {
    if (state_.mute) return 0;
    const double v = MpvVolume(state_.volume) / 100.0;
    return v * v * v;
}
