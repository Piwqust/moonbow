#include "audio/LoudnessScanner.h"

#include "MpvApi.h"
#include "Player.h"
#include "Util.h"
#include "audio/Loudness.h"
#include "audio/PcmPipe.h"
#include "library/MediaTypes.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

namespace audio {

LoudnessResult ScanFileLoudness(const MpvApi& api, const std::wstring& path, const std::atomic<bool>* cancel,
                                unsigned timeoutMs) {
    LoudnessResult result;
    if (!api.mpv_create || path.empty() || path.find(L"://") != std::wstring::npos) return result;

    constexpr int kRate = 48000;
    LoudnessMeter meter;
    meter.Configure(static_cast<double>(kRate));
    float peak = 0.0f;
    size_t framesTotal = 0;
    // The sound goes from mpv through a pipe into the meter as it is decoded, never to a file. The pipe cuts
    // it into chunks anywhere: a stereo frame (two 16-bit samples) may be split between two.
    uint8_t carry[4];
    size_t carried = 0;
    auto add = [&](const uint8_t* f) {
        const float l = static_cast<int16_t>(f[0] | (f[1] << 8)) / 32768.0f;
        const float r = static_cast<int16_t>(f[2] | (f[3] << 8)) / 32768.0f;
        peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
        meter.Add(l, r);
        ++framesTotal;
    };
    PcmPipe pcm([&](const uint8_t* data, size_t size) {
        while (carried > 0 && carried < 4 && size > 0) {
            carry[carried++] = *data++;
            --size;
        }
        if (carried == 4) {
            add(carry);
            carried = 0;
        }
        for (; size >= 4; data += 4, size -= 4) add(data);
        while (size > 0) {
            carry[carried++] = *data++;
            --size;
        }
    });
    if (!pcm.Ok()) return result;
    mpv_handle* h = api.mpv_create();
    if (!h) return result;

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
    opt("audio-channels", "stereo");
    opt("audio-samplerate", std::to_string(kRate));

    bool ok = api.mpv_initialize(h) >= 0;
    if (ok) {
        const std::string file = WideToUtf8(library::LongPath(path));
        const char* load[] = {"loadfile", file.c_str(), "replace", nullptr};
        ok = api.mpv_command(h, load) >= 0;
    }

    const ULONGLONG deadline = timeoutMs ? GetTickCount64() + timeoutMs : ~0ULL;
    bool timedOut = false;
    while (ok) {
        const mpv_event* ev = api.mpv_wait_event(h, 0.1);
        if (ev->event_id == MPV_EVENT_END_FILE) {
            const auto* end = static_cast<const mpv_event_end_file*>(ev->data);
            ok = end && end->reason == MPV_END_FILE_REASON_EOF;
            break;
        }
        if (ev->event_id == MPV_EVENT_SHUTDOWN) ok = false;
        if (cancel && cancel->load()) ok = false;
        if (GetTickCount64() > deadline) {
            ok = false;
            timedOut = true;
        }
    }
    api.mpv_terminate_destroy(h);  // closes mpv's end of the pipe
    pcm.Finish();                  // and the meter has all of it
    result.transient = timedOut;   // a slow song is not an unreadable one
    if (!ok || framesTotal == 0 || (cancel && cancel->load())) return result;

    result.seconds = static_cast<double>(framesTotal) / kRate;
    const float integrated = meter.Integrated();
    if (integrated <= kLoudnessNone + 1.0f) return result;
    result.ok = true;
    result.integratedLufs = integrated;
    const float range = meter.Range();
    result.rangeLu = range > kLoudnessNone + 1.0f ? range : 0.0;
    result.peakDbfs = peak > 1e-6f ? 20.0 * std::log10(static_cast<double>(peak)) : -120.0;
    return result;
}

}  // namespace audio
