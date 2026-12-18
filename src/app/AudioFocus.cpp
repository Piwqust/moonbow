#include "app/AudioFocus.h"

#include "Player.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "core/Config.h"
#include "core/Json.h"
#include "core/Log.h"
#include "ui/Controls.h"
#include "ui/Host.h"

#include <windows.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>

namespace app {
namespace {

using audiofocus::Change;
using Microsoft::WRL::ComPtr;

constexpr int64_t kDeviceCheckMs = 1000;  // the default devices change rarely: asked once a second

struct Reading {
    bool audible = false, open = false;
    DWORD pid = 0;  // the first process with sound
};

// MOONBOW_TEST_AUDIOFOCUS, read in --automation runs only (they look at nothing otherwise):
// "state" counts a running stream, loud or not (a silent test file is inaudible); "state:name.exe"
// only that program's (a busy PC has other streams); anything else listens to the meter.
struct TestMode {
    bool stateOnly = false;
    std::wstring only;
};

std::wstring ProcessFile(DWORD pid) {
    std::wstring name;
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH];
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, path, &size)) {
            const wchar_t* file = wcsrchr(path, L'\\');
            name = file ? file + 1 : path;
        }
        CloseHandle(h);
    }
    return name;
}

// The audio sessions of the default playback devices: the one for media and the one for calls
// (a headset for calls is often not what music plays on). The watcher thread's own.
class Sessions {
public:
    Reading Read(int64_t now, const TestMode& test) {
        Reading r;
        if (!enumerator_ && FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                                    IID_PPV_ARGS(enumerator_.GetAddressOf()))))
            return r;
        if (now - checkedAt_ >= kDeviceCheckMs || !device_[0].manager) {
            checkedAt_ = now;
            static constexpr ERole kRoles[2] = {eConsole, eCommunications};
            for (int i = 0; i < 2; ++i) Attach(kRoles[i], device_[i], i == 1 ? device_[0].id : std::wstring());
        }
        for (Device& d : device_)
            if (d.manager && !Scan(*d.manager.Get(), test, r)) {
                d = {};  // the audio service went away: ask again
                checkedAt_ = 0;
            }
        return r;
    }
    void Release() {
        device_[0] = {};
        device_[1] = {};
        enumerator_.Reset();
    }

private:
    struct Device {
        std::wstring id;
        ComPtr<IAudioSessionManager2> manager;
    };

    // `except`: the id the other role has, so a device that is both is read once.
    void Attach(ERole role, Device& d, const std::wstring& except) {
        ComPtr<IMMDevice> device;
        LPWSTR raw = nullptr;
        std::wstring id;
        if (SUCCEEDED(enumerator_->GetDefaultAudioEndpoint(eRender, role, device.GetAddressOf())) &&
            SUCCEEDED(device->GetId(&raw))) {
            id = raw;
            CoTaskMemFree(raw);
        }
        if (d.manager && id == d.id) return;
        d = {};
        if (id.empty() || id == except) return;
        if (SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void**>(d.manager.GetAddressOf()))))
            d.id = id;
    }

    static bool Scan(IAudioSessionManager2& manager, const TestMode& test, Reading& r) {
        ComPtr<IAudioSessionEnumerator> list;
        int count = 0;
        if (FAILED(manager.GetSessionEnumerator(list.GetAddressOf())) || FAILED(list->GetCount(&count))) return false;
        const DWORD self = GetCurrentProcessId();
        for (int i = 0; i < count; ++i) {
            ComPtr<IAudioSessionControl> control;
            ComPtr<IAudioSessionControl2> control2;
            AudioSessionState state = AudioSessionStateInactive;
            DWORD pid = 0;
            // Windows' own sounds (system sounds session, pid 0) and Moonbow's are not "another app".
            if (FAILED(list->GetSession(i, control.GetAddressOf())) || FAILED(control->GetState(&state)) ||
                state != AudioSessionStateActive || FAILED(control.As(&control2)) ||
                control2->IsSystemSoundsSession() == S_OK || FAILED(control2->GetProcessId(&pid)) || pid == 0 ||
                pid == self)
                continue;
            if (!test.only.empty() && _wcsicmp(ProcessFile(pid).c_str(), test.only.c_str()) != 0) continue;
            r.open = true;
            ComPtr<IAudioMeterInformation> meter;
            float peak = 0;
            if (!test.stateOnly && !(SUCCEEDED(control.As(&meter)) && SUCCEEDED(meter->GetPeakValue(&peak)) &&
                                peak >= audiofocus::kPeakFloor))
                continue;
            r.audible = true;
            if (!r.pid) r.pid = pid;
        }
        return true;
    }

    ComPtr<IMMDeviceEnumerator> enumerator_;
    Device device_[2];  // [0] the media device, [1] the calls device when it is another one
    int64_t checkedAt_ = 0;
};

void OnSound(Change change, DWORD pid);

class Watcher {
public:
    explicit Watcher(TestMode test)
        : test_(std::move(test)), wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)), thread_([this] { Run(); }) {}
    ~Watcher() {
        Stop(INFINITE);
        CloseHandle(wake_);
    }
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;

    // False if the thread is still inside the audio service after `ms`.
    bool Stop(DWORD ms) {
        quit_ = true;
        SetEvent(wake_);
        if (!thread_.joinable()) return true;
        if (WaitForSingleObject(thread_.native_handle(), ms) != WAIT_OBJECT_0) return false;
        thread_.join();
        return true;
    }

    // Moonbow plays or holds a pause: look at the sessions; otherwise sleep until asked again.
    void Look(bool on) {
        if (active_.exchange(on) != on) SetEvent(wake_);
    }

private:
    void Run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            Sessions sessions;
            audiofocus::Detector detector;
            bool looking = false;
            while (!quit_) {
                if (!active_) {
                    sessions.Release();
                    looking = false;
                    WaitForSingleObject(wake_, INFINITE);
                    continue;
                }
                if (!looking) {
                    detector.Reset();
                    looking = true;
                }
                const int64_t now = static_cast<int64_t>(GetTickCount64());
                const Reading r = sessions.Read(now, test_);
                if (const Change c = detector.Feed(now, r.audible, r.open); c != Change::None)
                    post_([c, pid = r.pid] { OnSound(c, pid); });
                WaitForSingleObject(wake_, audiofocus::kPollMs);
            }
        }
        if (SUCCEEDED(co)) CoUninitialize();
    }

    const TestMode test_;
    HANDLE wake_;
    std::atomic<bool> active_{false}, quit_{false};
    const std::function<void(std::function<void()>)> post_ = TheApp().UiPoster();  // built on the UI thread
    std::thread thread_;  // last: it starts running the moment it is built
};

std::unique_ptr<Watcher> g_watcher;
audiofocus::Hold g_hold;
bool g_allowed = true;  // --automation runs look only when MOONBOW_TEST_AUDIOFOCUS is set
TestMode g_test;

bool Playing(const PlayerState& s) {
    return s.fileLoaded && !s.paused && !s.eof;
}

// Looks while the setting is on and Moonbow plays or holds a pause; the thread starts the first time.
void Sync() {
    const bool on = g_allowed && TheApp().config().GetBool("playback.pauseOnAudioFocus");
    if (!on) g_hold = {};
    const bool look = g_hold.held || (on && Playing(TheApp().player().State()));
    if (!g_watcher) {
        if (!look) return;
        g_watcher = std::make_unique<Watcher>(g_test);
    }
    g_watcher->Look(look);
}

// On the UI thread, from the watcher's post.
void OnSound(Change change, DWORD pid) {
    Player& player = TheApp().player();
    const PlayerState& s = player.State();
    if (change == Change::Started) {
        if (!player.Remoted() && audiofocus::ShouldPause(g_hold, Playing(s))) {
            player.SetPause(true);
            g_hold = {true, player.Touches()};
            if (MainWindow* w = TheApp().main())
                ui::ShowToast(w, Tr(L"Paused: another app is playing sound"), "pause", 4000);
            const std::wstring file = ProcessFile(pid);  // for the log: why did it pause?
            Log("audio focus: paused, " + (file.empty() ? "pid " + std::to_string(pid) : json::ToUtf8(file)) +
                " plays sound");
        }
    } else if (g_hold.held) {
        const bool resume = audiofocus::ShouldResume(g_hold, player.Touches(), s.fileLoaded, s.paused, s.eof);
        g_hold = {};
        if (resume) player.SetPause(false);
        Log(resume ? "audio focus: the sound stopped, playing again" : "audio focus: the sound stopped, left paused");
    }
    Sync();
}

void OnPlayer(unsigned changes) {
    // Anything the person asked of playback since the pause means it is theirs again.
    const bool taken = g_hold.held && (TheApp().player().Touches() != g_hold.touches ||
                                       !TheApp().player().State().fileLoaded);
    if (taken) g_hold = {};
    if (taken || (changes & (kChangeState | kChangeFile | kChangeEnd))) Sync();
}

}  // namespace

void InitAudioFocus() {
    if (ui::Host::Automation()) {
        wchar_t mode[80];
        const DWORD n = GetEnvironmentVariableW(L"MOONBOW_TEST_AUDIOFOCUS", mode, 80);
        g_allowed = n > 0;
        if (n > 0 && n < 80 && wcsncmp(mode, L"state", 5) == 0) {
            g_test.stateOnly = true;
            if (mode[5] == L':') g_test.only = mode + 6;
        }
    }
    TheApp().config().Subscribe("playback.pauseOnAudioFocus", [](const std::string&) { Sync(); });
    TheApp().playerChanged.Connect(OnPlayer);
    Sync();
}

void ShutdownAudioFocus() {
    // A hung audio service must not keep Moonbow open: the thread is left to the end of the process.
    if (g_watcher && !g_watcher->Stop(2000)) g_watcher.release();
    g_watcher.reset();
    g_hold = {};
}

}  // namespace app
