#pragma once
// Session state behind the player popovers: mpv properties observed once (so panels never
// call synchronous getters) and the tweaks Moonbow manages itself (flip, stereo mode, crop,
// color effects, sleep timer, "stop after this item", setting presets).
#include "app/Signal.h"
#include "library/FileSettings.h"
#include "video/PictureMove.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace app {

struct AudioDevice {
    std::string name;  // mpv device id ("auto", "wasapi/{...}")
    std::wstring description;
};

struct LiveValues {
    double audioDelay = 0, subDelay = 0, subScale = 1, subPos = 100, subSpeed = 1;
    double pitch = 1;  // the sound's pitch, a factor: 2^(semitones / 12)
    double brightness = 0, contrast = 0, saturation = 0, gamma = 0, hue = 0;
    double zoom = 0, rotate = 0, panX = 0, panY = 0;
    double aspectOverride = -1;   // video-aspect-override, -1: none
    bool recording = false;       // stream-record is set
    double abA = NAN, abB = NAN;  // A-B loop points, NaN = not set
    int64_t secondarySid = 0;
    bool subVisible = true;
    bool discMenu = false;  // a DVD or Blu-ray menu with buttons is up (mpv's disc-menu-active)
    std::string audioDevice = "auto";
    std::vector<AudioDevice> devices;
};

class LiveState {
public:
    static LiveState& Get();
    ~LiveState();

    const LiveValues& V() const { return v_; }
    Signal<> changed;

    // Observes the mpv properties as soon as the player is ready (safe to call any time).
    void Start();
    // Records the stream to `file` ("" stops); V().recording follows at once, so a quick second
    // press stops what the first one started.
    void SetRecording(const std::wstring& file);
    // hwdec-extra-frames for the preset, smooth motion and mpv's deinterlace (settings::
    // HwdecExtraFrames); also App::UpdatePowerSaving.
    void ApplyExtraFrames();
    // The main window has been minimized a while (MainWindow): decoding the video stops while the
    // sound plays on, until `off` is false again. Not for music, a video without sound, a finished
    // file or while recording. A new file comes with its video on; asked again, it goes off too.
    void SetVideoOff(bool off);
    void RefreshDevices();

    // --- Moonbow-managed video tweaks ---------------------------------------------------
    int flip = 0;                          // 0 none, 1 horizontal, 2 vertical
    // fit, fill (no bars, the edges cut), stretch, quarter, half, original, double, 360 (seen from inside)
    std::string zoomMode = "fit";
    std::string aspect = "auto";           // auto, 16:9, 4:3, ...
    // Crop starts from the video.crop setting for every file; the quick settings change it for
    // the current one. Applied as mpv's video-crop (the GPU cuts the picture, no frame copies).
    std::string crop = "none";             // none, 16:9, 4:3, 21:9, 2.35:1, custom
    double cropT = 0, cropB = 0, cropL = 0, cropR = 0;  // custom crop, source pixels
    std::string deinterlace = "auto";      // auto, yes, no
    bool negate = false, grayscale = false, denoise = false;
    void SetFlip(int f);
    void SetZoomMode(const std::string& mode);
    void SetAspect(const std::string& a);
    void SetCrop(const std::string& c);
    void ApplyCrop();
    void SetDeinterlace(const std::string& d);
    const std::string& ToggleDeinterlace();  // returns the new value
    void SetColorFx(bool negate, bool grayscale, bool denoise);
    // Moving the picture by hand (video/PictureMove.h); pixels from the middle of the video area.
    // A picture larger than its area, or a 360° one, follows a drag.
    bool PictureMovable() const;
    double ZoomPictureAt(double delta, double x, double y);  // returns the scale it went to (1 = fits)
    void DragPicture(double dx, double dy);
    void ResetPicture();  // brightness... hue back to 0

    // AI upscaling / RTX Video HDR (video.superResolution, video.trueHdr): a d3d11vpp filter on
    // the hardware-decoded frames. Why it is not active right now, or empty when it is (or off).
    std::wstring UpscalerStatus() const;
    bool UpscalerActive() const { return !srFilter_.empty(); }
    // CPU (lavfi) video filters are on: the config's chain, flip or colour effects.
    bool CpuFilters() const;

    // --- audio / subtitles -------------------------------------------------------------
    std::string stereoMode = "stereo";  // stereo, mono, reverse, left, right
    void SetStereoMode(const std::string& m);
    bool subBackground = false;
    void SetSubBackground(bool on);

    // --- playback ----------------------------------------------------------------------
    int sleepMinutes = 0;  // 0 = off
    void SetSleepTimer(int minutes);
    // What happens when the playing file ends, once: "" goes on, "stop", "close" (the player),
    // "sleep", "shutdown" (the PC; App::OnPlaybackEnded).
    std::string afterFile;
    // `queueNext` off when the item has ended: mpv would start a newly queued one at once.
    void SetAfterFile(const std::string& what, bool queueNext = true);

    // --- presets (ui.json "player.presets") -----------------------------------------------
    struct Preset {
        std::wstring name;
        std::string data;  // JSON object of property values
    };
    std::vector<Preset> Presets() const;
    int activePreset = -1;  // -1 = default
    void SavePreset(const std::wstring& name);
    void ApplyPreset(int index);
    void DeletePreset(int index);
    void ResetToDefaults();

    // --- per-file settings (playback.perFile, playback.perFileAll; library/FileSettings) ------
    // What changed for a file is stored while it plays and comes back the next time it opens,
    // through mpv's loadfile options (Player::fileOptions), so it ends with the file like the
    // round 5 per-file rule wants. Nothing runs while the setting is off.
    bool FileSettingsOn() const;   // playback.perFile
    bool FileSettingsAll() const;  // playback.perFileAll too: more than the tracks and delays
    // What is remembered for the playing file (the parts the settings above apply).
    library::FileOptions FileSettingsStored() const;
    // Re-reads the store from disk: this instance took the data folder over from one that exited.
    void ReloadFileSettings();
    // Forgets what is remembered for the playing file and returns it to the defaults.
    void ResetFileSettings();
    // Stores the last change for the playing file and writes the store now (the session ends).
    void FlushFileSettings();
    // The languages chosen in a series (`show`: NextEpisodeCard's key), kept in the same store and
    // under the same switches as the per-file settings; nullptr when off or nothing is stored.
    // `path`: the episode playing, for privacy.excludePatterns.
    const library::ShowLanguages* ShowLanguagesFor(const std::wstring& show, const std::wstring& path);
    void RememberShowLanguages(const std::wstring& show, const std::wstring& path, const library::ShowLanguages& langs);
    // The playing song's lyrics show this many seconds later (negative: earlier), for an .lrc that
    // runs off the song. Remembered for the file like the subtitle delay; 0 for each new file.
    double LyricsDelay() const { return lyricsDelay_; }
    void SetLyricsDelay(double seconds);
    // Scanned EBU R128 loudness cached per file regardless of playback.perFile.
    std::optional<double> StoredLoudness(const std::wstring& path);
    void SaveLoudness(const std::wstring& path, double lufs);

private:
    LiveState();
    void ObserveAll();
    void ApplyVideoFilters(bool force = false);  // force: don't wait for copy-back decoding
    void ApplyUpscaler();
    void ApplyHwdec();
    void LoadCropSetting();
    void ApplyAudioFilters();
    void ApplyLook(const std::optional<video::Look>& look);
    // Wheel notches and drags only say where the picture goes; MoveStep takes it there, once per screen refresh.
    void BeginMove();  // move_ caught up with mpv, MoveStep running
    bool MoveStep();   // false: nothing moves any more
    void EndMove(bool here);
    video::PictureBox MovedBox() const;
    void SwapScaler(bool steady);
    void Notify();   // something changed: repaint, and remember it for the file
    void Repaint();  // the panels show something new
    // Per-file settings.
    library::FileSettings& Store();  // loaded on first use
    std::string FileOptionsFor(const std::wstring& path);
    // A file loaded (`loaded`), or the settings were switched while it plays.
    void BeginFile(bool loaded);
    void FixTracks();
    void ScheduleCapture();
    void Capture(bool notify = true);
    void CaptureNow();
    void LeaveFile();
    void ScheduleSave();
    void ForgetAllFileSettings();

    LiveValues v_;
    bool started_ = false;
    bool notifyPosted_ = false;
    uint64_t deviceObserver_ = 0;
    uintptr_t sleepTimer_ = 0;
    ScopedConnection playerConn_;
    uint64_t configToken_ = 0;
    int64_t srcW_ = 0, srcH_ = 0;  // decoded frame size (video-params/w, h): crop coordinates
    std::string srFilter_;         // the @lsr filter in mpv's chain, empty when none
    std::string frcFilter_;        // the @lfrc filter (AMD frame rate conversion), empty when none
    int64_t outW_ = 0, outH_ = 0;  // after the filters (video-out-params): video-crop's frame
    std::string appliedCrop_;      // last video-crop sent to mpv
    int64_t areaW_ = 0, areaH_ = 0;  // video area (osd-dimensions), the upscaler's target
    double shownW_ = 0, shownH_ = 0;  // the picture in it, larger than the area when zoomed
    // The picture as the last step left it: mpv's answers come frames later. Taken from mpv again for the next move.
    video::PictureAt move_;
    double fitW_ = 0, fitH_ = 0;  // the shown size at zoom 0 during these moves
    double zoomLeft_ = 0, zoomX_ = 0, zoomY_ = 0;  // the zoom still to do, around this spot
    double movedAt_ = 0;
    bool moving_ = false, moved_ = false;  // MoveStep is running; it has something to send
    uint64_t moveRun_ = 0;
    bool steadyScaler_ = false;
    std::optional<video::Look> look_;
    uintptr_t areaTimer_ = 0;
    std::string appliedHwdec_;     // hwdec mpv runs with (copy-back while CPU filters are on)
    std::string appliedExtraFrames_;  // hwdec-extra-frames mpv has
    bool videoOff_ = false;        // SetVideoOff: the track offVid_ of load offSerial_ is off
    int64_t offVid_ = 0;
    uint64_t offSerial_ = 0;
    bool vfPending_ = false;       // CPU filters wait for the decoder to switch to copy-back
    uintptr_t vfTimer_ = 0;        // applies them anyway if it never reports that
    // Per-file settings of the loaded file.
    library::FileSettings store_;  // only the loader thread touches it until Store() joins it
    std::thread loader_;
    std::wstring filePath_;
    uint64_t fileSerial_ = 0;      // its PlayerState::loadSerial
    bool fileOpen_ = false;        // changes are being remembered for it
    library::FileOptions fileOpts_;  // what is stored for it
    uint32_t trackBase_[3] = {};   // Player::TrackChoices when it loaded (or after our own picks)
    bool tracksTouched_[3] = {};   // audio, subtitles, secondary: the user chose one for this file
    bool trackFixPending_ = false; // the stored tracks are still to be checked, sidecars picked or added
    bool tracksTrusted_ = false;   // State().tracks is this file's (switched on mid-file)
    double lastSpeed_ = 0;
    double lyricsDelay_ = 0;
    uintptr_t captureTimer_ = 0, saveTimer_ = 0;
};

inline LiveState& Live() {
    return LiveState::Get();
}

}  // namespace app
