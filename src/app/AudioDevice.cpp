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

namespace app {

namespace {

using Microsoft::WRL::ComPtr;

// PKEY_AudioEndpoint_FormFactor, defined here so no header has to be pulled in with INITGUID.
constexpr PROPERTYKEY kFormFactorKey = {{0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 0};

struct Event {
    bool defaultChanged = false;  // else: an output went away
    std::wstring id;
    int64_t at = 0;
};

class Watcher;
std::unique_ptr<Watcher> g_watcher;

bool Playing(const PlayerState& s) {
    return s.fileLoaded && !s.paused && !s.eof;
}

// On the UI thread.
void OnLost(int formFactor) {
    Player& player = TheApp().player();
    if (!audiodevice::PausesOnLoss(TheApp().config().GetBool("playback.pauseOnDeviceLoss"), Playing(player.State()), formFactor)) {
        Log("audio device: the output went away (form factor " + std::to_string(formFactor) + "), nothing to pause");
        return;
    }
    player.SetPause(true);
    if (MainWindow* w = TheApp().main()) ui::ShowToast(w, Tr(L"Paused: the audio device was disconnected"), "pause", 5000);
    Log("audio device: the output went away (form factor " + std::to_string(formFactor) + "), paused");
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
    STDMETHODIMP OnDeviceAdded(LPCWSTR) override { return S_OK; }
    STDMETHODIMP OnDeviceRemoved(LPCWSTR id) override;
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR id) override;
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    Watcher& watcher_;
    std::atomic<ULONG> refs_{1};
};

class Watcher {
public:
    Watcher()
        : wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)), post_(TheApp().UiPoster()), thread_([this] { Run(); }) {}
    ~Watcher() {
        quit_ = true;
        SetEvent(wake_);
        if (thread_.joinable()) thread_.join();
        CloseHandle(wake_);
    }
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;

    void Push(Event e) {
        e.at = static_cast<int64_t>(GetTickCount64());
        {
            std::lock_guard lock(mutex_);
            events_.push_back(std::move(e));
        }
        SetEvent(wake_);
    }
    // audio.device's endpoint id ("wasapi/<id>" in mpv's naming); empty: the default device.
    void SetPinned(std::wstring id) {
        std::lock_guard lock(mutex_);
        pinned_ = std::move(id);
    }
    // The test's "the output went away".
    void Simulate(int formFactor) { post_([formFactor] { OnLost(formFactor); }); }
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
                Client* client = new Client(*this);
                const HRESULT hr = enumerator->RegisterEndpointNotificationCallback(client);
                Log("audio device: watching, " + std::string(SUCCEEDED(hr) ? "registered" : "could not register") +
                    ", default output " + json::ToUtf8(current_));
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

    static int FormFactorOf(IMMDeviceEnumerator& enumerator, const std::wstring& id) {
        ComPtr<IMMDevice> device;
        ComPtr<IPropertyStore> store;
        if (FAILED(enumerator.GetDevice(id.c_str(), &device)) || FAILED(device->OpenPropertyStore(STGM_READ, &store)))
            return audiodevice::Unknown;
        PROPVARIANT v;
        PropVariantInit(&v);
        int form = audiodevice::Unknown;
        if (SUCCEEDED(store->GetValue(kFormFactorKey, &v)) && v.vt == VT_UI4) form = static_cast<int>(v.ulVal);
        PropVariantClear(&v);
        return form;
    }

    bool Pop(Event& e) {
        std::lock_guard lock(mutex_);
        if (events_.empty()) return false;
        e = std::move(events_.front());
        events_.pop_front();
        return true;
    }

    void Handle(IMMDeviceEnumerator& enumerator, const Event& e) {
        std::wstring pinned;
        {
            std::lock_guard lock(mutex_);
            pinned = pinned_;
        }
        if (e.defaultChanged) {
            previous_ = current_;
            current_ = e.id;
            changedAt_ = e.at;
            return;
        }
        if (!audiodevice::IsTheOutput(e.id, pinned, current_, previous_, e.at - changedAt_)) return;
        const int form = FormFactorOf(enumerator, e.id);
        post_([form] { OnLost(form); });
    }

    std::atomic<bool> quit_{false};
    HANDLE wake_;
    const std::function<void(std::function<void()>)> post_;  // made on the UI thread
    std::mutex mutex_;
    std::deque<Event> events_;
    std::wstring pinned_;
    std::wstring current_, previous_;  // the thread's own
    int64_t changedAt_ = 0;
    std::thread thread_;  // last: it starts running the moment it is built
};

HRESULT Client::OnDeviceStateChanged(LPCWSTR id, DWORD state) {
    if (state != DEVICE_STATE_ACTIVE && id) watcher_.Push({false, id, 0});
    return S_OK;
}

HRESULT Client::OnDeviceRemoved(LPCWSTR id) {
    if (id) watcher_.Push({false, id, 0});
    return S_OK;
}

HRESULT Client::OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR id) {
    if (flow == eRender && role == eConsole) watcher_.Push({true, id ? id : L"", 0});
    return S_OK;
}

// audio.device is "auto" or mpv's name for an endpoint, "wasapi/<endpoint id>".
std::wstring PinnedDevice() {
    const std::wstring name = Utf8ToWide(TheApp().config().GetString("audio.device"));
    return name.rfind(L"wasapi/", 0) == 0 ? name.substr(7) : std::wstring();
}

void Sync() {
    const bool on = TheApp().config().GetBool("playback.pauseOnDeviceLoss");
    if (!on) {
        g_watcher.reset();
        return;
    }
    if (!g_watcher) g_watcher = std::make_unique<Watcher>();
    g_watcher->SetPinned(PinnedDevice());
}

}  // namespace

void InitAudioDevice() {
    TheApp().config().Subscribe("playback.pauseOnDeviceLoss", [](const std::string&) { Sync(); });
    TheApp().config().Subscribe("audio.device", [](const std::string&) {
        if (g_watcher) g_watcher->SetPinned(PinnedDevice());
    });
    Sync();
}

void ShutdownAudioDevice() {
    // A hung audio service must not keep Moonbow open: the thread is left to the end of the process.
    if (g_watcher && !g_watcher->Stop(2000)) g_watcher.release();
    g_watcher.reset();
}

void SimulateAudioDeviceLoss(int formFactor) {
    if (g_watcher) g_watcher->Simulate(formFactor);
    else OnLost(formFactor);
}

}  // namespace app
