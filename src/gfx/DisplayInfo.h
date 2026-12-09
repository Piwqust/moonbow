#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace gfx {

// What Windows knows about one monitor, read without changing anything. A field that this Windows
// version or the graphics driver does not report keeps its "unknown" value (-1, 0 or empty).
struct DisplayFacts {
    HMONITOR monitor = nullptr;
    std::wstring gdiName;     // "\\.\DISPLAY2"
    std::wstring name;        // the monitor's own name, from its EDID ("LG ULTRAGEAR+")
    std::wstring devicePath;  // "\\?\DISPLAY#GSM5B7F#5&...#{...}"
    RECT bounds{};
    std::vector<uint8_t> edid;  // raw blocks from the registry; empty when there are none

    // DXGI_OUTPUT_DESC1: the swap chain's colour space on this output (12 = HDR10 / PQ) and what
    // the driver says the panel can do. Primaries are CIE xy.
    bool haveDxgi = false;
    int dxgiColorSpace = -1;
    float red[2]{}, green[2]{}, blue[2]{}, white[2]{};
    float minNits = 0, maxNits = 0, maxFullFrameNits = 0;
    unsigned dxgiBits = 0;

    // "Advanced colour" of DisplayConfig: on when Windows HDR or its automatic colour management
    // is on, which means Windows itself converts SDR content to the screen.
    bool haveAdvanced = false;
    bool advancedSupported = false, advancedEnabled = false, wideColorEnforced = false, advancedForceDisabled = false;
    unsigned bitsPerChannel = 0;
    int colorEncoding = -1;  // 0 RGB, 1 YCbCr 4:4:4, 2 4:2:2, 3 4:2:0

    // Windows 11 24H2 and later tell which of the two is on. colorMode: 0 SDR, 1 automatic colour
    // management (wide colour gamut), 2 HDR; -1 when Windows does not say.
    int colorMode = -1;
    bool hdrSupported = false, hdrUserEnabled = false, wideColorUserEnabled = false, limitedByPolicy = false;

    float sdrWhiteNits = 0;  // the "SDR content brightness" slider in nits, only reported with HDR on

    std::wstring iccPath;  // the profile Windows associates with the monitor (GetICMProfile)
};

// Reads the facts of one monitor. Creates a fresh DXGI factory each time: the one a process
// already holds keeps the colour space it saw when it was made.
DisplayFacts ReadDisplay(HMONITOR monitor);

}  // namespace gfx
