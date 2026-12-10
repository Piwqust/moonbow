#include "app/LoudnessScan.h"

#include "Util.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "app/library/LibraryCommon.h"
#include "app/player/LiveState.h"
#include "core/Config.h"
#include "core/Log.h"
#include "core/SettingsSchema.h"
#include "ui/Controls.h"

#include <cmath>
#include <cstdio>

namespace app {

namespace {

// What the scan does not read: a share would be pulled over the network, and a folder kept out of the
// history is kept out of this too.
bool LeaveOut(const std::wstring& path) {
    return lib::OnNetwork(path) || TheApp().history().IsExcluded(path);
}

std::chrono::steady_clock::time_point g_stopAt;  // for the log: how long the thread takes to end after a Stop

}  // namespace

LoudnessScan& LoudnessScan::Get() {
    static LoudnessScan s;
    return s;
}

library::LoudnessStore& LoudnessScan::Store() {
    if (!store_.Loaded()) store_.Load();
    return store_;
}

void LoudnessScan::Start(bool automatic) {
    App& app = TheApp();
    if (batch_ || app.Quitting() || !app.main()) return;
    library::LoudnessTally tally;
    std::vector<library::LoudnessJob> jobs =
        library::LoudnessQueue(app.library().Current()->Music(), Store(), LeaveOut, &tally);
    if (!automatic) timedOut_.clear();
    std::erase_if(jobs, [this](const library::LoudnessJob& j) { return timedOut_.count(library::PathKey(j.path)) > 0; });
    tally_ = tally;
    tallyValid_ = true;
    if (jobs.empty()) {
        if (!automatic) ShowToast(app.main(), Tr(L"Every song is measured"), "check_selected");
        changed.Emit();
        return;
    }
    automatic_ = automatic;
    stopping_ = false;
    done_ = 0;
    total_ = jobs.size();
    audioSeconds_ = workSeconds_ = 0;
    began_ = std::chrono::steady_clock::now();
    if (!automatic)
        ShowToast(app.main(), Fmt(Tr(L"Measuring the loudness of {0} songs…"), {lib::Grouped(static_cast<long long>(total_))}),
                  "waveform_twotone", 4000);
    auto post = app.UiPoster();
    batch_ = std::make_unique<audio::LoudnessBatch>(
        std::move(jobs), videoPlaying_,
        [post](audio::LoudnessJobResult r) { post([r = std::move(r)]() mutable { Get().OnResult(std::move(r)); }); },
        [post](bool completed) { post([completed] { Get().OnEnd(completed); }); },
        app.config().GetBool("performance.backgroundWorker"));
    changed.Emit();
}

void LoudnessScan::Stop() {
    if (!batch_ || stopping_) return;
    stopping_ = true;
    g_stopAt = std::chrono::steady_clock::now();
    batch_->Stop();  // does not wait: the end comes back as OnEnd
    changed.Emit();
}

void LoudnessScan::Shutdown() {
    batch_.reset();
    if (store_.Loaded()) store_.Flush();
}

void LoudnessScan::OnLibraryScanned() {
    tallyValid_ = false;
    changed.Emit();
    // Once the tags are read: the songs' lengths decide which are measured.
    if (!batch_ && TheApp().config().GetBool("audio.loudnessScanNew") && TheApp().library().Current()->complete) Start(true);
}

void LoudnessScan::SetVideoPlaying(bool playing) {
    if (playing == videoPlaying_) return;
    videoPlaying_ = playing;
    if (!batch_) return;
    batch_->SetYield(playing);
    changed.Emit();
}

void LoudnessScan::Flush(bool periodic) {
    if (store_.Loaded()) store_.Flush(periodic);
}

void LoudnessScan::OnResult(audio::LoudnessJobResult r) {
    const library::LoudnessJob& job = r.job;
    std::optional<double> lufs;
    if (r.result.ok) lufs = std::round(r.result.integratedLufs * 100.0) / 100.0;
    // A song that only took too long (a busy machine, the worker at the lowest priority) is not "cannot be measured":
    // nothing is kept, and the next scan tries it again. The rest is counted as the others are.
    if (r.result.transient) {
        timedOut_.insert(library::PathKey(job.path));
        Log("loudness scan: \"" + WideToUtf8(FileNameOf(job.path)) + "\" took too long, left for the next scan");
    } else {
        Store().Put(job.path, {lufs, job.size, job.mtime});
    }
    ++done_;
    audioSeconds_ += r.result.seconds;
    workSeconds_ += r.workSeconds;
    if (tallyValid_ && !r.result.transient) ++(lufs ? tally_.measured : tally_.failed);
    // The song that plays may just have got its value, or its album its last one.
    const Player& player = TheApp().player();
    const Config& cfg = TheApp().config();
    if (player.FileSettled() && (lib::SamePath(player.LoadedPath(), job.path) ||
                                 (cfg.GetBool("audio.loudnessAutoGain") && cfg.GetString("audio.loudnessFor") == "album")))
        ApplyToPlayer(player.LoadedPath(), false);
    changed.Emit();
}

void LoudnessScan::OnEnd(bool completed) {
    const bool stopped = stopping_;
    batch_.reset();  // the thread has said its last word: this only joins it
    stopping_ = false;
    Store().Flush();
    tallyValid_ = false;
    const auto now = std::chrono::steady_clock::now();
    char tail[64] = "";
    if (stopped) std::snprintf(tail, sizeof tail, ", stopped %lld ms after Stop",
                               static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(now - g_stopAt).count()));
    char line[240];
    std::snprintf(line, sizeof line,
                  "loudness scan: %zu of %zu songs, %.1f s of sound in %.1f s of work (%.0f x real time), %.1f s all told%s",
                  done_, total_, audioSeconds_, workSeconds_, workSeconds_ > 0 ? audioSeconds_ / workSeconds_ : 0.0,
                  std::chrono::duration<double>(now - began_).count(), tail);
    Log(line);
    App& app = TheApp();
    if (!app.Quitting() && app.main() && !stopped && !automatic_) {
        if (completed)
            ShowToast(app.main(), Fmt(Tr(L"Measured the loudness of {0} songs"), {lib::Grouped(static_cast<long long>(done_))}),
                      "waveform_twotone");
        else
            ShowToast(app.main(), Tr(L"Could not scan loudness"), "info");
    }
    changed.Emit();
    if (completed && automatic_) Start(true);  // songs the library found meanwhile
}

void LoudnessScan::Recount() {
    library::LoudnessQueue(TheApp().library().Current()->Music(), Store(), LeaveOut, &tally_);
    tallyValid_ = true;
}

std::wstring LoudnessScan::StatusText() {
    if (!tallyValid_) Recount();
    if (tally_.songs == 0) return Tr(L"No songs to measure in the library");
    std::wstring text = Fmt(Tr(L"{0} of {1} songs measured"), {lib::Grouped(static_cast<long long>(tally_.measured)),
                                                                lib::Grouped(static_cast<long long>(tally_.songs))});
    if (tally_.failed) text += L" · " + Fmt(Tr(L"{0} could not be read"), {lib::Grouped(static_cast<long long>(tally_.failed))});
    if (batch_ && videoPlaying_) text += std::wstring(L" · ") + Tr(L"waiting while a video plays");
    return text;
}

void LoudnessScan::Keep(const std::wstring& path, double lufs) {
    uint64_t size = 0;
    int64_t mtime = 0;
    if (!std::isfinite(lufs) || !library::FileStamp(path, &size, &mtime)) return;
    if (Store().Put(path, {std::round(lufs * 100.0) / 100.0, size, mtime})) {
        tallyValid_ = false;
        changed.Emit();
    }
}

// The songs of one album as the library groups them: the same album tag in the same folder, where a
// "CD 2" subfolder counts as its parent (lib::AlbumFolderKey).
std::optional<double> LoudnessScan::AlbumValue(const std::wstring& path) {
    const auto snap = TheApp().library().Current();
    const library::MediaItem* song = snap->FindItem(path);
    if (!song || song->album.empty()) return std::nullopt;
    const std::wstring folder = lib::AlbumFolderKey(*song);
    const std::wstring album = library::SearchFold(song->album);
    std::vector<library::AlbumTrack> tracks;
    for (const library::MediaItem* t : snap->ItemsIn(folder, true)) {
        if (t->kind != library::MediaKind::Audio || library::SearchFold(t->album) != album || lib::AlbumFolderKey(*t) != folder)
            continue;
        const library::LoudnessRecord* r = Store().Find(t->path);
        tracks.push_back({r ? r->lufs : std::nullopt, t->duration});
    }
    return library::AlbumLoudness(tracks);
}

void LoudnessScan::ApplyToPlayer(const std::wstring& path, bool force) {
    App& app = TheApp();
    const std::optional<double> track = Live().StoredLoudness(path);
    const std::optional<double> album = AlbumValue(path);
    settings::SetMeasuredLoudnessLufs(track, album);
    if (!app.config().GetBool("audio.loudnessAutoGain")) return;
    // The gain follows the value it is made from, the album's in album mode once it is known: it is not
    // set again for the same one.
    const std::optional<double> used = album && app.config().GetString("audio.loudnessFor") == "album" ? album : track;
    if (!force && used == applied_) return;
    applied_ = used;
    for (const auto& [name, value] : MpvOptionFor(app.config(), "audio.loudnessAutoGain")) app.player().ApplySetting(name, value);
}

}  // namespace app
