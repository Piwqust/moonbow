#pragma once
// "Pause when the sound device is disconnected" (playback.pauseOnDeviceLoss, on): when the headphones are
// unplugged or a Bluetooth headset drops, Windows moves the sound to the speakers and mpv follows it, so
// the music would go on, loud, from the speakers. Moonbow pauses instead and stays paused.
//
// An IMMNotificationClient, registered by a thread of its own that then waits (no wake-ups but the
// events), tells when a playback endpoint goes away. Only the output Moonbow plays through counts: the
// default device, or the one chosen in audio.device. Screens (HDMI, DisplayPort) and digital outputs do
// not: they go away when the screen sleeps. IsTheOutput and PausesOnLoss are pure and tested.

#include <cstdint>
#include <string>

namespace audiodevice {

// PKEY_AudioEndpoint_FormFactor.
enum FormFactor { RemoteNetwork = 0, Speakers = 1, LineLevel = 2, Headphones = 3, Microphone = 4, Headset = 5,
                  Handset = 6, UnknownDigital = 7, Spdif = 8, DisplayDigital = 9, Unknown = 10 };

// Windows tells the old default's loss and the new default in either order; the loss of the previous
// default counts for this long after the change.
inline constexpr int64_t kOrderSlackMs = 3000;

// Is `id` the device that sound goes to? `pinned`: audio.device's endpoint id, empty for the default.
inline bool IsTheOutput(const std::wstring& id, const std::wstring& pinned, const std::wstring& current,
                        const std::wstring& previous, int64_t msSinceDefaultChanged) {
    if (id.empty()) return false;
    if (!pinned.empty()) return id == pinned;
    return id == current || (!previous.empty() && id == previous && msSinceDefaultChanged < kOrderSlackMs);
}

// The output went away: does that pause what plays?
inline bool PausesOnLoss(bool settingOn, bool playing, int formFactor) {
    if (!settingOn || !playing) return false;
    return formFactor != Spdif && formFactor != DisplayDigital && formFactor != UnknownDigital;
}

}  // namespace audiodevice

namespace app {

// At the start, once the window exists: follows playback.pauseOnDeviceLoss and audio.device by itself.
void InitAudioDevice();
void ShutdownAudioDevice();
// --automation: as if the output went away (the verb "sim audio-lost <form factor>").
void SimulateAudioDeviceLoss(int formFactor);

}  // namespace app
