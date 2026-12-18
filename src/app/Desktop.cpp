#include "app/Desktop.h"

#include "app/App.h"
#include "app/MainWindow.h"
#include "core/Json.h"
#include "core/Log.h"
#include "gfx/Gpu.h"
#include "video/RefreshRate.h"

#include <shellapi.h>
#include <shobjidl.h>
#include <strmif.h>
#include <wincodec.h>

#include <algorithm>
#include <fstream>
#include <iterator>

namespace app::desktop {

using gfx::ComPtr;

namespace {

bool SetClip(UINT format, const void* data, size_t size) {
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
    void* to = mem ? GlobalLock(mem) : nullptr;
    if (!to) return false;
    memcpy(to, data, size);
    GlobalUnlock(mem);
    if (SetClipboardData(format, mem)) return true;
    GlobalFree(mem);
    return false;
}

}  // namespace

std::vector<BYTE> DibFromImage(const std::wstring& file) {
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> bgr;
    ComPtr<IWICBitmapFlipRotator> flipped;  // a DIB's rows go from the bottom up
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
        FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) ||
        FAILED(WICConvertBitmapSource(GUID_WICPixelFormat24bppBGR, frame.Get(), &bgr)) ||
        FAILED(wic->CreateBitmapFlipRotator(&flipped)) ||
        FAILED(flipped->Initialize(bgr.Get(), WICBitmapTransformFlipVertical)) || FAILED(flipped->GetSize(&w, &h)) ||
        !w || !h || w > 32768 || h > 32768)
        return {};
    const UINT stride = (w * 3 + 3) & ~3u;
    if (static_cast<uint64_t>(stride) * h > 0x7FFFFFFF) return {};
    BITMAPINFOHEADER head{sizeof(head), static_cast<LONG>(w), static_cast<LONG>(h), 1, 24, BI_RGB, stride * h};
    std::vector<BYTE> dib(sizeof(head) + static_cast<size_t>(stride) * h);
    memcpy(dib.data(), &head, sizeof(head));
    if (FAILED(flipped->CopyPixels(nullptr, stride, stride * h, dib.data() + sizeof(head)))) return {};
    return dib;
}

bool CopyPng(HWND owner, const std::wstring& file) {
    const std::vector<BYTE> dib = DibFromImage(file);
    std::ifstream in(file, std::ios::binary);
    const std::vector<char> png{std::istreambuf_iterator<char>(in), {}};
    if (dib.empty() || png.empty()) return false;
    if (ui::Host::Automation()) {
        Log("clipboard: a picture of " + std::to_string(dib.size()) + " bytes, left out in a test run");
        return true;
    }
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    const bool ok = SetClip(CF_DIB, dib.data(), dib.size());
    SetClip(RegisterClipboardFormatW(L"PNG"), png.data(), png.size());
    CloseClipboard();
    return ok;
}

bool Recycle(const std::wstring& file) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool gone = false;
    for (int i = 0; i < 10 && !gone; ++i) {
        if (i) Sleep(300);
        ComPtr<IFileOperation> op;
        ComPtr<IShellItem> item;
        if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op))) ||
            FAILED(SHCreateItemFromParsingName(file.c_str(), nullptr, IID_PPV_ARGS(&item))))
            break;
        // Where there is no Recycle Bin (a network share), Windows asks before deleting for good.
        op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOF_NOERRORUI | FOF_SILENT);
        BOOL aborted = FALSE;
        const bool ran = SUCCEEDED(op->DeleteItem(item.Get(), nullptr)) && SUCCEEDED(op->PerformOperations());
        op->GetAnyOperationsAborted(&aborted);
        gone = ran && !aborted;
        // The person said no to deleting for good: not a reason to ask nine times more.
        if (aborted && GetDriveTypeW(file.substr(0, 3).c_str()) != DRIVE_FIXED) break;
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return gone;
}

std::vector<std::wstring> Cameras() {
    // SystemDeviceEnum and VideoInputDeviceCategory, without strmiids.lib.
    static const CLSID kEnum = {0x62BE5D10, 0x60EB, 0x11D0, {0xBD, 0x3B, 0x00, 0xA0, 0xC9, 0x11, 0xCE, 0x86}};
    static const CLSID kVideoIn = {0x860BB310, 0x5D01, 0x11D0, {0xBD, 0x3B, 0x00, 0xA0, 0xC9, 0x11, 0xCE, 0x86}};
    std::vector<std::wstring> out;
    ComPtr<ICreateDevEnum> devices;
    ComPtr<IEnumMoniker> list;
    if (FAILED(CoCreateInstance(kEnum, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices))) ||
        devices->CreateClassEnumerator(kVideoIn, &list, 0) != S_OK)  // S_FALSE: there are none
        return out;
    ComPtr<IMoniker> moniker;
    while (list->Next(1, moniker.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
        ComPtr<IPropertyBag> bag;
        VARIANT name;
        VariantInit(&name);
        if (SUCCEEDED(moniker->BindToStorage(nullptr, nullptr, IID_PPV_ARGS(&bag))) &&
            SUCCEEDED(bag->Read(L"FriendlyName", &name, nullptr)) && name.vt == VT_BSTR && name.bstrVal)
            out.emplace_back(name.bstrVal);
        VariantClear(&name);
    }
    return out;
}

void SyncScreenRate() {
    static std::wstring changed;  // the screen that has our rate
    const MainWindow* w = TheApp().main();
    const bool on = w && w->IsFullscreen() && !IsIconic(w->Hwnd()) && !TheApp().Quitting() &&
                    TheApp().config().GetBool("video.matchRefresh");
    if (!on) {
        if (changed.empty()) return;
        ChangeDisplaySettingsExW(changed.c_str(), nullptr, nullptr, 0, nullptr);
        Log("screen rate: back to its own");
        changed.clear();
        return;
    }
    // Between two files of a queue nothing is loaded: the rate stays, the screen goes black once at most.
    const PlayerState& s = TheApp().player().State();
    if (!s.fileLoaded || !s.hasVideo || s.videoFps <= 0) return;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    DEVMODEW now{};
    now.dmSize = sizeof(now);
    if (!GetMonitorInfoW(MonitorFromWindow(w->Hwnd(), MONITOR_DEFAULTTONEAREST), &mi) ||
        !EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &now))
        return;
    std::vector<int> rates;
    DEVMODEW m{};
    m.dmSize = sizeof(m);
    for (DWORD i = 0; EnumDisplaySettingsW(mi.szDevice, i, &m); ++i)
        if (m.dmPelsWidth == now.dmPelsWidth && m.dmPelsHeight == now.dmPelsHeight && m.dmBitsPerPel == now.dmBitsPerPel &&
            !(m.dmDisplayFlags & DM_INTERLACED))
            rates.push_back(static_cast<int>(m.dmDisplayFrequency));
    const int rate = video::PickRate(rates, static_cast<int>(now.dmDisplayFrequency), s.videoFps);
    if (!rate) return;
    const std::string what = std::to_string(now.dmDisplayFrequency) + " -> " + std::to_string(rate) + " Hz for " +
                             json::FormatNumber(s.videoFps) + " fps";
    if (ui::Host::Automation()) {
        Log("screen rate: would change " + what);
        return;
    }
    now.dmDisplayFrequency = static_cast<DWORD>(rate);
    now.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
    // CDS_FULLSCREEN: for this program only, Windows takes it back when Moonbow ends, however it ends.
    const LONG r = ChangeDisplaySettingsExW(mi.szDevice, &now, nullptr, CDS_FULLSCREEN, nullptr);
    Log("screen rate: " + what + (r == DISP_CHANGE_SUCCESSFUL ? "" : ", refused " + std::to_string(r)));
    if (r == DISP_CHANGE_SUCCESSFUL) changed = mi.szDevice;
}

bool PowerOff(bool sleep) {
    Log(sleep ? "after the file: sleep" : "after the file: shut down");
    if (ui::Host::Automation()) return true;
    if (HANDLE token = nullptr; OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid);
        AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
        CloseHandle(token);
    }
    if (!sleep) return ExitWindowsEx(EWX_POWEROFF, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED) != FALSE;
    const HMODULE power = LoadLibraryExW(L"powrprof.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto suspend = reinterpret_cast<BOOLEAN(WINAPI*)(BOOLEAN, BOOLEAN, BOOLEAN)>(
        reinterpret_cast<void*>(power ? GetProcAddress(power, "SetSuspendState") : nullptr));
    return suspend && suspend(FALSE, FALSE, FALSE);
}

}  // namespace app::desktop
