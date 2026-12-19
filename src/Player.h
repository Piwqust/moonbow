#pragma once
#include "MpvApi.h"
#include "ScrubPlan.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <vector>

namespace audio {
class Crossfader;
}

inline constexpr UINT WM_APP_MPV_READY  = WM_APP + 1;  // wParam: 1 = ok, 0 = failed
inline constexpr UINT WM_APP_MPV_WAKEUP = WM_APP + 2;

// Options of every extra, unseen mpv instance (the crossfade helper, the seek preview): no UI,
// input, config, scripts or media session, nothing remembered, no sidecar files, no cache.
void SetQuietMpvOptions(const MpvApi& api, mpv_handle* mpv);

struct Track {
    int64_t id = 0;
    std::wstring type;  // "audio", "sub", "video"
    std::wstring title;
    std::wstring lang;
    std::wstring codec;
    std::wstring codecProfile;
    int dolbyVisionProfile = 0;
    int channels = 0;   // audio: demux-channel-count, 0 when unknown
    bool selected = false;
    bool external = false;
    bool isDefault = false;  // the file marks it as its default track
    std::wstring file;  // external-filename for external tracks

    std::wstring Label() const;  // Name() + " · codec" (menus, media info)
    std::wstring Name() const;   // "Title (lang)", the external file name, the language or "#id" (OSD)
    bool TitleFromFileName() const;  // an external track whose best name is its file name
};

struct Chapter {
    std::wstring title;
    double time = 0;
};

struct PlayerState {
    uint64_t loadSerial = 0;  // +1 on every MPV_EVENT_FILE_LOADED
    uint64_t shownSerial = 0; // loadSerial once that file plays (its first frame is up): MPV_EVENT_PLAYBACK_RESTART
    bool ready = false;
    bool idle = true;
    bool fileLoaded = false;
    bool paused = false;
    bool mute = false;
    bool eof = false;
    bool seekable = true;
    bool buffering = false;   // paused-for-cache
    double bufferPercent = 0; // cache-buffering-state
    double cacheTime = 0;     // demuxer-cache-time (seconds ahead)
    double position = 0;
    double seekTarget = -1;  // UI only. Keep the actual position for history and A/V logic.
    double duration = 0;
    double startAt = 0;       // where this file began: mpv's file-local "start" (watch-later), 0 from the top
    double volume = 100;
    double speed = 1;
    int64_t videoW = 0;
    int64_t videoH = 0;
    double videoFps = 0;
    int64_t chapter = -1;
    bool hasVideo = false;    // a real video track (not just cover art)
    bool hdr = false;         // PQ/HLG transfer
    std::wstring title;       // media-title
    std::wstring path;
    std::wstring artist, album;
    std::vector<std::wstring> lyricsTags;  // values of the metadata's lyrics tags (IsLyricsTag), in order
    std::wstring hwdec;       // hwdec-current
    std::wstring lastError;
    std::wstring failedPath;   // the file the last kChangeError is about (empty once a file loads)
    std::wstring skippedPath;  // with kChangeAdvance: the file that failed, so mpv went on to the next
    std::vector<Track> tracks;
    std::vector<Chapter> chapters;
};

enum PlayerChange : unsigned {
    kChangeTime      = 1u << 0,
    kChangeState     = 1u << 1,
    kChangeTracks    = 1u << 2,
    kChangeVideoSize = 1u << 3,
    kChangeFile      = 1u << 4,
    kChangeError     = 1u << 5,
    kChangeVolume    = 1u << 6,
    kChangeChapters  = 1u << 7,
    kChangeMeta      = 1u << 8,
    kChangeEnd       = 1u << 9,  // file reached its end and its last sound has played (not stopped by the user)
    kChangeAdvance   = 1u << 10, // mpv moved on to the file given to QueueNext (gapless)
    kChangeSettled   = 1u << 11, // InfoSettled: State() has the new file's own title, tags and times
    kChangeChapterList = 1u << 12, // chapter titles/times replaced, not just a move to a new chapter
    kChangeSeek = 1u << 13,  // update the playhead even within the usual 250 ms tick
};

class Player {
public:
    Player();
    ~Player();

    // Loads libmpv and initializes it on a worker thread, then posts
    // WM_APP_MPV_READY to notifyWnd. Video is rendered into videoWnd.
    void StartAsync(HWND notifyWnd, HWND videoWnd);
    // Call on the UI thread when WM_APP_MPV_READY arrives.
    bool FinishStart(bool ok);
    // Call on WM_APP_MPV_WAKEUP. Returns a PlayerChange mask.
    unsigned ProcessEvents();
    // UI thread, at the start of the close: from here on every call is a no-op for the UI, so
    // its timers can't reach mpv while Shutdown destroys it on another thread.
    void Detach();
    // Writes watch-later and destroys mpv. Blocks: the close runs it off the UI thread.
    void Shutdown();
    bool Stopped() const { return stopped_.load(); }  // Shutdown has finished

    bool Ready() const { return state_.ready; }
    const std::wstring& Error() const { return error_; }
    const PlayerState& State() const { return state_; }

    // mpv options applied before mpv_initialize (from Config). Call before StartAsync.
    void SetStartOptions(std::vector<std::pair<std::string, std::string>> options) { startOptions_ = std::move(options); }
    // privacy.rememberPosition: save the position when switching files and on exit.
    bool rememberPosition = true;

    // Per-file settings (app/player/LiveState). `fileOptions` gives the options a file opens with
    // ("aid=2,sub-delay=0.5", empty = none): Open and QueueNext pass them to loadfile, so mpv
    // applies them before the file starts and drops them when it ends (file-local options).
    std::function<std::string(const std::wstring& path)> fileOptions;
    // Where an audio file starts, in seconds: 0 from the top (songs). Long audio (podcasts,
    // audiobooks, mixes) goes on where it was left (App, playback.resumeAudio).
    std::function<double(const std::wstring& path)> audioResumeAt;
    // The next Open starts here instead of where the file was left (--start on the command line); once.
    double startNextAt = -1;
    // The grid (app/player/VideoGrid): every file opened from now on repeats, and the other pictures follow
    // the seeks, whoever asked for them. shortcut: not the chapter keys.
    bool loopFiles = false;
    std::function<void(double seconds, bool exact)> onSeek;
    // Runs on the UI thread at the start of Open and Stop, while the old file is still loaded.
    std::function<void()> beforeLeave;
    // Read the track list once more after each file loads (TracksConfirmed).
    bool confirmTracks = false;
    // The file of the latest MPV_EVENT_FILE_LOADED. FileSettled(): that file is loaded and has not
    // been left yet (Open, Stop, or mpv starting or ending a file).
    const std::wstring& LoadedPath() const { return loadedPath_; }
    bool FileSettled() const { return state_.fileLoaded && settledSerial_ != 0 && settledSerial_ == state_.loadSerial; }
    // State()'s path, title, tags, duration, position and startAt are the loaded file's own. Right
    // after a gapless move on, the observed ones can still be the previous file's for a moment, so
    // they are read again at its first frame (kChangeSettled comes with them).
    bool InfoSettled() const { return FileSettled() && infoSerial_ == state_.loadSerial; }
    // State().tracks was read after the current file loaded, so it is that file's list.
    bool TracksConfirmed() const { return tracksSerial_ != 0 && tracksSerial_ == state_.loadSerial; }
    // Track choices made through Player (SetTrack, CycleTrack, AddAudio/AddSubtitle, SetProperty of
    // aid/sid/secondary-sid), counted per kind: 0 audio, 1 subtitles, 2 secondary subtitles.
    // `quiet` picks are Moonbow's own (restoring or carrying a choice): not counted.
    uint32_t TrackChoices(int kind) const { return kind >= 0 && kind < 3 ? trackChoices_[kind] : 0; }
    // Runs with each counted choice ("aid", "sid", "secondary-sid"): the message naming the track.
    std::function<void(const char* prop)> onTrackChoice;

    // Plays `path` from its watch-later resume point, if any.
    void Open(const std::wstring& path);
    void Stop();
    // The Stop command: pauses at 0:00 but keeps the resume point where the user stopped (mpv's
    // watch-later is written now and then left alone) until playback, a seek or another file.
    void StopAtStart();
    // +1 for every play, pause, seek, open and stop, whoever asked (keys, buttons, remote): a feature that
    // pauses playback for a while (app/AudioFocus) resumes it only if this did not change meanwhile.
    uint32_t Touches() const { return touches_; }
    bool HoldsResumePoint() const { return holdResume_; }
    double StopPosition() const { return holdResume_ ? stopPos_ : 0; }  // where Play will continue
    // The file to play when the current one ends, kept in mpv's playlist so mpv prefetches it
    // and plays it gaplessly (gapless-audio, prefetch-playlist). Empty = stop at the end.
    // Open() and Stop() forget it. When mpv starts it, ProcessEvents reports kChangeAdvance.
    void QueueNext(const std::wstring& path);
    // Hands the queued file to mpv again, with the options it opens with now (fileOptions changed).
    void RequeueNext();
    bool HasQueuedNext() const { return !queuedNext_.empty(); }
    // Duration of the file that ended, and the file mpv went on to, when kChangeAdvance was reported.
    double AdvancedFromDuration() const { return advancedDuration_; }
    const std::wstring& AdvancedPath() const { return advancedPath_; }
    // Drops the resume point of a file that played to its end.
    void ForgetPosition(const std::wstring& path);
    // hwdec value that decodes on the same device but copies frames back to RAM, for CPU
    // filters ("d3d11va,d3d11va-copy" -> "d3d11va-copy", "auto" -> "auto-copy").
    static std::string CopyBackHwdec(const std::string& hwdec);
    void TogglePause();
    void SetPause(bool paused);
    void SeekAbsolute(double seconds, bool exact);
    // The seek bar. `scrubbing` while the button is down: playback is held and the picture follows
    // the pointer as fast as the file decodes. The call without it lands there and plays on.
    void SeekTimeline(double seconds, bool exact, bool scrubbing);
    void FinishTimelineSeek();  // also releases the temporary pause on a timeout
    void SeekRelative(double seconds);
    void SeekChapter(int delta);
    void FrameStep(bool back);
    void SetVolume(double volume);
    void SetMute(bool mute);
    void ToggleMute();
    void SetSpeed(double speed);
    void SetTrack(const char* prop, int64_t id, bool quiet = false);  // prop "aid"/"sid"/"vid", id 0 = off
    void CycleTrack(const char* prop);
    void AddSubtitle(const std::wstring& path, bool quiet = false);
    void AddAudio(const std::wstring& path, bool quiet = false);
    // withSubtitles: burn the visible subtitles into the image. `done`: mpv's reply, on the UI
    // thread, false when no file was written.
    void Screenshot(const std::wstring& file = {}, bool withSubtitles = true, std::function<void(bool)> done = {});
    // Starts writing the stream to `file` (empty stops). mpv "stream-record".
    void SetRecording(const std::wstring& file);
    void SaveWatchLater();
    bool NearEnd() const;

    // Generic access for feature panels (filters, delays, zoom...). All async.
    void Command(const std::vector<std::string>& args);
    void SetProperty(const char* name, double value);
    void SetProperty(const char* name, bool value);
    void SetProperty(const char* name, const std::string& value);
    // A setting's mpv value applied live (App::OnConfigChanged): unlike SetProperty, an aid/sid
    // here is not the user's track choice for the playing file.
    void ApplySetting(const std::string& name, const std::string& value);
    // Synchronous read; only for rarely used values (never in paint).
    std::string GetPropertyString(const char* name);
    // Observes any property; `cb` runs on the UI thread inside ProcessEvents.
    // Returns an id for Unobserve.
    using PropertyCallback = std::function<void(const mpv_event_property&)>;
    uint64_t Observe(const char* name, mpv_format format, PropertyCallback cb);
    void Unobserve(uint64_t id);

    const MpvApi& Api() const { return api_; }

    // The video scopes (app/player/VideoFeed): the frame on screen as 8-bit BGRx, from mpv's
    // screenshot-raw of the video alone (no subtitles, no OSD), at the video's own size.
    //   Signal:  the decoded picture with the picture settings and GPU shaders applied, in the video's
    //            own colour space (no conversion to the display's): what the scopes measure.
    //   Decoded: the decoded frame converted on the CPU, without any GPU processing (used while a
    //            colorist view such as false colour paints over the picture).
    // Any thread; blocks until mpv has the picture (a frame's time, more for 4K). `use` gets the
    // pixels while mpv owns them. False when nothing plays or mpv is going away.
    enum class GrabMode { Signal, Decoded };
    // `deep`: 16 bits a channel (RGBA, mpv "rgba64": the frame's full precision, twice the data);
    // else 8-bit BGRx ("bgr0").
    using FrameUse = std::function<void(const uint8_t* px, int w, int h, int stride)>;
    bool GrabFrame(GrabMode mode, bool deep, const FrameUse& use);
    // Frames the VO dropped so far (frame-drop-count); any thread, -1 when mpv is not there. The
    // scopes slow down when their readings cost frames.
    int64_t DroppedFrames();

    // The music view's visualizer listens to Moonbow's own output, which carries mpv's volume. While
    // a tap is on, volume 0 is sent to mpv as kTapVolume (-300 dB: digital silence at the device,
    // yet the float samples keep the waveform), and the visualizer scales by OutputGain().
    // Each listener (1: the music view, 2: the audio meters window) asks for the tap; it stays on
    // while any of them wants it.
    void SetSignalTap(bool on, unsigned listener = 1);
    double OutputGain() const;  // mpv's software gain, (volume / 100)^3; 0 when muted
    static constexpr double kTapVolume = 0.001;

    // A TV plays the file instead (app/Cast.h): pauses, seeks and the volume go to it, State() shows what it
    // reports, and mpv waits at the file, paused. Null: mpv plays again, from where the TV was.
    class Remote {
    public:
        virtual ~Remote() = default;
        virtual void OnPause(bool paused) = 0;
        virtual void OnSeek(double seconds) = 0;
        virtual void OnVolume(double volume) = 0;  // 0..100, 0 when muted
    };
    struct RemoteState {
        double position = 0, volume = -1;  // volume < 0: not told
        bool paused = false, buffering = false, ended = false;
    };
    void SetRemote(Remote* remote);
    bool Remoted() const { return remote_ != nullptr; }
    void ShowRemote(const RemoteState& r);  // ProcessEvents reports what changed

private:
    // The TV has told of the loaded file: its position counts, not mpv's.
    bool RemoteShown() const { return remote_ && remoteSerial_ != 0 && remoteSerial_ == state_.loadSerial; }
    void SeekRemote(double seconds);
    Remote* remote_ = nullptr;
    uint64_t remoteSerial_ = 0;
    unsigned remoteChanges_ = 0;
    double ownVolume_ = 100, followedTo_ = 0;
    bool ownMute_ = false;

    // Crossfade between songs (audio/Crossfader.h). Settings arrive as the pseudo options
    // "user-data/moonbow/crossfade" (seconds, 0 = off) and "user-data/moonbow/crossfade-albums".
    bool CrossfadeOption(const std::string& name, const std::string& value);
    void CheckCrossfade();
    void CancelCrossfade();
    void SyncCrossfade();
    double MpvVolume(double volume) const { return signalTap_ && volume <= 0 ? kTapVolume : volume; }

    bool InitOnWorker(int64_t wid);
    // general.saveLog's mpv.log ("log-file"; "" = off). A second mpv client writes it instead of
    // mpv, so passwords in addresses and in http-proxy never reach the disk (RedactSecrets).
    void SetLogFile(const std::string& path);
    void StopLogFile();  // while mpv runs; at its shutdown the writer ends by itself
    void Cmd(std::initializer_list<const char*> args);
    void SendTimelineSeek(bool exact);
    void SetDouble(const char* name, double value);
    void SetString(const char* name, const std::string& value);
    unsigned OnProperty(const mpv_event_property* prop, uint64_t id);
    unsigned CheckEnded();  // kChangeEnd once the end has been heard (see Player.cpp)
    void ReadFileInfo();  // InfoSettled
    static void Wakeup(void* ctx);

    MpvApi api_;
    mpv_handle* mpv_ = nullptr;
    std::thread init_;
    std::wstring error_;
    PlayerState state_;
    HWND notify_ = nullptr;
    std::atomic<bool> wakePending_{false};
    std::vector<std::pair<std::string, std::string>> startOptions_;
    double volumeMax_ = 150;  // mpv volume-max (Settings > Audio > Maximum volume)
    std::string logPath_;     // SetLogFile
    mpv_handle* logClient_ = nullptr;
    std::thread logThread_;
    std::atomic<bool> logStop_{false};
    bool spdif_ = false;    // audio-spdif is set (passthrough)
    int mpvLogLines_ = 0;   // mpv messages logged for the current file (core/Log.h)
    std::map<uint64_t, PropertyCallback> observers_;
    uint32_t seekId_ = 0;
    enum class SeekStep : uint8_t { None, Sent, Queued, Running } seekStep_ = SeekStep::None;
    double sentTarget_ = -1;  // what mpv was asked for last; State().seekTarget can be newer
    bool sentExact_ = false, timelineExact_ = false;
    double seekSentAt_ = 0, keyTarget_ = 0;
    ScrubPlan scrub_;
    bool scrubbing_ = false;
    bool seekHold_ = false;  // mpv paused for the seek, State().paused is still the user's choice
    std::map<uint64_t, std::function<void(bool)>> shots_;  // Screenshot's `done`, by reply id
    uint64_t nextShot_ = 0;
    std::map<std::string, std::string> shaderValues_;  // ApplySetting: the shader options as last sent
    std::wstring queuedNext_;   // QueueNext's file, empty when none
    int64_t queuedEntry_ = 0;   // its mpv playlist entry id, 0 until loadfile replies
    uint64_t queueGen_ = 0;     // tells the reply of the latest append from stale ones
    // Every entry appended since the last Open/Stop: mpv may already have moved on to one that a
    // later QueueNext replaced (the queue was edited at the very end of a file).
    std::vector<std::pair<int64_t, std::wstring>> appended_;
    std::wstring advancedPath_;
    std::wstring startedPath_;  // the file of the latest MPV_EVENT_START_FILE (Open or an appended entry)
    double advancedDuration_ = 0;
    double endedDuration_ = 0;  // duration of the file at its MPV_EVENT_END_FILE
    bool endReported_ = false;  // kChangeEnd sent for the current eof-reached
    uint64_t nextObserver_ = 1000;
    // Per-file settings (see fileOptions).
    std::string LoadfileOptions(const std::wstring& path) const;
    static bool IsMusic(const std::wstring& path);
    static bool StartsOver(const std::wstring& path);  // no resume point: songs, animations
    void CountTrackChoice(const char* prop);
    decltype(&::mpv_get_property_async) getAsync_ = nullptr;  // not in MpvApi
    std::wstring loadedPath_;
    uint64_t settledSerial_ = 0;
    uint64_t tracksSerial_ = 0;
    uint64_t infoSerial_ = 0;  // InfoSettled: the load whose values ReadFileInfo got
    size_t infoLeft_ = 0;      // its reads still to be answered
    uint32_t trackChoices_[3] = {};

    std::unique_ptr<audio::Crossfader> crossfader_;
    // Taken from the UI by Detach, destroyed by Shutdown.
    mpv_handle* detached_ = nullptr;
    std::unique_ptr<audio::Crossfader> detachedFader_;
    std::atomic<bool> stopped_{false};
    // GrabFrame's handle: set once mpv runs, cleared by Detach; Shutdown waits for a grab in flight.
    std::atomic<mpv_handle*> grabMpv_{nullptr};
    std::shared_mutex grabLock_;
    std::mutex grabSerial_;  // one grab at a time: each sets mpv's screenshot options around itself
    decltype(&::mpv_command_node) commandNode_ = nullptr;
    decltype(&::mpv_free_node_contents) freeNode_ = nullptr;
    bool abLoop_[2] = {};     // ab-loop-a/b set: the song loops, no crossfade out of it
    double xfSeconds_ = 0;
    bool xfAlbums_ = true;
    bool exclusive_ = false;  // audio-exclusive: one stream owns the device
    uint64_t xfSerial_ = 0;   // the transition already tried (loadSerial, entry)
    int64_t xfEntry_ = 0;
    bool signalTap_ = false;
    unsigned tapListeners_ = 0;
    uint32_t touches_ = 0;     // Touches()
    bool holdResume_ = false;  // StopAtStart
    double stopPos_ = 0;       // the position Stop left
};
