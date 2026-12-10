#include "audio/LoudnessScanner.h"

#include "MpvApi.h"
#include "Player.h"
#include "Util.h"
#include "audio/Loudness.h"
#include "library/MediaTypes.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace audio {

namespace {

std::wstring TempPcmPath() {
    wchar_t dir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, dir);
    static LONG counter = 0;
    wchar_t name[96];
    swprintf_s(name, L"moonbow-r128-%lu-%ld.pcm", GetCurrentProcessId(), InterlockedIncrement(&counter));
    return std::wstring(dir) + name;
}

struct TempFileGuard {
    std::wstring path;
    ~TempFileGuard() {
        if (!path.empty()) DeleteFileW(path.c_str());
    }
};

}  // namespace

LoudnessResult ScanFileLoudness(const MpvApi& api, const std::wstring& path, const std::atomic<bool>* cancel) {
    LoudnessResult result;
    if (!api.mpv_create || path.empty() || path.find(L"://") != std::wstring::npos) return result;
    mpv_handle* h = api.mpv_create();
    if (!h) return result;

    TempFileGuard pcmGuard{TempPcmPath()};
    constexpr int kRate = 48000;
    SetQuietMpvOptions(api, h);
    auto opt = [&](const char* name, const std::string& value) { api.mpv_set_option_string(h, name, value.c_str()); };
    for (const char* name : {"vid", "sid", "audio-display", "keep-open", "idle", "gapless-audio", "prefetch-playlist",
                             "replaygain"})
        opt(name, "no");
    opt("vo", "null");
    opt("ao", "pcm");
    opt("ao-pcm-file", WideToUtf8(pcmGuard.path));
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

    const ULONGLONG deadline = GetTickCount64() + 180000;
    while (ok) {
        const mpv_event* ev = api.mpv_wait_event(h, 0.1);
        if (ev->event_id == MPV_EVENT_END_FILE) {
            const auto* end = static_cast<const mpv_event_end_file*>(ev->data);
            ok = end && end->reason == MPV_END_FILE_REASON_EOF;
            break;
        }
        if (ev->event_id == MPV_EVENT_SHUTDOWN) ok = false;
        if ((cancel && cancel->load()) || GetTickCount64() > deadline) ok = false;
    }
    api.mpv_terminate_destroy(h);
    if (!ok) return result;

    FILE* f = nullptr;
    if (_wfopen_s(&f, pcmGuard.path.c_str(), L"rb") != 0 || !f) return result;

    LoudnessMeter meter;
    meter.Configure(static_cast<double>(kRate));
    std::vector<int16_t> buf(32768 * 2);
    float peak = 0.0f;
    size_t framesTotal = 0;
    for (;;) {
        if (cancel && cancel->load()) break;  // hours of sound take seconds to read: a Stop does not wait for them
        const size_t readSamples = fread(buf.data(), sizeof(int16_t), buf.size(), f);
        if (readSamples < 2) break;
        const size_t frames = readSamples / 2;
        framesTotal += frames;
        for (size_t i = 0; i < frames; ++i) {
            const float l = buf[i * 2] / 32768.0f;
            const float r = buf[i * 2 + 1] / 32768.0f;
            peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
            meter.Add(l, r);
        }
    }
    fclose(f);

    if (framesTotal == 0 || (cancel && cancel->load())) return result;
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
