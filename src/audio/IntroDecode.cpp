#include "audio/IntroDecode.h"

#include "MpvApi.h"
#include "Player.h"
#include "Util.h"
#include "audio/IntroPrint.h"
#include "audio/PcmPipe.h"
#include "library/MediaTypes.h"

#include <windows.h>

#include <algorithm>
#include <string>

namespace audio::intro {

std::vector<int16_t> DecodeWindow(const MpvApi& api, const std::wstring& path, bool credits,
                                  const std::function<bool()>& cancelled, double* offset) {
    *offset = 0;
    if (!api.mpv_create) return {};
    // The sound arrives in chunks cut anywhere, a sample may be split between two.
    std::vector<int16_t> samples;
    uint8_t half = 0;
    bool haveHalf = false;
    PcmPipe pcm([&](const uint8_t* data, size_t size) {
        if (haveHalf && size > 0) {
            samples.push_back(static_cast<int16_t>(half | (data[0] << 8)));
            ++data;
            --size;
            haveHalf = false;
        }
        for (; size >= 2; data += 2, size -= 2) samples.push_back(static_cast<int16_t>(data[0] | (data[1] << 8)));
        if (size == 1) {
            half = data[0];
            haveHalf = true;
        }
    });
    if (!pcm.Ok()) return {};
    mpv_handle* h = api.mpv_create();
    if (!h) return {};
    SetQuietMpvOptions(api, h);
    auto opt = [&](const char* name, const std::string& value) { api.mpv_set_option_string(h, name, value.c_str()); };
    for (const char* name : {"vid", "sid", "audio-display", "keep-open", "idle", "gapless-audio", "prefetch-playlist",
                             "replaygain"})
        opt(name, "no");
    opt("vo", "null");
    opt("ao", "pcm");
    opt("ao-pcm-file", WideToUtf8(pcm.Path()));
    opt("ao-pcm-waveheader", "no");
    opt("untimed", "yes");
    opt("audio-format", "s16");
    opt("audio-channels", "mono");
    opt("audio-samplerate", std::to_string(kRate));
    // A negative start counts from the end; a file shorter than that starts at 0.
    if (!credits) opt("end", std::to_string(static_cast<int>(kScanSeconds)));
    else opt("start", "-" + std::to_string(static_cast<int>(kScanSeconds)));
    bool ok = api.mpv_initialize(h) >= 0;
    if (ok) {
        const std::string file = WideToUtf8(library::LongPath(path));
        const char* load[] = {"loadfile", file.c_str(), "replace", nullptr};
        ok = api.mpv_command(h, load) >= 0;
    }
    double duration = 0;
    const ULONGLONG deadline = GetTickCount64() + 120000;
    while (ok) {
        const mpv_event* ev = api.mpv_wait_event(h, 0.2);
        if (ev->event_id == MPV_EVENT_FILE_LOADED) {
            api.mpv_get_property(h, "duration", MPV_FORMAT_DOUBLE, &duration);
            if (credits && duration <= 0) ok = false;  // no length: no "last minutes"
        }
        if (ev->event_id == MPV_EVENT_END_FILE) {
            const auto* end = static_cast<const mpv_event_end_file*>(ev->data);
            ok = end && end->reason == MPV_END_FILE_REASON_EOF;
            break;
        }
        if (ev->event_id == MPV_EVENT_SHUTDOWN) ok = false;
        if ((cancelled && cancelled()) || GetTickCount64() > deadline) ok = false;
    }
    api.mpv_terminate_destroy(h);  // closes mpv's end of the pipe
    pcm.Finish();
    if (!ok) return {};
    // Only the first part of the episode for the intro (the end credits are shared too, and longer),
    // only the last part for the credits (the opening is shared too).
    if (duration > 0) {
        const double seconds = std::min(kScanSeconds, std::max(duration * kScanShare, kScanAtLeast));
        const size_t keep = static_cast<size_t>(seconds * kRate);
        if (samples.size() > keep) {
            if (!credits) samples.resize(keep);
            else samples.erase(samples.begin(), samples.end() - static_cast<std::ptrdiff_t>(keep));
        }
    }
    if (credits) *offset = TailStart(duration, samples.size());
    return samples;
}

}  // namespace audio::intro
