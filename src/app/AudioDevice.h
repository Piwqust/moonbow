#pragma once
// "Pause when the sound device is disconnected" (playback.pauseOnDeviceLoss, on): when the headphones are
// unplugged or a Bluetooth headset drops, Windows moves the sound to the speakers and mpv follows it, so
// the music would go on, loud, from the speakers. Moonbow pauses instead and stays paused.
//
// An IMMNotificationClient, registered by a thread of its own that then waits (no wake-ups but the
// events), tells when a playback endpoint goes away. Only the output Moonbow plays through counts: the
// default device, or the one mpv's audio-device names (the player panel changes that property without
// touching the setting, so mpv is asked, on the UI thread, when the event arrives). Screens (HDMI,
// DisplayPort) and digital outputs do not count: they go when the screen sleeps. A device that is already
// gone cannot be asked what it was: the thread remembers the form factor of every output while it is there.
// The functions below are pure and tested.

#include <cstdint>
#include <cwctype>
#include <string>

namespace audiodevice {

// PKEY_AudioEndpoint_FormFactor.
enum FormFactor { RemoteNetwork = 0, Speakers = 1, LineLevel = 2, Headphones = 3, Microphone = 4, Headset = 5,
                  Handset = 6, UnknownDigital = 7, Spdif = 8, DisplayDigital = 9, Unknown = 10 };

// Windows tells the old default's loss and the new default in either order; the loss of the previous
// default counts for this long after the change.
inline constexpr int64_t kOrderSlackMs = 3000;

// The thread's half: is `id` where the system default output goes, or went a moment ago?
inline bool IsDefaultOutput(const std::wstring& id, const std::wstring& current, const std::wstring& previous,
                            int64_t msSinceDefaultChanged) {
    if (id.empty()) return false;
    return id == current || (!previous.empty() && id == previous && msSinceDefaultChanged < kOrderSlackMs);
}

// What an endpoint id from Windows ("{0.0.0.00000000}.{guid}") and mpv's name for it ("wasapi/{guid}") have in
// common: the guid in braces, lower case. Empty when there is none.
inline std::wstring EndpointKey(const std::wstring& idOrName) {
    const size_t brace = idOrName.rfind(L'{');
    if (brace == std::wstring::npos) return {};
    std::wstring key = idOrName.substr(brace);
    for (wchar_t& c : key) c = static_cast<wchar_t>(std::towlower(c));
    return key;
}

// The UI thread's half: is that the output? `pinnedKey` is the key of the device mpv's audio-device names (PinnedKey),
// empty for the system default, which the thread has judged (`defaultOutput`).
inline bool IsTheOutput(const std::wstring& id, const std::wstring& pinnedKey, bool defaultOutput) {
    if (id.empty()) return false;
    return pinnedKey.empty() ? defaultOutput : EndpointKey(id) == pinnedKey;
}

// mpv's name of a device ("wasapi/{guid}", "auto") as the key of its endpoint; empty for the default and for
// anything that is not WASAPI.
inline std::wstring PinnedKey(const std::wstring& mpvDevice) {
    constexpr wchar_t kPrefix[] = L"wasapi/";
    constexpr size_t kLen = sizeof kPrefix / sizeof(wchar_t) - 1;
    return mpvDevice.compare(0, kLen, kPrefix) == 0 ? EndpointKey(mpvDevice.substr(kLen)) : std::wstring();
}

// What to go by: the form factor Windows gives now (-1: it has no answer, the device is gone), else the one it
// gave while the device was there (-1: never known), else Unknown.
inline int FormFactorToUse(int asked, int remembered) {
    if (asked >= 0) return asked;
    return remembered >= 0 ? remembered : Unknown;
}

// The output went away: does that pause? A paused file counts too (`fileOpen`): a pause another app's sound
// holds would otherwise end by playing on, from the speakers.
inline bool PausesOnLoss(bool settingOn, bool fileOpen, int formFactor) {
    if (!settingOn || !fileOpen) return false;
    return formFactor != Spdif && formFactor != DisplayDigital && formFactor != UnknownDigital;
}

}  // namespace audiodevice

namespace app {

// At the start, once the window exists: follows playback.pauseOnDeviceLoss by itself.
void InitAudioDevice();
void ShutdownAudioDevice();
// --automation ("sim audio-lost <form factor>"): as if the output went away, whatever it was.
void SimulateAudioDeviceLoss(int formFactor);
// --automation ("sim audio-gone <endpoint id> <form factor> <default 0|1>"): an endpoint went away; goes through
// the same decision as a real one, with the output taken from mpv's audio-device.
void SimulateAudioDeviceGone(const std::wstring& id, int formFactor, bool defaultOutput);

}  // namespace app
