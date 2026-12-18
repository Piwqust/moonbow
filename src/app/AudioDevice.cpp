#include "app/AudioDevice.h"

#include "Player.h"
#include "Util.h"
#include "app/App.h"
#include "app/I18n.h"
#include "app/MainWindow.h"
#include "core/Config.h"
#include "core/Json.h"
#include "core/Log.h"
#include "ui/Controls.h"
#include "ui/Host.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#include <wrl/client.h>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

namespace app {

namespace {

using Microsoft::WRL::ComPtr;

// PKEY_AudioEndpoint_FormFactor, defined here so no header has to be pulled in with INITGUID.
constexpr PROPERTYKEY kFormFactorKey = {{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};

struct Event {
    enum class Kind { Gone, Appeared, DefaultChanged } kind = Kind::Gone;
    std::wstring id;
    int64_t at = 0;
};

class Watcher;
std::unique_ptr<Watcher> g_watcher;
uint64_t g_pendingNotice = 0;

void ShowPauseNotice() {
    if (MainWindow* w = TheApp().main())
        ui::ShowToast(w, Tr(L"Paused: the audio device was disconnected"), "pause", 5000);
}

bool FileOpen(const PlayerState& s) {
    return s.fileLoaded && !s.eof;
}

// On the UI thread: the output Moonbow plays through went away.
void OnLost(int formFactor) {
    Player& player = TheApp().player();
    const PlayerState& s = player.State();
    if (player.Remoted()) return;  // the sound is the TV's
    if (!audiodevice::PausesOnLoss(TheApp().config().GetBool("playback.pauseOnDeviceLoss"), FileOpen(s), formFactor)) {
        Log("audio device: the output went away (form factor " + std::to_string(formFactor) + "), nothing to pause");
        return;
    }
    const bool wasPlaying = !s.paused;
    // Also when it is paused already: SetPause counts as the person's own doing (Player::Touches), so a pause that
    // another app's sound holds (AudioFocus) does not end by playing on from the speakers.
    player.SetPause(true);
    if (wasPlaying) {
        ShowPauseNotice();
        g_pendingNotice = TheApp().PlayerPending() ? s.loadSerial : 0;
    }
    Log("audio device: the output went away (form factor " + std::to_string(formFactor) + "), " +
        (wasPlaying ? "paused" : "stays paused"));
}

// The key (guid) of the device mpv plays through, empty for the system default. The player panel changes
// mpv's audio-device without touching the setting, so mpv is the one to ask; the setting stands in before
// the player runs.
std::wstring PinnedDevice() {
    std::string device = TheApp().player().GetPropertyString("audio-device");
    if (device.empty()) device = TheApp().config().GetString("audio.device");
    return audiodevice::PinnedKey(Utf8ToWide(device));
}

// On the UI thread, from the watcher's post: an endpoint went away.
void OnGone(const std::wstring& id, int formFactor, bool defaultOutput) {
    if (audiodevice::IsTheOutput(id, PinnedDevice(), defaultOutput)) OnLost(formFactor);
}

// The notification client: it only queues what it hears, for the thread to look at (Windows asks
// callbacks not to call back into the audio API).
class Client final : public IMMNotificationClient {
public:
    explicit Client(Watcher& w) : watcher_(w) {}
    STDMETHODIMP QueryInterface(REFIID iid, void** out) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
            *out = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = --refs_;
        if (n == 0) delete this;
        return n;
    }
    STDMETHODIMP OnDeviceStateChanged(LPCWSTR id, DWORD state) override;
    STDMETHODIMP OnDeviceAdded(LPCWSTR id) override;
    STDMETHODIMP OnDeviceRemoved(LPCWSTR id) override;
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR id) override;
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    Watcher& watcher_;
    std::atomic<ULONG> refs_{1};
};

class Watcher {
public:
    Watcher() : wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)), post_(TheApp().UiPoster()), thread_([this] { Run(); }) {}
    ~Watcher() {
        quit_ = true;
        SetEvent(wake_);
        if (thread_.joinable()) thread_.join();
        CloseHandle(wake_);
    }
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;

    void Push(Event::Kind kind, const wchar_t* id) {
        Event e;
        e.kind = kind;
        e.id = id ? id : L"";
        e.at = static_cast<int64_t>(GetTickCount64());
        {
            std::lock_guard lock(mutex_);
            events_.push_back(std::move(e));
        }
        SetEvent(wake_);
    }
    // False when the thread is still in the audio service after `ms`.
    bool Stop(DWORD ms) {
        quit_ = true;
        SetEvent(wake_);
        return !thread_.joinable() || WaitForSingleObject(thread_.native_handle(), ms) == WAIT_OBJECT_0;
    }

private:
    void Run() {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            ComPtr<IMMDeviceEnumerator> enumerator;
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
                current_ = DefaultId(*enumerator.Get());
                RememberAll(*enumerator.Get());
                Client* client = new Client(*this);
                const HRESULT hr = enumerator->RegisterEndpointNotificationCallback(client);
                Log("audio device: watching, " + std::string(SUCCEEDED(hr) ? "registered" : "could not register") + ", " +
                    std::to_string(forms_.size()) + " outputs, default " + json::ToUtf8(current_));
                while (SUCCEEDED(hr) && !quit_) {
                    WaitForSingleObject(wake_, INFINITE);
                    for (Event e; Pop(e);) Handle(*enumerator.Get(), e);
                }
                if (SUCCEEDED(hr)) enumerator->UnregisterEndpointNotificationCallback(client);
                client->Release();
            }
        }
        if (SUCCEEDED(co)) CoUninitialize();
    }

    static std::wstring DefaultId(IMMDeviceEnumerator& enumerator) {
        ComPtr<IMMDevice> device;
        LPWSTR id = nullptr;
        std::wstring out;
        if (SUCCEEDED(enumerator.GetDefaultAudioEndpoint(eRender, eConsole, &device)) && SUCCEEDED(device->GetId(&id)) && id)
            out = id;
        CoTaskMemFree(id);
        return out;
    }

    // -1: Windows has no answer (the device is gone, or it does not say).
    static int FormFactorOf(IMMDevice& device) {
        ComPtr<IPropertyStore> store;
        if (FAILED(device.OpenPropertyStore(STGM_READ, &store))) return -1;
        PROPVARIANT v;
        PropVariantInit(&v);
        int form = -1;
        if (SUCCEEDED(store->GetValue(kFormFactorKey, &v)) && v.vt == VT_UI4) form = static_cast<int>(v.ulVal);
        PropVariantClear(&v);
        return form;
    }

    static int FormFactorById(IMMDeviceEnumerator& enumerator, const std::wstring& id) {
        ComPtr<IMMDevice> device;
        if (id.empty() || FAILED(enumerator.GetDevice(id.c_str(), &device))) return -1;
        return FormFactorOf(*device.Get());
    }

    // A device that is gone cannot be asked what it was: the form factor of every output is kept while it is there.
    void Remember(IMMDeviceEnumerator& enumerator, const std::wstring& id) {
        ComPtr<IMMDevice> device;
        ComPtr<IMMEndpoint> endpoint;
        EDataFlow flow = eCapture;
        if (id.empty() || FAILED(enumerator.GetDevice(id.c_str(), &device)) || FAILED(device.As(&endpoint)) ||
            FAILED(endpoint->GetDataFlow(&flow)) || flow != eRender)
            return;
        if (const int form = FormFactorOf(*device.Get()); form >= 0) forms_[id] = form;
    }

    void RememberAll(IMMDeviceEnumerator& enumerator) {
        ComPtr<IMMDeviceCollection> all;
        UINT n = 0;
        if (FAILED(enumerator.EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all)) || FAILED(all->GetCount(&n))) return;
        for (UINT i = 0; i < n; ++i) {
            ComPtr<IMMDevice> device;
            LPWSTR id = nullptr;
            if (SUCCEEDED(all->Item(i, &device)) && SUCCEEDED(device->GetId(&id)) && id) Remember(enumerator, id);
            CoTaskMemFree(id);
        }
    }

    bool Pop(Event& e) {
        std::lock_guard lock(mutex_);
        if (events_.empty()) return false;
        e = std::move(events_.front());
        events_.pop_front();
        return true;
    }

    void Handle(IMMDeviceEnumerator& enumerator, const Event& e) {
        switch (e.kind) {
            case Event::Kind::DefaultChanged:
                previous_ = current_;
                current_ = e.id;
                changedAt_ = e.at;
                Remember(enumerator, e.id);
                return;
            case Event::Kind::Appeared:
                Remember(enumerator, e.id);
                return;
            case Event::Kind::Gone:
                break;
        }
        const bool defaultOutput = audiodevice::IsDefaultOutput(e.id, current_, previous_, e.at - changedAt_);
        const auto known = forms_.find(e.id);
        if (!defaultOutput && known == forms_.end()) return;  // never seen as an output: a microphone, say
        const int form =
            audiodevice::FormFactorToUse(FormFactorById(enumerator, e.id), known == forms_.end() ? -1 : known->second);
        // The device mpv plays through is known to the UI thread only (the player panel changes it): it decides.
        post_([id = e.id, form, defaultOutput] { OnGone(id, form, defaultOutput); });
    }

    std::atomic<bool> quit_{false};
    HANDLE wake_;
    const std::function<void(std::function<void()>)> post_;  // made on the UI thread
    std::mutex mutex_;
    std::deque<Event> events_;
    // The thread's own:
    std::wstring current_, previous_;
    int64_t changedAt_ = 0;
    std::unordered_map<std::wstring, int> forms_;
    std::thread thread_;  // last: it starts running the moment it is built
};

HRESULT Client::OnDeviceStateChanged(LPCWSTR id, DWORD state) {
    watcher_.Push(state == DEVICE_STATE_ACTIVE ? Event::Kind::Appeared : Event::Kind::Gone, id);
    return S_OK;
}

HRESULT Client::OnDeviceAdded(LPCWSTR id) {
    watcher_.Push(Event::Kind::Appeared, id);
    return S_OK;
}

HRESULT Client::OnDeviceRemoved(LPCWSTR id) {
    watcher_.Push(Event::Kind::Gone, id);
    return S_OK;
}

HRESULT Client::OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR id) {
    if (flow == eRender && role == eConsole) watcher_.Push(Event::Kind::DefaultChanged, id);
    return S_OK;
}

void Sync() {
    if (!TheApp().config().GetBool("playback.pauseOnDeviceLoss")) {
        g_watcher.reset();
        return;
    }
    if (!g_watcher) g_watcher = std::make_unique<Watcher>();
}

}  // namespace

void InitAudioDevice() {
    // Between FILE_LOADED and the first frame the library still owns the popups.
    // If switching screens dismissed the reason for the pause, carry it over once.
    TheApp().screenChanged.Connect([] {
        if (!g_pendingNotice || TheApp().PlayerPending()) return;
        const auto& s = TheApp().player().State();
        const bool same = s.fileLoaded && s.loadSerial == g_pendingNotice;
        g_pendingNotice = 0;
        if (same && s.paused && TheApp().PlayerShown() && !ui::ToastShown(TheApp().main())) ShowPauseNotice();
    });
    TheApp().config().Subscribe("playback.pauseOnDeviceLoss", [](const std::string&) { Sync(); });
    Sync();
}

void ShutdownAudioDevice() {
    // A hung audio service must not keep Moonbow open: the thread is left to the end of the process.
    if (g_watcher && !g_watcher->Stop(2000)) g_watcher.release();
    g_watcher.reset();
}

void SimulateAudioDeviceLoss(int formFactor) {
    OnLost(formFactor);
}

void SimulateAudioDeviceGone(const std::wstring& id, int formFactor, bool defaultOutput) {
    OnGone(id, formFactor, defaultOutput);
}

}  // namespace app
