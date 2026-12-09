#include "gfx/DisplayInfo.h"

#include <dxgi1_6.h>
#include <wrl/client.h>

namespace gfx {

namespace {

using Microsoft::WRL::ComPtr;

// Windows 11 24H2 SDK's DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 (request 15); the older SDK this
// is built with has only the first one. Same layout as there.
constexpr DISPLAYCONFIG_DEVICE_INFO_TYPE kGetAdvancedColorInfo2 = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(15);
struct AdvancedColorInfo2 {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32 flags;  // bit 0 HDR supported, 1 advanced colour supported, 2 active, 4 limited by policy, 5 HDR on, 6 wide colour on
    DISPLAYCONFIG_COLOR_ENCODING colorEncoding;
    UINT32 bitsPerColorChannel;
    UINT32 activeColorMode;  // 0 SDR, 1 WCG, 2 HDR
};

// "\\?\DISPLAY#GSM5B7F#5&26fbbfe6&0&UID4353#{e6f07b5f-...}" -> the monitor's key under Enum\DISPLAY.
std::wstring EnumKeyOf(const std::wstring& devicePath) {
    const size_t at = devicePath.find(L"DISPLAY#");
    if (at == std::wstring::npos) return {};
    std::wstring s = devicePath.substr(at);
    const size_t guid = s.rfind(L"#{");
    if (guid != std::wstring::npos) s.resize(guid);
    for (wchar_t& c : s)
        if (c == L'#') c = L'\\';
    return L"SYSTEM\\CurrentControlSet\\Enum\\" + s;
}

std::vector<uint8_t> ReadEdid(const std::wstring& devicePath) {
    std::vector<uint8_t> edid;
    const std::wstring key = EnumKeyOf(devicePath);
    if (key.empty()) return edid;
    const std::wstring sub = key + L"\\Device Parameters";
    DWORD size = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, sub.c_str(), L"EDID", RRF_RT_REG_BINARY, nullptr, nullptr, &size) !=
            ERROR_SUCCESS ||
        size == 0 || size > 4096)
        return edid;
    edid.resize(size);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, sub.c_str(), L"EDID", RRF_RT_REG_BINARY, nullptr, edid.data(), &size) !=
        ERROR_SUCCESS)
        edid.clear();
    return edid;
}

void ReadDxgi(DisplayFacts& f) {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++a) {
        ComPtr<IDXGIOutput> out;
        for (UINT o = 0; adapter->EnumOutputs(o, out.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++o) {
            ComPtr<IDXGIOutput6> out6;
            DXGI_OUTPUT_DESC1 d{};
            if (FAILED(out.As(&out6)) || FAILED(out6->GetDesc1(&d)) || d.Monitor != f.monitor) continue;
            f.haveDxgi = true;
            f.dxgiColorSpace = static_cast<int>(d.ColorSpace);
            for (int i = 0; i < 2; ++i) {
                f.red[i] = d.RedPrimary[i];
                f.green[i] = d.GreenPrimary[i];
                f.blue[i] = d.BluePrimary[i];
                f.white[i] = d.WhitePoint[i];
            }
            f.minNits = d.MinLuminance;
            f.maxNits = d.MaxLuminance;
            f.maxFullFrameNits = d.MaxFullFrameLuminance;
            f.dxgiBits = d.BitsPerColor;
            return;
        }
    }
}

// The DisplayConfig path whose source is this monitor's GDI name: its target carries the
// monitor's name and interface path, and both colour queries are asked of it.
void ReadPath(DisplayFacts& f) {
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS) return;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) != ERROR_SUCCESS)
        return;
    paths.resize(np);
    for (const DISPLAYCONFIG_PATH_INFO& p : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(src), p.sourceInfo.adapterId, p.sourceInfo.id};
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS || f.gdiName != src.viewGdiDeviceName) continue;

        DISPLAYCONFIG_TARGET_DEVICE_NAME tgt{};
        tgt.header = {DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof(tgt), p.targetInfo.adapterId, p.targetInfo.id};
        if (DisplayConfigGetDeviceInfo(&tgt.header) == ERROR_SUCCESS) {
            f.name = tgt.monitorFriendlyDeviceName;
            f.devicePath = tgt.monitorDevicePath;
        }

        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO ac{};
        ac.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof(ac), p.targetInfo.adapterId,
                     p.targetInfo.id};
        if (DisplayConfigGetDeviceInfo(&ac.header) == ERROR_SUCCESS) {
            f.haveAdvanced = true;
            f.advancedSupported = ac.advancedColorSupported;
            f.advancedEnabled = ac.advancedColorEnabled;
            f.wideColorEnforced = ac.wideColorEnforced;
            f.advancedForceDisabled = ac.advancedColorForceDisabled;
            f.bitsPerChannel = ac.bitsPerColorChannel;
            f.colorEncoding = static_cast<int>(ac.colorEncoding);
        }

        AdvancedColorInfo2 ac2{};
        ac2.header = {kGetAdvancedColorInfo2, sizeof(ac2), p.targetInfo.adapterId, p.targetInfo.id};
        if (DisplayConfigGetDeviceInfo(&ac2.header) == ERROR_SUCCESS && ac2.activeColorMode <= 2) {
            f.colorMode = static_cast<int>(ac2.activeColorMode);
            f.hdrSupported = (ac2.flags & 1) != 0;
            f.limitedByPolicy = (ac2.flags & 16) != 0;
            f.hdrUserEnabled = (ac2.flags & 32) != 0;
            f.wideColorUserEnabled = (ac2.flags & 64) != 0;
        }

        DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
        white.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL, sizeof(white), p.targetInfo.adapterId,
                        p.targetInfo.id};
        if (DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS && white.SDRWhiteLevel > 0)
            f.sdrWhiteNits = static_cast<float>(white.SDRWhiteLevel) * 80.0f / 1000.0f;  // 1000 = 80 nits
        return;
    }
}

std::wstring ReadIcc(const std::wstring& gdiName) {
    std::wstring path;
    if (HDC dc = CreateDCW(L"DISPLAY", gdiName.c_str(), nullptr, nullptr)) {
        wchar_t buf[MAX_PATH] = {};
        DWORD n = MAX_PATH;
        if (GetICMProfileW(dc, &n, buf)) path = buf;
        DeleteDC(dc);
    }
    return path;
}

}  // namespace

DisplayFacts ReadDisplay(HMONITOR monitor) {
    DisplayFacts f;
    f.monitor = monitor;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!monitor || !GetMonitorInfoW(monitor, &mi)) return f;
    f.gdiName = mi.szDevice;
    f.bounds = mi.rcMonitor;
    ReadPath(f);
    f.edid = ReadEdid(f.devicePath);
    ReadDxgi(f);
    f.iccPath = ReadIcc(f.gdiName);
    return f;
}

}  // namespace gfx
