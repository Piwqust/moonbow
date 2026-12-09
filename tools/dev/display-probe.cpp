// Prints what Windows knows about every monitor (src/gfx/DisplayInfo), one JSON object per
// monitor on stdout, read-only. Build: tools\dev\build-probe.bat. Parsed by tools\dev\display-report.py.
#include "gfx/DisplayInfo.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    std::string s(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), static_cast<int>(s.size()), nullptr, nullptr);
    return s;
}

std::string Esc(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '\\' || c == '"') o += '\\';
        o += c;
    }
    return o;
}

BOOL CALLBACK Each(HMONITOR mon, HDC, LPRECT, LPARAM list) {
    reinterpret_cast<std::vector<HMONITOR>*>(list)->push_back(mon);
    return TRUE;
}

}  // namespace

int main() {
    std::vector<HMONITOR> mons;
    EnumDisplayMonitors(nullptr, nullptr, Each, reinterpret_cast<LPARAM>(&mons));
    std::printf("[\n");
    for (size_t i = 0; i < mons.size(); ++i) {
        const gfx::DisplayFacts f = gfx::ReadDisplay(mons[i]);
        std::string hex;
        for (uint8_t b : f.edid) {
            char two[3];
            std::snprintf(two, sizeof(two), "%02x", b);
            hex += two;
        }
        std::printf(
            "{\"gdi\":\"%s\",\"name\":\"%s\",\"path\":\"%s\",\"bounds\":[%ld,%ld,%ld,%ld],\"edid\":\"%s\",\n"
            " \"dxgi\":%s,\"dxgiColorSpace\":%d,\"red\":[%.5f,%.5f],\"green\":[%.5f,%.5f],\"blue\":[%.5f,%.5f],"
            "\"white\":[%.5f,%.5f],\"minNits\":%.4f,\"maxNits\":%.1f,\"maxFullFrameNits\":%.1f,\"dxgiBits\":%u,\n"
            " \"haveAdvanced\":%s,\"advancedSupported\":%s,\"advancedEnabled\":%s,\"wideColorEnforced\":%s,"
            "\"advancedForceDisabled\":%s,\"bitsPerChannel\":%u,\"colorEncoding\":%d,\n"
            " \"colorMode\":%d,\"hdrSupported\":%s,\"hdrUserEnabled\":%s,\"wideColorUserEnabled\":%s,"
            "\"limitedByPolicy\":%s,\"sdrWhiteNits\":%.1f,\"icc\":\"%s\"}%s\n",
            Esc(Utf8(f.gdiName)).c_str(), Esc(Utf8(f.name)).c_str(), Esc(Utf8(f.devicePath)).c_str(), f.bounds.left,
            f.bounds.top, f.bounds.right, f.bounds.bottom, hex.c_str(), f.haveDxgi ? "true" : "false", f.dxgiColorSpace,
            f.red[0], f.red[1], f.green[0], f.green[1], f.blue[0], f.blue[1], f.white[0], f.white[1], f.minNits,
            f.maxNits, f.maxFullFrameNits, f.dxgiBits, f.haveAdvanced ? "true" : "false",
            f.advancedSupported ? "true" : "false", f.advancedEnabled ? "true" : "false",
            f.wideColorEnforced ? "true" : "false", f.advancedForceDisabled ? "true" : "false", f.bitsPerChannel,
            f.colorEncoding, f.colorMode, f.hdrSupported ? "true" : "false", f.hdrUserEnabled ? "true" : "false",
            f.wideColorUserEnabled ? "true" : "false", f.limitedByPolicy ? "true" : "false", f.sdrWhiteNits,
            Esc(Utf8(f.iccPath)).c_str(), i + 1 < mons.size() ? "," : "");
    }
    std::printf("]\n");
    return 0;
}
